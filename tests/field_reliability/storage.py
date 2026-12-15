from helpers import *
cloud=shared+"""
#define CLOUD_BASE 0x03FF1000U
typedef int UART_HandleTypeDef;
static uint8_t disk[8192];
static int failed=-1;
static int W25Q512_Read(W25Q512*f,unsigned addr,uint8_t*p,unsigned n){
 memcpy(p,disk+(addr-CLOUD_BASE),n);return 0;
}
static int W25Q512_Erase(W25Q512*f,unsigned addr,unsigned n){
 if (failed==(int)((addr-CLOUD_BASE)/4096)) return 1;
 memset(disk+(addr-CLOUD_BASE),255,n);return 0;
}
static int W25Q512_Program(W25Q512*f,unsigned addr,uint8_t*p,unsigned n){
 memcpy(disk+(addr-CLOUD_BASE),p,n);return 0;
}
"""+part("cloud_backup.c","enum { PLATFORM","/* All replies")+"""
static int snapshot(UART_HandleTypeDef *u){return 1;}
"""+part("cloud_backup.c","static void mirror(","static int restore(")+r"""
int main(void){
 W25Q512 f={0};
 memset(disk,255,sizeof disk);
 const char *args[]={"\"normal\"","\"old.example\",1883","\"dummy\",\"\",\"\",\"\"","1,\"test\",1","1,\"\",0","\"keepalive\",60","1,\"MQTT\""};
 for(unsigned i=0;i<COUNT;i++) strcpy(live.arg[i],args[i]);
 assert(Cloud_Save(&f,NULL) && copies==2);
 strcpy(live.arg[HOST],"\"new.example\",1883");

"""
mir=cloud.split(' failed=0;')[0].replace('static int failed=-1;', 'static int failed=-1, cutoff=-1, victim=-1;').replace('memcpy(disk+(addr-CLOUD_BASE),p,n);return 0;', '''if(victim==(int)((addr-CLOUD_BASE)/4096)){
 memcpy(disk+(addr-CLOUD_BASE),p,cutoff);return 1;}
 memcpy(disk+(addr-CLOUD_BASE),p,n);return 0;''')+r"""
 unsigned char initial[8192];memcpy(initial,disk,sizeof disk);
 unsigned old=0,newer=0;
 for(int slot=0;slot<2;slot++)for(int i=0;i<(int)sizeof(Record);i++){
   memcpy(disk,initial,sizeof disk);
   victim=slot;cutoff=i;
   Cloud_Save(&f,NULL);
   assert(scan(&f) && copies>=1);
   if(best.generation==1)old++;else newer++;
   victim=-1;
   mirror(&f);
   assert(copies==2 && scan(&f) && copies==2);
   assert(Cloud_Save(&f,NULL) && copies==2 && best.generation==2);
 }
 printf("mirror cuts=%d old=%u new=%u lost=0 blocked=0\n",2*(int)sizeof(Record),old,newer);
 memcpy(disk,initial,sizeof disk);
 failed=0;
 assert(Cloud_Save(&f,NULL) && copies==1 && best.generation==2 && !strcmp(state,"degraded"));
 failed=-1;tick+=300001;Cloud_Maintain(&f);
 assert(copies==2 && !strcmp(state,"verified"));
 disk[4096+20]^=1;
 assert(scan(&f)&&copies==1&&best.generation==2);
 printf("stale mirror detection and self-repair PASS version=%u\n",best.generation);
 for(unsigned j=0;j<1000;j++){
   memcpy(disk,initial,sizeof disk);
   unsigned n=(j*919U)%(sizeof(Record)*8);
   disk[(j%2)*4096+n/8]^=1U<<(n%8);
   assert(scan(&f)&&copies==1&&best.generation==1);mirror(&f);assert(scan(&f)&&copies==2);
 }
 puts("1000 single-bit faults repaired");
}
"""
subprocess.run([str(build("mir",mir))],check=True)
code=shared.replace('void *bus;', 'void *bus;uint32_t retry_at,recoveries,init_errors,retry_pending;')+r"""
static int bus_working, id_reads,read_bad;
static uint8_t disk[0x5000];
enum {READ_ID,HAL_ERROR=1,BUS_TIMEOUT,READ_4B,HAL_OSPIM_IOPORT_1_LOW};
typedef struct {int ClkPort,NCSPort,IOLowPort;} OSPIM_CfgTypeDef;
#define HAL_OSPI_Abort(...) ((void)0)
#define HAL_OSPI_Init(...) 0
#define HAL_OSPI_DeInit(...) 0
#define HAL_OSPIM_Config(...) 0
static unsigned addr,size;
static int command(W25Q512*f,int op,uint32_t o,int n){
 if(op==READ_ID)id_reads++;
 addr=o;size=n;return !bus_working;}
static int HAL_OSPI_Receive(void *bus,uint8_t*b,int timeout){
 if(!addr){b[0]=0xef;b[1]=0x40;b[2]=0x20;return 0;}
 if(read_bad)return 1;
 memcpy(b,disk+(addr-0x03ff0000U),size);return 0;
}
static int wait_ready(W25Q512*f,int ms){return 0;}
"""+part("w25q512.c","static int valid_range","HAL_StatusTypeDef W25Q512_Program")+r"""
static int cut=-1,budget=-1;
static int W25Q512_Erase(W25Q512 *f,unsigned o,unsigned n){memset(disk+(o-0x03ff0000U),255,n);return 0;}
static int W25Q512_Program(W25Q512 *f,unsigned o,const uint8_t*b,unsigned n){
 if(budget>=0 && budget<(int)n){memcpy(disk+(o-0x03ff0000U),b,budget);return 1;}
 if(budget>=0)budget-=n;
 memcpy(disk+(o-0x03ff0000U),b,n);return 0;
}
"""+part('modem_console.c','#define PLAN_OFFSET','/* AT+SEND')+r"""
int main(void){
 W25Q512 f={0};int bus=0;
 memset(disk,255,sizeof disk);
 unsigned legacy[]={PLAN_MAGIC,~PLAN_MAGIC,10U,~10U};
 memcpy(disk,legacy,16);
 tick=0xfffff000;
 assert(W25Q512_Init(&f,&bus)!=HAL_OK);
 for(int i=0;i<86400;i++){W25Q512_Service(&f);tick+=1000;}
 unsigned failures=id_reads;
 bus_working=1;
 for(int i=0;i<31;i++){W25Q512_Service(&f);tick+=1000;}
 unsigned value; assert(f.recoveries==1 && read_interval(&f,&value) && value==10 && plan_copies==2);
 printf("24h missing flash: probes=%u recovered with 10s plan\n",failures);
 read_bad=1;assert(!read_interval(&f,&value));read_bad=0;
 W25Q512_Service(&f);assert(f.recoveries==2 && read_interval(&f,&value));
 uint8_t initial[0x5000];memcpy(initial,disk,sizeof initial);
 int old=0,changed=0;
 for(int j=0;j<32;j++)for(int i=0;i<=40;i++){
   memcpy(disk,initial,sizeof disk);
   budget=i;unsigned desired=j?30+j:0;
   save_interval(&f,desired);budget=-1;
   assert(read_interval(&f,&value)&&plan_copies==2);
   if(i<20){assert(value==10);old++;}else{assert(value==desired);changed++;}
   assert(save_interval(&f,10)&&read_interval(&f,&value)&&value==10);
 }
 printf("plan byte cuts: old=%d new=%d lost=0 locked=0\n",old,changed);
 for(int i=0;i<40;i++){
   memset(disk+0x3000,255,8192);budget=i;
   read_interval(&f,&value);budget=-1;
   assert(read_interval(&f,&value)&&value==10&&plan_copies==2);
 }
 for(unsigned i=0;i<320;i++){
   memcpy(disk,initial,sizeof disk);
   disk[0x3000+(i/160)*4096+(i%160)/8]^=1U<<(i%8);
   assert(read_interval(&f,&value)&&value==10&&plan_copies==2);
 }
 puts("legacy migration cuts=40 plan bit flips=320 PASS");
}
"""
subprocess.run([str(build("plan",code))],check=True)
