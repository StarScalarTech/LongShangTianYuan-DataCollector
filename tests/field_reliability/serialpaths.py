from helpers import *
code=shared+r"""
typedef struct {uint32_t ISR,RDR;} USART_TypeDef;
typedef struct {USART_TypeDef *Instance; struct {uint32_t BaudRate;} Init;} UART_HandleTypeDef;
typedef struct {UART_HandleTypeDef *uart;uint8_t bytes[2048];unsigned used,dropped;} ModemPort;
static USART_TypeDef u;
static UART_HandleTypeDef uart={&u};
static ModemPort ports[2]={{&uart},{&uart}};
static ModemGuard modem;
enum {USART_ISR_RXNE_RXFNE=1,USART_ISR_ORE=2,USART_ISR_FE=4,USART_ISR_PE=8,USART_ISR_NE=16};
static const char *message,*cursor;
static unsigned badtx;
#define HAL_UART_Abort(x) ((void)0)
#define HAL_UART_Init(x) (0)
#define HAL_UARTEx_EnableFifoMode(x) (0)
static int HAL_UART_Transmit(void *p,const uint8_t *buf,unsigned n,int timeout){
 cursor=message;
 if(badtx){tick+=timeout;return 1;}
 return HAL_OK;
}
static void Sensors_Poll(void){
 ++tick;
 if(*cursor){u.ISR=1;u.RDR=*cursor++;}
 else u.ISR=0;
}
static void receive(ModemPort *p){}
"""+part("modem_console.c","static uint32_t offline","static const char *weather_packet")+r"""
int main(void){
 const char *responses[]={"\r\n+DTUSTATE: 4,1\r\nOK\r\n","\r\n+DTUSTATE: 4,0\r\nOK\r\n","","ERROR\r\n","OK\r\n","+DTUSTATE: 4,1\r\n","", "junk\r\n", "+DTUSTATE: 4,1\r\nOK\r\n"};
 const char *name[]={"online","offline","silent","ERROR","bareOK","missingOK","tx_timeout","noise","alternating"};
 for(unsigned k=0;k<9;k++){
  tick=0xffffd000;
  modem=(ModemGuard){.phase=MODEM_RUN};
  probe_errors=offline=tx_errors=0;
  unsigned good=0;
  for(int i=0;i<60;i++){
    badtx=k==6;
    message=k==8 && i%3!=2?"":responses[k];
    uint32_t start=tick;
    if(modem.phase==MODEM_RUN) good+=channel_ready();
    Modem_Step(&modem,tick,1);
    tick=start+10000;
    Modem_Step(&modem,tick,1);
  }
  printf("%s good=%u offline=%u errors=%u tx_errors=%u EN=%u misses=%u\n",name[k],good,offline,probe_errors,tx_errors,modem.resets,modem.misses);
  if(k==0)assert(good==60 && !modem.resets);
  if(k==1)assert(!good && offline==60 && !modem.resets);
  if(k>=2 && k<=7)assert(modem.resets==2 && uart_rebuilds>0);
  if(k==8)assert(good==20 && !modem.resets);
  uart_rebuilds=0;
 }
 modem=(ModemGuard){.phase=MODEM_RUN};
 for(int i=0;i<3;i++){
  tick+=10000;Modem_Observe(&modem,tick,1);send_result(0);Modem_Step(&modem,tick,1);
 }
 assert(modem.resets==1);puts("consecutive data TX failure despite positive probes: PASS");
 if(0){
 }
}
"""
subprocess.run([str(build('serialpaths',code))],check=True)
