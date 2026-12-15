from helpers import *
code=shared+part('station_clock.c','#define SYNC_INTERVAL','static int enable_clock')+r"""
static struct {uint32_t WPR,ICSR,CR,PRER,TR,DR,SSR;} regs,*RTC=&regs;
static struct {uint32_t BKP0R,BKP1R;} backup,*TAMP=&backup;
enum {RTC_ICSR_INIT=1,RTC_ICSR_INITF=2};
#define SET_BIT(x,y) ((x)|=(y))
#define CLEAR_BIT(x,y) ((x)&=~(y))
#define MODIFY_REG(...) ((void)0)
#define HAL_Delay(ms) ((void)0)
static struct {uint32_t APB4ENR,BDCR;} rcc={1,7},*RCC=&rcc;
enum { RCC_APB4ENR_RTCAPBEN=1,RCC_BDCR_LSEON=1,RCC_BDCR_LSERDY=2,
 RCC_BDCR_RTCEN=4,RCC_BDCR_RTCSEL=8,RCC_RTCCLKSOURCE_LSE=8,RTC_ICSR_INITS=4,RTC_CR_FMT=64 };
#define __HAL_RCC_RTC_CLK_ENABLE() (RCC->APB4ENR|=1)
#define __HAL_RCC_RTC_ENABLE() (RCC->BDCR|=4)
"""+part('station_clock.c','static int enable_clock','void StationClock_Init')+part('station_clock.c','static uint64_t read_calendar','void StationClock_Report')+r"""
typedef struct {char bytes[2048];unsigned used,dropped;} ModemPort;
"""+part("modem_console.c","static ModemPort *clock_port","static void time_poll")+r"""
static int apply(const char *text){
 static ModemPort port;
 clock_port=&port;utc_len=reply_done=pending_epoch=0;
 while(*text)time_byte(&port,*text++);
 return reply_done==1 && pending_epoch && time_acceptable(pending_epoch)==1 && StationClock_Set(pending_epoch);
}
int main(void){
 regs.ICSR=2;regs.SSR=255;
 unsigned dates=0;
 for(uint64_t e=MIN_TIME;e<END_TIME;e+=86400){
   assert(StationClock_Set(e+86399));assert(StationClock_Now()==(e+86399)*1000);
   assert(StationClock_Set(e));assert(StationClock_Now()==e*1000);
   dates++;
 }
 printf("RTC date roundtrip days=%u\n",dates);
 tick=0xffff0000;
 for(int i=0;i<8640;i++){
   assert(StationClock_Set(1797265200U+i*1800U));
   tick+=1799999;ref_ms=0;assert(!StationClock_Due());tick++;assert(StationClock_Due());
   StationClock_Retry();tick+=59999;ref_ms=0;assert(!StationClock_Due());tick++;assert(StationClock_Due());
 }
 puts("sync and retry timer cycles=8640 PASS");
 valid=0;ml_ms=ref_ms=0;
 assert(!apply("+UTC: 1797265194\r\nOK\r\n"));
 tick+=6000;
 assert(apply("+UTC: \"1797265200\"\r\nOK\r\n"));
 const char *s[]={"+UTC: \"1704067200\"\r\nOK\r\n","+UTC: 4102444799\r\nOK\r\n","+UTC: 4102444800\r\nOK\r\n","+UTC: \"1797265201\r\nOK\r\n","+UTC: 1797265202\"\r\nOK\r\n","+UTC: 1797265203\r\nERROR\r\n","+UTC: 1797265204\r\n"};
 const char *name[]={"back_to_2024","jump_to_2099","outside_range","missing_closing_quote","missing_opening_quote","AT_error","missing_OK"};
 for(int i=0;i<7;i++){int ok=apply(s[i]);printf("UTC %s accepted=%d\n",name[i],ok);assert(!ok);}
 assert(StationClock_Now()/1000==1797265200);
 assert(!apply("+UTC: 1797265390\r\nOK\r\n"));tick+=6000;
 assert(!apply("+UTC: 1797265390\r\nOK\r\n"));
 tick=0xffffff00U;
 assert(!apply("+UTC: 1797265390\r\nOK\r\n"));tick+=6000;
 assert(apply("+UTC: 1797265396\r\nOK\r\n"));
 assert(apply("+UTC: 1797265397\r\nOK\r\n"));
 puts("cold boot, jump confirmation and frozen sample: PASS");
 for(unsigned i=0;i<1000;i++){
   tick=0xfffff800U;
   assert(StationClock_Set(1797265200U));
   rcc.APB4ENR=0;
   assert(StationClock_Now()==1797265200000ULL && StationClock_Due());
   assert(rcc.APB4ENR && gate_repairs==i+1);
   assert(StationClock_Set(1797265200U));
   tick+=4000;
   assert(StationClock_Due() && !valid && StationClock_Now()==1797265204000ULL);
   StationClock_Retry();tick+=14999;assert(!StationClock_Due());tick++;assert(StationClock_Due());
   assert(StationClock_Set(1797265219U) && valid);
   regs.TR=0x1a;
   assert(StationClock_Now()==1797265219000ULL && !valid);
   assert(StationClock_Set(1797265219U) && valid);
   rcc.BDCR&=~2U;
   assert(!StationClock_Set(1797265220U));
   tick+=3599999;assert(StationClock_Now());tick++;assert(!StationClock_Now());
   rcc.BDCR|=2;
   assert(StationClock_Set(1797268820U) && valid);
 }
 puts("1000 APB gate, stall, bad BCD, retry, LSE loss, expiry and recovery cycles PASS");
}
"""
subprocess.run([str(build('rtcstress',code))],check=True)
