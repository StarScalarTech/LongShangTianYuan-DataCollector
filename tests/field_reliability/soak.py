from helpers import *
code=shared+r"""
#ifdef NDEBUG
#error Assertions disabled
#endif
#include <stdlib.h>
#define DEVICE_ID "demo001"
typedef struct {unsigned good,failed;} Info;
static Info weather_info;
static unsigned loaded=1,trial,retries,skipped,stale,sent,last_seq,send_failures,tx_errors,collecting;
static uint32_t trial_end,due,upload_ms,weather_utc_ms=1;
typedef struct {void *uart;} Port;
static Port ports[2],*clock_port;
static int ready=1,network=1,cloud=1,signal_ok=1;
static ModemGuard modem={.phase=MODEM_RUN};
static unsigned seed;
static uint32_t rnd(void){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
static int read_interval(W25Q512 *a,uint32_t *b){return 0;}
static int Sensors_WeatherFresh(void){return ready;}
static int Sensors_SoilFresh(void){return 0;}
static int Sensors_SoilEnabled(void){return 1;}
static int Sensors_SoilDemoAllowed(void){return 1;}
static void Cloud_Maintain(W25Q512*f){}
static unsigned consecutive_send_faults,holding;
static void port_fault(void){Modem_Observe(&modem,tick,0);}
static int Cloud_Ready(void){return cloud;}
static void Cloud_Begin(void){cloud=0;}
static int Cloud_Check(W25Q512*f,void *u){return cloud=1;}
static int Cloud_Signal(void*u){return signal_ok?19:-1;}
static int channel_ready(void){
 Modem_Observe(&modem,tick,network>=0);return network==1;
}
static const char* weather_packet(int transmit){
 if(!channel_ready()) return NULL;
 assert(ready && weather_utc_ms && last_seq!=weather_info.good && cloud && modem.phase==MODEM_RUN);
 return "packet";
}
static void audit_packet(uint32_t t,const char *p){assert(p);}
#define HAL_GPIO_WritePin(...) ((void)0)
#define StationClock_Force() ((void)0)
static void time_poll(void){}
static uint64_t StationClock_Now(void){return weather_utc_ms;}
static int StationClock_Format(uint64_t n,char *buf){strcpy(buf,"2026-12-15T00:00:00.000Z");return !!n;}
static char *Guard_Cause(void){return "pin";}
static uint32_t Guard_Trips(void){return 1;}
static int HAL_UART_Transmit(void *u,uint8_t *b,uint16_t n,int ms){
 assert(network==1 && cloud && n<650 && b[n-1]=='\n' && b[n-2]=='\r');
 return HAL_OK;
}
"""+part("modem_console.c","static void upload_poll(","static void run_command(")+r"""
int main(int argc,char**argv){
 unsigned original=seed=strtoul(argv[1],0,10),mixed=atoi(argv[3]);
 upload_ms=1000U*atoi(argv[2]);
 uint64_t total=180ULL*86400000, t=0, ns=0, last_h=0,max_h=0, last_reset=0;
 unsigned wraps=0,idx=0;uint32_t prev=0;
 due=0;
 while(t<total){
   tick=(uint32_t)t;
   if(prev>tick)wraps++;
   prev=tick;
   uint32_t sec=(uint32_t)(t/1000);
   if(mixed){
     unsigned r=sec%86400;
     network=r<150 ? 0 : (r>=5500 && r<5570 ? -1:1);
     weather_utc_ms=!(r>=1200 && r<1260);
     signal_ok=r%97!=0;
     clock_port=r%1800==507?&ports[1]:NULL;
     collecting=(r%1999==0);
   }
   if(t>=ns){
     ns+=2000;ready=!mixed || (rnd()%100>2 && sec%86400>300);
     if(ready)weather_info.good++;else weather_info.failed++;
   }
   unsigned old=modem.resets;
   modem_service(NULL);
   if(old!=modem.resets){assert(!old || t-last_reset>=300000);last_reset=t;}
   upload_poll(NULL);
   unsigned old_h=health_sent;
   health_poll();
   if(health_sent!=old_h){
     uint64_t uptime=strtoull(strstr(last_health,"\"uptime_s\":")+11,NULL,10);
     assert(uptime==sec);
     if(t-last_h>max_h)max_h=t-last_h;
     last_h=t;
   }
   t+=200+rnd()%550;
 }
 assert(wraps==3);
 if(!mixed){
  assert(sent==total/upload_ms && skipped==0 && !modem.resets);
  assert(health_sent==total/60000 && !health_skipped);
 }
 printf("seed=%u period=%u mixed=%u sent=%u skipped=%u reports=%u hskip=%u max_hgap_ms=%llu en=%u wraps=%u\n",original,upload_ms/1000,mixed,sent,skipped,health_sent,health_skipped,(unsigned long long)max_h,modem.resets,wraps);
}
"""
exe=build('soak',code)
for m in (0,1):
 for i,interval in enumerate([5,10,30,60,3600,86400,10,10]):
  subprocess.run([str(exe),str(12015+i+8*m+int(sys.argv[3] if len(sys.argv)>3 else 0)),str(interval),str(m)],check=True)
