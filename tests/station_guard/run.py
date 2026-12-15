# Run from this directory with a host C compiler, e.g. python run.py gcc
from pathlib import Path
import subprocess,sys,tempfile
here=Path(__file__).resolve().parent
core=here.parents[1]/'Core'
source=(core/'Src/modem_console.c').read_text()
scheduler=source[source.index('static void upload_poll('):source.index('static void modem_service(')]
with tempfile.TemporaryDirectory() as temp:
    mock=Path(temp)/'scheduler.c'
    mock.write_text("""
#include <stdint.h>
#include "modem_guard.h"
static int Cloud_Ready(void){return 1;}
static ModemGuard modem={.phase=MODEM_RUN};
#include <stdio.h>
#include <assert.h>
#include <stddef.h>
typedef int W25Q512;
typedef struct { uint32_t good; } Info;
static Info weather_info={1};
static unsigned loaded=1,trial=0,retries,skipped,stale,sent,last_seq,send_failures;
static uint32_t trial_end,due,upload_ms=10000,tick,weather_utc_ms=1;
static int ports[2],*clock_port,ready=1,online,attempts;
static int read_interval(int *a,uint32_t *b){return 0;}
static int Sensors_WeatherFresh(void){return ready;}
static uint32_t HAL_GetTick(void){return tick;}
static const char* weather_packet(int transmit){++attempts;return online?"packet":NULL;}
static void audit_packet(uint32_t t,const char *p){assert(p);}
static void step(uint32_t t);
"""+scheduler+"""
static void step(uint32_t t){ tick=t;upload_poll(NULL); }
int main(void){
 ModemGuard g={.since=0xfffff000U};
 uint32_t t=g.since;
 assert(Modem_Step(&g,t+29999,1)==0 && g.phase==MODEM_BOOT);
 t+=30000;Modem_Step(&g,t,1);assert(g.phase==MODEM_RUN);
 Modem_Observe(&g,t,0);Modem_Observe(&g,t+500,0);assert(g.misses==1);
 Modem_Observe(&g,t+5000,1);assert(!g.misses);
 for(int i=0;i<3;i++) Modem_Observe(&g,t+=10000,0);
 assert(Modem_Step(&g,t,1)==1 && g.phase==MODEM_OFF);
 assert(!Modem_Step(&g,t+2999,0));
 assert(Modem_Step(&g,t+3000,0)==-1);
 Modem_Step(&g,t+33000,1);
 for(int i=4;i<30;i++){Modem_Observe(&g,t+i*10000,0);assert(!Modem_Step(&g,t+i*10000,1));}
 Modem_Observe(&g,t+300000,1);assert(!Modem_Step(&g,t+300000,1));
 assert(!g.cooldown && !g.misses && g.resets==1);
 puts("PASS modem guard");
 step(0);step(999);assert(!sent && attempts==1 && retries==1);
 step(1000);assert(skipped==1 && send_failures==2 && attempts==2 && !sent);
 online=1;step(9999);step(10000);assert(sent==1 && last_seq==1);
 step(20000);step(21000);assert(sent==1 && skipped==2 && attempts==3);
 ++weather_info.good;ready=0;step(30000);ready=1;step(31000);
 assert(sent==2 && last_seq==2 && due==40000);
 ++weather_info.good;step(64000);assert(due==70000 && sent==3 && skipped==4);
 trial=1;due=0xffff0000U;trial_end=due+3600000U;sent=skipped=0;
 uint32_t first=due;
 for(unsigned i=0;i<=360;i++){++weather_info.good;step(first+i*10000U);}
 assert(sent==360 && skipped==0 && !trial && !upload_ms);
 puts("PASS scheduler");
}
""")
    for target in (here/'test.c',mock):
        exe=Path(temp)/(target.stem+'.exe')
        subprocess.run([*sys.argv[1:],'-I'+str(here),'-I'+str(core/'Src'),'-I'+str(core/'Inc'),str(target),'-o',str(exe)],check=True)
        subprocess.run([str(exe)],check=True)



