#include "station_clock.h"
#include "station_guard.h"
#include "cloud_backup.h"
#include "modem_guard.h"
static ModemGuard modem;
#include "platform_json.h"
#include "vcp_ring.h"
#include "modem_console.h"
#include "rs485_sensors.h"
#include "flash_serial.h"
#include "main.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MODEM_BUFFER = 2048, COMMAND_MAX = 384, AT_WAIT_MS = 3000, AT_QUIET_MS = 450 };

typedef struct
{
  UART_HandleTypeDef *uart;
  uint8_t bytes[MODEM_BUFFER];
  uint16_t used;
  uint32_t dropped;
} ModemPort;

static ModemPort ports[2];
static unsigned selected = 1;
static char line[COMMAND_MAX];
static unsigned length;
static uint32_t last_input;
static unsigned collecting;
static unsigned overflow;
static ModemPort *clock_port;
static uint32_t query_tick;
static unsigned sync_uart;
static char utc_line[64];
static unsigned utc_len;
static uint32_t pending_epoch;
static int reply_done;

/* Consume only the clock query on the auxiliary UART. The console remains responsive. */
static int time_byte(ModemPort *port, uint8_t byte)
{
  if (port!=clock_port || reply_done) return 0;
  if (byte=='\r') return 1;
  if (byte!='\n') {
    if (utc_len<sizeof utc_line-1) utc_line[utc_len++]=(char)byte;
    else reply_done=-1;
    return 1;
  }
  utc_line[utc_len]=0;
  utc_len=0;
  if (strncmp(utc_line,"+UTC:",5)==0) {
    char *s=utc_line+5;
    while (*s==' ') ++s;
    int quoted=*s=='"';
    if (quoted) ++s;
    uint64_t epoch=0;
    unsigned count=0;
    while (*s>='0' && *s<='9' && count<10) {
      epoch=epoch*10U+(*s++-'0');
      ++count;
    }
    if (pending_epoch) { reply_done=-1; return 1; }
    if (count==10 && (quoted ? !strcmp(s,"\"") : !*s) &&
        epoch>=1704067200ULL && epoch<4102444800ULL)
      pending_epoch=(uint32_t)epoch;
    else reply_done=-1;
  } else if (!strcmp(utc_line,"OK")) reply_done=1;
  else if (strstr(utc_line,"ERROR")) reply_done=-1;
  else if (*utc_line && strcmp(utc_line,"AT+UTC?")) {
    /* Preserve unrelated complete modem lines when available. */
    size_t len=strlen(utc_line);
    if (len+2U<=sizeof port->bytes-port->used) {
      memcpy(port->bytes+port->used,utc_line,len);
      port->used+=len;
      port->bytes[port->used++]='\r';
      port->bytes[port->used++]='\n';
    } else port->dropped+=len+2;
  }
  return 1;
}

/* A running RTC is never moved by a day-scale jump. Smaller jumps and cold
   starts require a second progressing sample, preferably via the other UART. */
static uint32_t confirm_epoch, confirm_tick, rejected_time;
static int time_acceptable(uint32_t epoch)
{
  uint32_t current=(uint32_t)(StationClock_Now()/1000ULL);
  uint32_t error=current>epoch?current-epoch:epoch-current;
  if (current && error<=5U) { confirm_epoch=0; return 1; }
  if (current && error>=86400U) {
    ++rejected_time; confirm_epoch=0; return -1;
  }
  uint32_t now=HAL_GetTick(),elapsed=now-confirm_tick;
  if (confirm_epoch && elapsed>=4000U && elapsed<=90000U) {
    uint32_t expected=confirm_epoch+elapsed/1000U;
    if (epoch>confirm_epoch && epoch+2U>=expected && epoch<=expected+2U) {
      confirm_epoch=0; return 1;
    }
    ++rejected_time;
    confirm_epoch=0;
    return -1;
  }
  confirm_epoch=epoch;
  confirm_tick=now;
  return 0;
}

static void time_poll(void)
{
  if (clock_port) {
    if (!reply_done && HAL_GetTick()-query_tick<1500U) return;
    clock_port=NULL;
    int decision=(reply_done==1 && pending_epoch && HAL_GetTick()-query_tick<=1500U)
                  ?time_acceptable(pending_epoch):-1;
    if (!decision) {
      StationClock_ConfirmLater();
      sync_uart^=1U;
    } else if (decision<0 || !StationClock_Set(pending_epoch)) {
      StationClock_Retry();
      sync_uart^=1U;
    }
    return;
  }
  if (collecting || !StationClock_Due()) return;
  clock_port=&ports[sync_uart];
  pending_epoch=0;
  utc_len=0;
  reply_done=0;
  query_tick=HAL_GetTick();
  const uint8_t query[]="AT+UTC?\r\n";
  if (HAL_UART_Transmit(clock_port->uart,query,sizeof query-1,100)!=HAL_OK)
    reply_done=-1;
}

static HAL_StatusTypeDef enable_fifo(UART_HandleTypeDef *uart)
{
  return HAL_UARTEx_EnableFifoMode(uart);
}

HAL_StatusTypeDef ModemConsole_Init(UART_HandleTypeDef *uart4, UART_HandleTypeDef *uart5)
{
  Cloud_Begin();
  modem.since=HAL_GetTick();
  ports[0].uart = uart4;
  ports[1].uart = uart5;
  if (enable_fifo(uart4) != HAL_OK || enable_fifo(uart5) != HAL_OK)
  {
    return HAL_ERROR;
  }
  return HAL_OK;
}

static void receive(ModemPort *port)
{
  USART_TypeDef *uart = port->uart->Instance;
  uint32_t status = uart->ISR;
  if ((status & (USART_ISR_PE | USART_ISR_FE | USART_ISR_NE | USART_ISR_ORE)) != 0U)
  {
    uart->ICR = USART_ICR_PECF | USART_ICR_FECF | USART_ICR_NECF | USART_ICR_ORECF;
    ++port->dropped;
  }
  unsigned budget=256;
  while (budget-- && (status & USART_ISR_RXNE_RXFNE) != 0U)
  {
    const uint8_t byte = (uint8_t)uart->RDR;
    if (time_byte(port,byte)) { status=uart->ISR; continue; }
    if (port->used < sizeof port->bytes)
    {
      port->bytes[port->used++] = byte;
    }
    else
    {
      ++port->dropped;
    }
    status = uart->ISR;
  }
}

static void poll_modems(void)
{
  receive(&ports[0]);
  receive(&ports[1]);
}

static void send_response(UART_HandleTypeDef *uart, const char *status,
                          const uint8_t *bytes, uint16_t size)
{
  (void)uart;
  char header[40];
  const int n = snprintf(header, sizeof header, "ML1 %s %u\r\n", status, (unsigned)size);
  if (n>0 && (size_t)n<sizeof header)
    (void)Vcp_Frame(header,(uint16_t)n,bytes,size,100);
}

static void text_response(UART_HandleTypeDef *uart, const char *status, const char *text)
{
  send_response(uart, status, (const uint8_t *)text, (uint16_t)strlen(text));
}

static void send_capture(UART_HandleTypeDef *debug, ModemPort *port)
{
  const char *status = port->dropped != 0U ? "RX_LOSS" : (port->used != 0U ? "OK" : "NO_DATA");
  send_response(debug, status, port->bytes, port->used);
  port->used = 0;
  port->dropped = 0;
}

static void at_command(UART_HandleTypeDef *debug, ModemPort *port, const char *command)
{
  uint8_t packet[COMMAND_MAX + 2];
  const size_t size = strlen(command);
  if (size < 2U || command[0] != 'A' || command[1] != 'T')
  {
    text_response(debug, "ERROR", "Expected an AT command.\r\n");
    return;
  }

  receive(port);
  port->used = 0;
  port->dropped = 0;
  memcpy(packet, command, size);
  packet[size] = '\r';
  packet[size + 1] = '\n';
  if (HAL_UART_Transmit(port->uart, packet, (uint16_t)(size + 2U), 200) != HAL_OK)
  {
    text_response(debug, "ERROR", "Module UART transmit failed.\r\n");
    return;
  }

  const uint32_t start = HAL_GetTick();
  uint32_t activity = start;
  while (HAL_GetTick() - start < AT_WAIT_MS)
  {
    const uint16_t count = port->used;
    Sensors_Poll();
    poll_modems();
    if (count != port->used)
    {
      activity = HAL_GetTick();
    }
    if (port->used == sizeof port->bytes ||
        (port->used != 0U && HAL_GetTick() - activity >= AT_QUIET_MS))
    {
      break;
    }
  }
  send_capture(debug, port);
}

/* Private 4 KiB sector. Refuse to erase unrecognized contents. */
/* Legacy UPL2 is read only during migration. Two reserved UPL3 sectors. */
#define PLAN_OFFSET 0x03FF0000U
#define PLAN_MAGIC 0x324C5055U
#define PLAN_V3 0x334C5055U
#define PLAN_BASE 0x03FF3000U
#define PLAN_SEAL 0x98B62E41U
static uint32_t upload_ms, due, sent, skipped, last_seq, send_failures;
static unsigned loaded, holding;
static uint32_t hold_since;
static uint32_t plan[1024];
typedef struct { uint32_t magic,version,seconds,crc,seal; } PlanRecord;
static PlanRecord active_plan;
static unsigned plan_copies,plan_slot;
static int plan_valid(uint32_t s) { return !s || (s>=5U && s<=86400U); }
static uint32_t plan_crc(const PlanRecord *r)
{
  const uint8_t *p=(const uint8_t*)r;
  uint32_t c=~0U;
  for (unsigned i=0;i<12;i++) {
    c^=p[i];
    for (unsigned j=0;j<8;j++) c=(c>>1)^((c&1U)?0xedb88320U:0U);
  }
  return ~c;
}
static int plan_write(W25Q512 *f,unsigned slot,const PlanRecord *r)
{
  uint32_t a=PLAN_BASE+slot*4096U;
  PlanRecord check;
  if (W25Q512_Erase(f,a,4096U)!=HAL_OK ||
      W25Q512_Program(f,a,(const uint8_t*)r,16)!=HAL_OK ||
      W25Q512_Read(f,a,(uint8_t*)&check,16)!=HAL_OK || memcmp(&check,r,16) ||
      W25Q512_Program(f,a+16U,(const uint8_t*)&r->seal,4)!=HAL_OK) return 0;
  return W25Q512_Read(f,a,(uint8_t*)&check,sizeof check)==HAL_OK && !memcmp(&check,r,sizeof check);
}
static int plan_scan(W25Q512 *f)
{
  plan_copies=0;
  int can_migrate=1;
  for (unsigned i=0;i<2;i++) {
    PlanRecord r;
    if (W25Q512_Read(f,PLAN_BASE+i*4096U,(uint8_t*)plan,sizeof plan)!=HAL_OK) return 0;
    memcpy(&r,plan,sizeof r);
    for (unsigned j=5;j<1024;j++) if (plan[j]!=UINT32_MAX) return 0;
    if (r.seal==PLAN_SEAL) can_migrate=0;
    if (r.magic!=PLAN_V3 || r.seal!=PLAN_SEAL || !plan_valid(r.seconds) || r.crc!=plan_crc(&r)) continue;
    if (plan_copies && r.version==active_plan.version && r.seconds!=active_plan.seconds) return 0;
    if (!plan_copies || (int32_t)(r.version-active_plan.version)>0) {
      active_plan=r; plan_slot=i; plan_copies=1;
    } else if (r.version==active_plan.version) ++plan_copies;
  }
  if (plan_copies) return 1;
  if (!can_migrate || W25Q512_Read(f,PLAN_OFFSET,(uint8_t*)plan,sizeof plan)!=HAL_OK) return 0;
  for (unsigned i=4;i<1024;i++) if (plan[i]!=UINT32_MAX) return 0;
  uint32_t seconds=0;
  if (plan[0]!=UINT32_MAX || plan[1]!=UINT32_MAX || plan[2]!=UINT32_MAX || plan[3]!=UINT32_MAX) {
    if (plan[0]!=PLAN_MAGIC || plan[1]!=~PLAN_MAGIC || plan[2]!=~plan[3] || !plan_valid(plan[2])) return 0;
    seconds=plan[2];
  }
  active_plan=(PlanRecord){PLAN_V3,1,seconds,0,PLAN_SEAL};
  active_plan.crc=plan_crc(&active_plan);
  return 1;
}
static int plan_commit(W25Q512 *f,uint32_t seconds)
{
  PlanRecord r=active_plan;
  if (seconds!=r.seconds) {
    r.version++; r.seconds=seconds; r.crc=plan_crc(&r);
  }
  if (!plan_copies || seconds!=active_plan.seconds) {
    unsigned target=plan_copies?(plan_slot^1U):0;
    if (!plan_write(f,target,&r)) return 0;
    active_plan=r; plan_slot=target; plan_copies=1;
  }
  if (plan_copies==1 && plan_write(f,plan_slot^1U,&active_plan)) plan_copies=2;
  return 1;
}
static int read_interval(W25Q512 *f,uint32_t *seconds)
{
  if (!plan_scan(f) || !plan_commit(f,active_plan.seconds)) return 0;
  *seconds=active_plan.seconds;
  return 1;
}
static int save_interval(W25Q512 *f,uint32_t seconds)
{
  return plan_valid(seconds) && plan_scan(f) && plan_commit(f,seconds);
}

/* AT+SEND has no acknowledgement. Probe channel 4 before handing over
   a fresh sample. Keep unsolicited bytes in the console capture. */
static uint32_t offline, probe_errors, tx_errors, stale, retries;
static uint32_t uart_rebuilds, last_rebuild;
static void port_fault(void)
{
  uint32_t now=HAL_GetTick();
  Modem_Observe(&modem,now,0);
  if (modem.misses<2U || (uart_rebuilds && now-last_rebuild<30000U)) return;
  UART_HandleTypeDef *u=ports[1].uart;
  last_rebuild=now;
  ++uart_rebuilds;
  HAL_UART_Abort(u);
  u->Init.BaudRate=115200U;
  if (HAL_UART_Init(u)==HAL_OK) (void)HAL_UARTEx_EnableFifoMode(u);
}

static uint32_t last_send_fault, consecutive_send_faults;
static void send_result(int ok)
{
  if (ok) { consecutive_send_faults=0; return; }
  ++tx_errors;
  uint32_t now=HAL_GetTick();
  if (consecutive_send_faults && now-last_send_fault<MODEM_GAP_MS) return;
  last_send_fault=now;
  if (consecutive_send_faults<3U) ++consecutive_send_faults;
  modem.misses=consecutive_send_faults-1U;
  modem.last_miss=now-MODEM_GAP_MS;
  port_fault();
}

static int channel_ready(void)
{
  if (modem.phase!=MODEM_RUN) return 0;
  static const uint8_t query[]="AT+DTUSTATE=4\r\n";
  ModemPort *p=&ports[1];
  receive(p);
  if (HAL_UART_Transmit(p->uart,query,sizeof query-1,100)!=HAL_OK) {
    ++tx_errors;
    port_fault();
    return 0;
  }
  char linebuf[64];
  unsigned len=0;
  int state=-1;
  uint32_t start=HAL_GetTick();
  USART_TypeDef *u=p->uart->Instance;
  while (HAL_GetTick()-start<1200U) {
    Sensors_Poll();
    receive(&ports[0]);
    if (u->ISR & (USART_ISR_ORE|USART_ISR_FE|USART_ISR_PE|USART_ISR_NE)) {
      receive(p);
      break;
    }
    if (!(u->ISR & USART_ISR_RXNE_RXFNE)) continue;
    char c=(char)u->RDR;
    if (c=='\r') continue;
    if (c!='\n') {
      if (!c || len>=sizeof linebuf-1) break;
      linebuf[len++]=c;
      continue;
    }
    linebuf[len]=0;
    if (!strcmp(linebuf,"+DTUSTATE: 4,1") || !strcmp(linebuf,"+DTUSTATE:4,1")) state=1;
    else if (!strcmp(linebuf,"+DTUSTATE: 4,0") || !strcmp(linebuf,"+DTUSTATE:4,0")) state=0;
    else if (!strcmp(linebuf,"OK") && state>=0) {
      Modem_Observe(&modem,HAL_GetTick(),1);
      if (!state) ++offline;
      return state;
    } else if (strstr(linebuf,"ERROR") || !strcmp(linebuf,"OK")) {
      port_fault();
      ++probe_errors;
      return 0;
    }
    else if (len && strcmp(linebuf,"AT+DTUSTATE=4")) {
      if (p->used+len+1<=sizeof p->bytes) {
        memcpy(p->bytes+p->used,linebuf,len);
        p->used+=len;
        p->bytes[p->used++]='\n';
      } else ++p->dropped;
    }
    len=0;
  }
  ++probe_errors;
  port_fault();
  return 0;
}

static const char *weather_packet(int transmit)
{
    static const char prefix[] = "AT+SEND=\"4[1]\",";
    static char packet[512];
    if (transmit && (!Cloud_Ready() || clock_port==&ports[1] || !channel_ready())) return NULL;
    if (!Sensors_WeatherFresh() || !weather_utc_ms) return NULL;
    memcpy(packet,prefix,sizeof prefix-1U);
    int len=Platform_Format(packet+sizeof prefix-1U,sizeof packet-sizeof prefix-2U,weather_utc_ms);
    if (!len) return NULL;
    int n=len+sizeof prefix-1U;
    packet[n++]='\r';
    packet[n++]='\n';
    if (transmit && HAL_UART_Transmit(ports[1].uart,(uint8_t*)packet,(uint16_t)n,200)!=HAL_OK) {
      send_result(0);
      return NULL;
    }
    if (transmit) send_result(1);
    packet[n-2]=0;
    return packet+sizeof prefix-1;
}

/* A bounded run never changes the schedule in external flash. */
#define HISTORY_COUNT 16U
static struct {
  uint32_t number;
  char data[604];
} history[HISTORY_COUNT];
static unsigned trial;
static uint32_t trial_begin, trial_end;

static void audit_packet(uint32_t now, const char *packet)
{
  unsigned i=sent%HISTORY_COUNT;
  history[i].number=sent;
  snprintf(history[i].data,sizeof history[i].data,
    "{\"number\":%lu,\"tick_ms\":%lu,\"seq\":%lu,\"payload\":%s}",
    (unsigned long)sent,(unsigned long)now,(unsigned long)last_seq,packet);
}

static void upload_poll(W25Q512 *flash)
{
  uint32_t now=HAL_GetTick();
  if (!loaded) {
    static uint32_t retry_load;
    if (retry_load && (int32_t)(now-retry_load)<0) return;
    uint32_t seconds;
    if (!read_interval(flash,&seconds)) { retry_load=now+10000U; return; }
    retry_load=0;
    upload_ms=seconds*1000U;
    loaded=1;
    due=now+MODEM_BOOT_MS;
  }
  if (trial && (int32_t)(now-trial_end)>=0) {
    trial=0;
    upload_ms=0;
  }
  static uint32_t retry_at;
  static unsigned retrying;
  if (!upload_ms) { retrying=0; return; }
  if (modem.phase!=MODEM_RUN || !Cloud_Ready()) return;
  if ((int32_t)(now-due)<0) return;
  if (retrying && (int32_t)(now-retry_at)<0) return;
  if (now-due<2500U && clock_port==&ports[1]) return;
  if (trial && trial_end-now<1500U) { ++skipped; due=trial_end; return; }
  const char *packet=NULL;
  if (Sensors_WeatherFresh() && weather_utc_ms && weather_info.good!=last_seq)
    { packet=weather_packet(1); if (!packet) ++send_failures; }
  else ++stale;
  if (!packet && !retrying && HAL_GetTick()-due<2500U) {
    ++retries;
    retrying=1;
    retry_at=HAL_GetTick()+1000U;
    return;
  }
  retrying=0;
  if (packet) {
    ++sent;
    last_seq=weather_info.good;
    audit_packet(now,packet);
  } else ++skipped;
  uint32_t intervals=(HAL_GetTick()-due)/upload_ms+1U;
  skipped+=intervals-1U;
  due+=intervals*upload_ms;
}

static void modem_service(W25Q512 *flash)
{
  uint32_t now=HAL_GetTick();
  int active=upload_ms && (!trial || (int32_t)(now-trial_end)<0);
  int edge=Modem_Step(&modem,now,active);
  if (edge) {
    HAL_GPIO_WritePin(ML307C_EN_GPIO_Port,ML307C_EN_Pin,edge>0 ? GPIO_PIN_SET : GPIO_PIN_RESET);
    clock_port=NULL;
    if (edge<0) {
      consecutive_send_faults=0;
      Cloud_Begin();
      StationClock_Force();
      if (active && !trial) due=now+MODEM_BOOT_MS;
    }
  }
  if (modem.phase!=MODEM_RUN || holding) return;
  time_poll();
  if (!Cloud_Ready()) {
    if (clock_port || collecting) return;
    int result=Cloud_Check(flash,ports[1].uart);
    if ((result==-1 || result==-3) && active) port_fault();
    if (result==2) {
      modem.phase=MODEM_BOOT;
      modem.since=HAL_GetTick();
      modem.misses=0;
      StationClock_Force();
    }
    if (result==1) {
      Modem_Observe(&modem,HAL_GetTick(),1);
      if (active && !trial) due=HAL_GetTick()+300U;
    }
    return;
  }
  if (!collecting && !clock_port && (!upload_ms || (int32_t)(due-now)>2500)) Cloud_Maintain(flash);
  /* Keep supervising the DTU even if a sensor or RTC is unavailable. */
  if (active && !collecting && !clock_port && now-modem.last_probe>=MODEM_CHECK_MS &&
      ((int32_t)(now-due)<0 || !Sensors_WeatherFresh() || !weather_utc_ms ||
       weather_info.good==last_seq)) (void)channel_ready();
}

/* Independent telemetry, never mixed into weather payloads or status strings. */
#define HEALTH_TOPIC "device/" DEVICE_ID "/health"
#define HEALTH_PERIOD 60000U
static uint32_t health_sent, health_skipped;
static char last_health[600];

static void health_poll(void)
{
  static uint32_t prev, next;
  static uint64_t uptime;
  static int armed;
  uint32_t now=HAL_GetTick();
  uptime+=(uint32_t)(now-prev);
  prev=now;
  if (!upload_ms || !Cloud_Ready() || modem.phase!=MODEM_RUN) {
    armed=0;
    return;
  }
  if (!armed) { next=now+3500U; armed=1; }
  if ((int32_t)(now-next)<0 || collecting || clock_port) return;
  /* Leave time for the next weather deadline, including both AT timeouts. */
  if ((int32_t)(due-now)<2400 || (trial && (int32_t)(trial_end-now)<2400)) return;
  next+=((now-next)/HEALTH_PERIOD+1U)*HEALTH_PERIOD;
  if (!channel_ready()) { ++health_skipped; return; }
  int signal=Cloud_Signal(ports[0].uart);
  char csq[12]="null", iso[25], stamp[30]="null";
  if (signal>=0) snprintf(csq,sizeof csq,"%u",(unsigned)signal);
  int valid=StationClock_Format(StationClock_Now(),iso);
  if (valid) snprintf(stamp,sizeof stamp,"\"%s\"",iso);
  static const char prefix[]="AT+PUB=4,1,\"" HEALTH_TOPIC "\",";
  static char packet[sizeof prefix+sizeof last_health+2];
  memcpy(packet,prefix,sizeof prefix-1);
  char *body=packet+sizeof prefix-1;
  int n=snprintf(body,sizeof last_health,
    "{\"protocol_version\":\"1.0\",\"device_id\":\"" DEVICE_ID "\",\"firmware\":\"1.1.1\","
    "\"timestamp\":%s,\"uptime_s\":%lu,\"signal_csq\":%s,\"mqtt_connected\":true,"
    "\"weather_online\":%s,\"soil_enabled\":%s,\"soil_online\":%s,\"rtc_valid\":%s,"
    "\"reset_reason\":\"%s\",\"watchdog_resets\":%lu,\"modem_resets\":%lu,"
    "\"weather_errors\":%lu,\"upload_sent\":%lu,\"upload_skipped\":%lu,"
    "\"upload_failures\":%lu,\"pending_records\":null}",
    stamp,(unsigned long)((uptime+(uint32_t)(HAL_GetTick()-now))/1000U),csq,
    Sensors_WeatherFresh()?"true":"false",Sensors_SoilEnabled()?"true":"false",
    Sensors_SoilFresh()?"true":"false",valid?"true":"false",Guard_Cause(),
    (unsigned long)Guard_Trips(),(unsigned long)modem.resets,
    (unsigned long)weather_info.failed,(unsigned long)sent,(unsigned long)skipped,
    (unsigned long)send_failures);
  if (n<=0 || (unsigned)n>=sizeof last_health) { ++health_skipped; return; }
  body[n]='\r';
  body[n+1]='\n';
  if (HAL_UART_Transmit(ports[1].uart,(uint8_t*)packet,(uint16_t)(sizeof prefix-1+n+2),200)!=HAL_OK) {
    ++health_skipped;
    ++tx_errors;
    return;
  }
  memcpy(last_health,body,n);
  last_health[n]=0;
  ++health_sent;
}

static void run_command(UART_HandleTypeDef *debug, W25Q512 *flash)
{
  ModemPort *port = &ports[selected];
  if (modem.phase==MODEM_OFF && (!strncmp(line,"at ",3) || !strncmp(line,"baud ",5))) {
    text_response(debug,"BUSY","EN power cycle in progress");
    return;
  }
  if (clock_port==port && (!strncmp(line,"at ",3) || !strncmp(line,"baud ",5))) {
    text_response(debug,"BUSY","UTC sync in progress; retry");
    return;
  }
  if (strcmp(line, "help") == 0)
  {
    text_response(debug, "OK",
                  "@backup [save] | @health | @recovery | @report | @modem | @link | @probe | @trial | @sample N | @time | @sync | @demo 0|1 | @upload [0|5..86400] | @vcp | @echo <text> | @info | @config | @bus <1|2> <0|1> <id> <baud> <ms> | @ping\r\n"
                  "@weather | @weather_send | @sensors | @status | @port 4 | @port 5 | @baud 115200 | @at ATI | @read\r\n");
  }
  else if (!strcmp(line,"backup") || !strcmp(line,"backup save")) {
    char msg[180];
    if (line[6]) {
      if (modem.phase!=MODEM_RUN || clock_port || !channel_ready() ||
          !Cloud_Save(flash,ports[1].uart)) {
        text_response(debug,"ERROR","Backup failed: verify module, connection and flash");
        return;
      }
    }
    Cloud_Status(msg,sizeof msg);
    text_response(debug,"OK",msg);
  }
  else if (!strcmp(line,"report")) {
    static char report[800];
    snprintf(report,sizeof report,"{\"topic\":\"" HEALTH_TOPIC "\",\"period_s\":60,\"submitted\":%lu,"
             "\"skipped\":%lu,\"last\":%s}",(unsigned long)health_sent,
             (unsigned long)health_skipped,health_sent?last_health:"null");
    text_response(debug,"OK",report);
  }
  else if (!strcmp(line,"recovery")) {
    char msg[300];
    snprintf(msg,sizeof msg,"{\"flash_id\":%lu,\"flash_recovered\":%lu,\"flash_errors\":%lu,"
       "\"plan_copies\":%u,\"plan_version\":%lu,\"uart_rebuilds\":%lu,\"time_rejected\":%lu,\"time_pending\":%u}",
       (unsigned long)flash->jedec_id,(unsigned long)flash->recoveries,(unsigned long)flash->init_errors,
       plan_copies,(unsigned long)active_plan.version,(unsigned long)uart_rebuilds,
       (unsigned long)rejected_time,confirm_epoch!=0);
    text_response(debug,"OK",msg);
  }
  else if (!strcmp(line,"health")) {
    char msg[256];
    Guard_Report(msg,sizeof msg);
    text_response(debug,"OK",msg);
  }
  else if (!strcmp(line,"modem")) {
    uint32_t now=HAL_GetTick();
    uint32_t limit=modem.phase==MODEM_BOOT ? MODEM_BOOT_MS : MODEM_OFF_MS;
    uint32_t age=now-modem.since;
    char msg[224];
    snprintf(msg,sizeof msg,"{\"phase\":\"%s\",\"wait_ms\":%lu,\"misses\":%lu,\"en_resets\":%lu,"
             "\"cooldown_ms\":%lu,\"plan_loaded\":%u,\"enabled\":%u}",
             modem.phase==MODEM_OFF?"off":modem.phase==MODEM_BOOT?"boot":"run",
             (unsigned long)(modem.phase==MODEM_RUN || age>=limit ? 0 : limit-age),
             (unsigned long)modem.misses,(unsigned long)modem.resets,
             (unsigned long)(modem.cooldown ? MODEM_COOLDOWN_MS-(now-modem.last_reset) : 0),
             loaded,upload_ms!=0);
    text_response(debug,"OK",msg);
  }
  else if (!strcmp(line,"probe")) {
    if (modem.phase!=MODEM_RUN) { text_response(debug,"BUSY","ML307C starting"); return; }
    uint32_t previous=offline;
    if (clock_port==&ports[1]) text_response(debug,"BUSY","Clock query active");
    else if (channel_ready()) text_response(debug,"OK","online");
    else if (offline!=previous) text_response(debug,"OK","offline");
    else text_response(debug,"ERROR","Channel status unavailable");
  }
  else if (!strcmp(line,"link")) {
    char msg[208];
    snprintf(msg,sizeof msg,"{\"offline\":%lu,\"probe_errors\":%lu,\"tx_errors\":%lu,\"stale\":%lu,\"retries\":%lu}",
      (unsigned long)offline,(unsigned long)probe_errors,(unsigned long)tx_errors,
      (unsigned long)stale,(unsigned long)retries);
    text_response(debug,"OK",msg);
  }
  else if (!strcmp(line,"time") || !strcmp(line,"sync"))
  {
    if (!strcmp(line,"sync")) StationClock_Force();
    char buf[320];
    StationClock_Report(buf,sizeof buf);
    text_response(debug,"OK",buf);
  }
  else if (!strcmp(line,"demo 0") || !strcmp(line,"demo 1"))
  {
    Platform_Demo(line[5]=='1');
    text_response(debug,"OK",line[5]=='1'?"Winter demo before first real soil sample only":"No simulated soil");
  }
  else if (strcmp(line,"vcp")==0)
  {
    char counters[256];
    Vcp_Report(counters,sizeof counters);
    text_response(debug,"OK",counters);
  }
  else if (strncmp(line,"echo ",5)==0)
  {
    text_response(debug,"OK",line+5);
  }
  else if (strcmp(line,"ping")==0)
  {
    text_response(debug,"OK","pong");
  }
  else if (strcmp(line,"info")==0)
  {
    char msg[256];
    snprintf(msg,sizeof msg,
      "{\"board\":\"LSTY_H7_4G\",\"console\":2,\"tick_ms\":%lu,\"cpu_mhz\":%lu,"
      "\"jedec\":\"%06lX\",\"uart\":%u,\"baud\":%lu,\"vcp\":%lu,\"rx_loss\":%lu}",
      (unsigned long)HAL_GetTick(),(unsigned long)(SystemCoreClock/1000000U),
      (unsigned long)flash->jedec_id,4U+selected,(unsigned long)port->uart->Init.BaudRate,
      (unsigned long)debug->Init.BaudRate,(unsigned long)port->dropped);
    text_response(debug,"OK",msg);
  }
  else if (strcmp(line,"config")==0 || strncmp(line,"bus ",4)==0)
  {
    if (line[0]=='b' && !Sensors_Configure(line+4))
    {
      text_response(debug,"ERROR","bus 1..2 0..1 1..254 1200..115200 1000..60000");
      return;
    }
    char msg[128];
    Sensors_ConfigReport(msg,sizeof msg);
    text_response(debug,"OK",msg);
  }
  else if (strcmp(line, "weather") == 0 || strcmp(line, "weather_send") == 0)
  {
    /* One fresh weather sample to ML307C UART1, DTU channel 4, topic slot 1. */
    if (!Sensors_WeatherFresh())
    {
      text_response(debug, "ERROR", "No fresh weather sample");
      return;
    }
    if (!weather_utc_ms) {
      text_response(debug,"ERROR","Waiting for UTC time and a fresh sample");
      return;
    }
    const char *json=weather_packet(strcmp(line,"weather_send")==0);
    text_response(debug,json ? "OK" : "ERROR",json ? json : "Check @link and @probe for channel or TX failure");
  }
  else if (!strncmp(line,"sample ",7)) {
    char *end;
    unsigned long requested=strtoul(line+7,&end,10);
    unsigned i=requested%HISTORY_COUNT;
    if (!requested || *end || history[i].number!=requested)
      text_response(debug,"ERROR","Sample not in history");
    else text_response(debug,"OK",history[i].data);
  }
  else if (!strcmp(line,"trial")) {
    if (modem.phase!=MODEM_RUN || upload_ms || !weather_utc_ms || !Sensors_WeatherFresh()) {
      text_response(debug,"ERROR","Requires idle uploader, UTC and a fresh sample");
      return;
    }
    memset(history,0,sizeof history);
    sent=skipped=last_seq=send_failures=0;
    trial=1;
    upload_ms=10000;
    trial_begin=due=HAL_GetTick()+1000U;
    trial_end=trial_begin+3600000U;
    text_response(debug,"OK","360 slots, 10 seconds, volatile");
  }
  else if (!strcmp(line,"upload hold")) {
    if (!loaded || trial || clock_port || modem.phase!=MODEM_RUN) {
      text_response(debug,"BUSY","Wait for startup or end trial");
      return;
    }
    holding=1;
    hold_since=HAL_GetTick();
    upload_ms=0;
    text_response(debug,"OK","Temporary pause");
  }
  else if (strcmp(line,"upload")==0 || strncmp(line,"upload ",7)==0)
  {
    if (line[6]) {
      char *end;
      unsigned long seconds=strtoul(line+7,&end,10);
      if (end==line+7 || *end || seconds>86400 || (seconds && seconds<5)) {
        text_response(debug,"ERROR","Use upload 0 or upload 5..86400");
        return;
      }
      if (!save_interval(flash,seconds)) {
        text_response(debug,"ERROR","Storage unavailable; schedule unchanged");
        return;
      }
      holding=0;
      trial=0;
      trial_begin=trial_end=0;
      memset(history,0,sizeof history);
      loaded=1;
      upload_ms=seconds*1000U;
      due=HAL_GetTick()+500U;
      sent=skipped=last_seq=send_failures=0;
    }
    char msg[160];
    snprintf(msg,sizeof msg,"{\"seconds\":%lu,\"sent\":%lu,\"skipped\":%lu,\"last_seq\":%lu,\"trial\":%u,\"start_ms\":%lu,\"end_ms\":%lu}",
      (unsigned long)upload_ms/1000UL,(unsigned long)sent,(unsigned long)skipped,(unsigned long)last_seq,trial,(unsigned long)trial_begin,(unsigned long)trial_end);
    text_response(debug,"OK",msg);
  }
  else if (strcmp(line, "sensors") == 0)
  {
    static char report[640];
    Sensors_Report(report, sizeof report);
    text_response(debug, "OK", report);
  }
  else if (strcmp(line, "status") == 0)
  {
    char status[120];
    (void)snprintf(status, sizeof status, "UART%u selected, %lu baud, 8N1. EN=%s. Pending RX=%u.\r\n",
                   4U + selected, (unsigned long)port->uart->Init.BaudRate,
                   HAL_GPIO_ReadPin(ML307C_EN_GPIO_Port, ML307C_EN_Pin) == GPIO_PIN_RESET
                     ? "low" : "high", (unsigned)port->used);
    text_response(debug, "OK", status);
  }
  else if (strcmp(line, "port 4") == 0 || strcmp(line, "port 5") == 0)
  {
    selected = (unsigned)(line[5] - '4');
    text_response(debug, "OK", selected == 0U ? "UART4 selected.\r\n" : "UART5 selected.\r\n");
  }
  else if (strncmp(line, "baud ", 5U) == 0)
  {
    char *end;
    const unsigned long baud = strtoul(line + 5, &end, 10);
    if (*end != '\0' || baud < 1200UL || baud > 115200UL)
    {
      text_response(debug, "ERROR", "Use an integer baud rate from 1200 to 115200.\r\n");
      return;
    }

    port->uart->Init.BaudRate = (uint32_t)baud;
    if (HAL_UART_Init(port->uart) != HAL_OK || enable_fifo(port->uart) != HAL_OK)
    {
      text_response(debug, "ERROR", "MCU UART reconfiguration failed.\r\n");
      return;
    }
    port->used = 0;
    port->dropped = 0;
    text_response(debug, "OK", "MCU UART baud rate updated.\r\n");
  }
  else if (strncmp(line, "at ", 3U) == 0)
  {
    at_command(debug, port, line + 3);
  }
  else if (strcmp(line, "read") == 0)
  {
    send_capture(debug, port);
  }
  else
  {
    text_response(debug, "ERROR", "Unknown command. Use @help.\r\n");
  }
}

void ModemConsole_Poll(W25Q512 *flash, UART_HandleTypeDef *debug)
{
  poll_modems();
  if (holding && HAL_GetTick()-hold_since>=180000U) {
    holding=0;
    loaded=0;
    Cloud_Begin();
  }
  static uint32_t last_plan_check;
  if (loaded && !holding && !collecting && !clock_port &&
      HAL_GetTick()-last_plan_check>=(plan_copies<2?300000U:21600000U) &&
      (!upload_ms || (int32_t)(due-HAL_GetTick())>2500)) {
    last_plan_check=HAL_GetTick();
    PlanRecord trusted=active_plan;
    if (plan_scan(flash) && plan_copies && !memcmp(&trusted,&active_plan,sizeof trusted)) {
      if (plan_copies<2) (void)plan_commit(flash,trusted.seconds);
    } else {
      active_plan=trusted;
      plan_copies=0;
    }
  }
  modem_service(flash);
  upload_poll(flash);
  health_poll();
  if (collecting != 0U && HAL_GetTick() - last_input >= 3000U)
  {
    collecting = 0;
  }

  /* Amortize modem and sensor housekeeping over one bounded RX batch. */
  for (unsigned budget=0; budget<512; ++budget)
  {
    uint8_t byte;
    int got=Vcp_Get(&byte);
    if (got<0) { collecting=0; length=0; overflow=0; FlashSerial_Reset(); }
    if (got<=0) return;
    if (collecting == 0U)
    {
      if (byte == '@')
      {
        collecting = 1;
        overflow = 0;
        length = 0;
        last_input = HAL_GetTick();
      }
      else
      {
        FlashSerial_HandleByte(flash, debug, byte);
      }
      continue;
    }
  
    last_input = HAL_GetTick();
    if (byte == '\r' || byte == '\n')
    {
      collecting = 0;
      if (overflow != 0U)
      {
        text_response(debug, "ERROR", "Command too long or contains control characters.\r\n");
      }
      else
      {
        line[length] = '\0';
        run_command(debug, flash);
        memset(line,0,sizeof line);
        return;
      }
    }
    else if (length < sizeof line - 1U && byte >= 32U && byte <= 126U)
    {
      line[length++] = (char)byte;
    }
    else
    {
      overflow = 1;
    }
  }
}
