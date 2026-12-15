#include "cloud_backup.h"
#include "rs485_sensors.h"
#include <stdio.h>
#include <string.h>
#include <stddef.h>

enum { PLATFORM, HOST, AUTH, PUB, SUB, KEEP, TASK, COUNT, WIDTH=384 };
static const char *const key[COUNT]={"MQTTPLATFORM","MQTT","MQTTAUTH","MQTTPUB",
                                    "MQTTSUB","MQTTOTHER","DTUTASK"};
typedef struct { char arg[COUNT][WIDTH]; } Profile;
typedef struct { uint32_t magic, generation; Profile body; uint32_t crc; } Record;
#define MAGIC 0x3143464DU
_Static_assert(sizeof(Record)<4096,"config sector");
static Record best, candidate;
static Profile live;
static uint8_t sector[4096];
static uint32_t scrub_at;
static unsigned copies, selected, usable, ready, attempts, repairs, failures, diff;
static int waiting;
static uint32_t retry_at;
static const char *state="pending";

static uint32_t checksum(const Record *r)
{
  const uint8_t *p=(const uint8_t*)r;
  uint32_t crc=~0U;
  for (size_t i=0;i<offsetof(Record,crc);i++) {
    crc^=p[i];
    for (unsigned j=0;j<8;j++) crc=(crc>>1)^((crc&1U)?0xEDB88320U:0U);
  }
  return ~crc;
}
static int valid(const Profile *p)
{
  for (unsigned i=0;i<COUNT;i++) {
    const char *s=p->arg[i];
    if (!memchr(s,0,WIDTH) || !*s) return 0;
    for (;*s;s++) if (*s<32 || *s>126) return 0;
  }
  return !strcmp(p->arg[PLATFORM],"\"normal\"") &&
         !strncmp(p->arg[HOST],"\"",1) && p->arg[HOST][1]!='"' &&
         p->arg[AUTH][0]=='"' && p->arg[AUTH][1]!='"' &&
         !strncmp(p->arg[PUB],"1,\"",3) && p->arg[PUB][3]!='"' &&
         !strncmp(p->arg[SUB],"1,\"",3) && !strncmp(p->arg[KEEP],"\"keepalive\",",12) &&
         !strcmp(p->arg[TASK],"1,\"MQTT\"");
}
static int scan(W25Q512 *f)
{
  copies=usable=0;
  for (unsigned i=0;i<2;i++) {
    if (W25Q512_Read(f,CLOUD_BASE+i*4096U,sector,sizeof sector)!=HAL_OK) return 0;
    memcpy(&candidate,sector,sizeof candidate);
    unsigned j=sizeof candidate; /* Both sectors are reserved, including torn headers. */
    while (j<sizeof sector && sector[j]==255U) ++j;
    if (j==sizeof sector) usable|=1U<<i;
    if (candidate.magic!=MAGIC || candidate.crc!=checksum(&candidate) || !valid(&candidate.body)) continue;
    if (!copies || (int32_t)(candidate.generation-best.generation)>0) {
      best=candidate;
      selected=i;
      copies=1;
    } else if (candidate.generation==best.generation) {
      if (memcmp(&candidate,&best,sizeof best)) return 0;
      ++copies;
    }
  }
  return 1;
}
static int write_copy(W25Q512 *f,unsigned i)
{
  uint32_t addr=CLOUD_BASE+4096U*i;
  if (!(usable&(1U<<i))) return 0;
  if (W25Q512_Erase(f,addr,4096)!=HAL_OK ||
      W25Q512_Program(f,addr,(uint8_t*)&candidate,sizeof candidate)!=HAL_OK ||
      W25Q512_Read(f,addr,sector,sizeof candidate)!=HAL_OK) return 0;
  return memcmp(sector,&candidate,sizeof candidate)==0;
}

/* All replies, including authentication, stay private to this transaction. */
static char reply[2048], cmd[448];
static int transaction(UART_HandleTypeDef *u,const char *text)
{
  unsigned n=0;
  __HAL_UART_SEND_REQ(u,UART_RXDATA_FLUSH_REQUEST);
  __HAL_UART_CLEAR_FLAG(u,UART_CLEAR_OREF|UART_CLEAR_FEF|UART_CLEAR_NEF);
  if (HAL_UART_Transmit(u,(uint8_t*)text,(uint16_t)strlen(text),100)!=HAL_OK) return -1;
  uint32_t start=HAL_GetTick();
  while (HAL_GetTick()-start<450U) {
    Sensors_Poll();
    if (!(u->Instance->ISR&USART_ISR_RXNE_RXFNE)) continue;
    char c=(char)u->Instance->RDR;
    if (!c || n>=sizeof reply-1U) return -2;
    reply[n++]=c;
    reply[n]=0;
    if (c=='\n') {
      if (n>=6 && !memcmp(reply+n-6,"\r\nOK\r\n",6)) return 1;
      if (strstr(reply,"\r\nERROR\r\n") || strstr(reply,"\r\n+CME ERROR:")) return -2;
    }
  }
  return -1;
}

/* Reuse the bounded AT exchange on the auxiliary port. */
int Cloud_Signal(UART_HandleTypeDef *u)
{
  if (transaction(u,"AT+CSQ?\r\n")!=1) return -1;
  const char *s=strstr(reply,"+CSQ:");
  if (!s) return -1;
  s+=5;
  while (*s==' ') ++s;
  if (*s<'0' || *s>'9') return -1;
  int value=*s++-'0';
  if (*s>='0' && *s<='9') value=10*value+(*s++-'0');
  return (*s==',' && value<=31)?value:-1;
}

static int snapshot(UART_HandleTypeDef *u)
{
  memset(&live,0,sizeof live);
  for (unsigned i=0;i<COUNT;i++) {
    snprintf(cmd,sizeof cmd,"AT+%s=4%s\r\n",key[i],i==KEEP?",\"keepalive\",":"?");
    int rc=transaction(u,cmd);
    if (rc!=1) return rc;
    char prefix[64];
    snprintf(prefix,sizeof prefix,"+%s: 4%s",key[i],i==PUB || i==SUB?"\r\n":",");
    char *s=strstr(reply,prefix);
    if (!s) return -2;
    s+=strlen(prefix);
    char *end=strstr(s,"\r\n");
    if (!end || end==s || end-s>=WIDTH-2) return -2;
    *end=0;
    if (i==KEEP) {
      if (strncmp(s,"keepalive,",10)) return -2;
      snprintf(live.arg[i],WIDTH,"\"keepalive\",%s",s+10);
    } else {
      if ((i==PUB || i==SUB) && strncmp(s,"1,",2)) return -2;
      memcpy(live.arg[i],s,end-s);
    }
  }
  memset(reply,0,sizeof reply);
  return 1;
}
void Cloud_Begin(void)
{
  state="pending";
  ready=waiting=attempts=0;
}
int Cloud_Ready(void) { return ready; }

/* Repair only from the newest CRC-checked image. Never erase the selected slot. */
static void mirror(W25Q512 *f)
{
  if (copies==1) {
    candidate=best;
    if (write_copy(f,selected^1U)) copies=2;
    else ++failures;
  }
  state=copies==2?"verified":"degraded";
  scrub_at=HAL_GetTick()+(copies==2?21600000U:300000U);
}

void Cloud_Maintain(W25Q512 *f)
{
  if (!ready || (int32_t)(HAL_GetTick()-scrub_at)<0) return;
  /* A periodic scan must not silently downgrade the verified profile in RAM. */
  static Record trusted;
  trusted=best;
  if (!scan(f) || !copies || memcmp(&trusted,&best,sizeof best)) {
    best=trusted;
    copies=0;
    state="flash_error";
    ++failures;
    scrub_at=HAL_GetTick()+300000U;
    return;
  }
  mirror(f);
}

int Cloud_Save(W25Q512 *f,UART_HandleTypeDef *u)
{
  if (snapshot(u)!=1 || !valid(&live) || !scan(f) || usable!=3U) return 0;
  if (!copies || memcmp(&best.body,&live,sizeof live)) {
    memset(&candidate,0,sizeof candidate);
    candidate.magic=MAGIC;
    candidate.generation=copies?best.generation+1:1;
    candidate.body=live;
    candidate.crc=checksum(&candidate);
    unsigned target=copies?(selected^1U):0;
    if (!write_copy(f,target)) return 0;
    selected=target;
    best=candidate;
    copies=1;
  }
  mirror(f);
  ready=1;
  diff=attempts=waiting=0;
  return 1;
}

static int restore(UART_HandleTypeDef *u)
{
  int rc=transaction(u,"AT+DTUTASK=4,0,\"SOCK\"\r\n");
  if (rc!=1) return rc;
  for (unsigned i=0;i<COUNT;i++) {
    /* Apply all dependent settings when changing platform. Enable task last. */
    if (i!=TASK && !(diff&(1U<<i)) && !(diff&1U)) continue;
    snprintf(cmd,sizeof cmd,"AT+%s=4,%s\r\n",key[i],best.body.arg[i]);
    rc=transaction(u,cmd);
    memset(cmd,0,sizeof cmd);
    if (rc!=1) return rc;
  }
  rc=transaction(u,"AT+RESET\r\n");
  return rc==1?2:rc;
}

int Cloud_Check(W25Q512 *f,UART_HandleTypeDef *u)
{
  if (ready || (waiting && (int32_t)(HAL_GetTick()-retry_at)<0)) return 0;
  waiting=1;
  retry_at=HAL_GetTick()+12000U;
  if (!scan(f)) { state="flash_error"; return -2; }
  if (!copies) { state="no_valid_backup"; return -2; }
  int rc=snapshot(u);
  if (rc!=1) { ++failures; state="read_retry"; return rc==-1?-1:-3; }
  diff=0;
  for (unsigned i=0;i<COUNT;i++)
    if (strcmp(live.arg[i],best.body.arg[i])) diff|=1U<<i;
  if (!diff) {
    ready=1;
    mirror(f);
    attempts=0;
    return 1;
  }
  if (attempts>=2) {
    state="repair_backoff";
    retry_at=HAL_GetTick()+300000U;
    attempts=0;
    return -2;
  }
  ++attempts;
  rc=restore(u);
  if (rc==2) { ++repairs; state="rechecking"; }
  else { ++failures; state="write_retry"; return rc==-1?-1:-3; }
  return rc;
}

void Cloud_Status(char *out,unsigned size)
{
  snprintf(out,size,"{\"state\":\"%s\",\"copies\":%u,\"version\":%lu,\"diff\":%u,\"repairs\":%u,\"errors\":%u}",
    state,copies,(unsigned long)(copies?best.generation:0),diff,repairs,failures);
}
