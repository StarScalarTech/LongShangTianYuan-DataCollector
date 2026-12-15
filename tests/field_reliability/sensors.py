from helpers import *
t=p/'tests/station_guard'
code=(t/'test.c').read_text().split('int main(void)')[0]+r"""
#ifdef NDEBUG
#error no assertions
#endif
static uint32_t seed;
static uint32_t rnd(void){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
int main(void){
 UART_HandleTypeDef a={0},b={0};
 uint8_t w[]={1,3,16,2,146,255,155,1,24,0,21,0,45,3,245,0,2,0,1};
 uint8_t s[]={1,3,18,1,44,255,246,0,99,0,65,0,1,0,2,0,3,0,4,0,5};
 enabled[0]=1;
 tick=0xfffff000;Sensors_Init(&a,&b);
 unsigned results[8]={0};unsigned n=0;
 for(unsigned round=0;round<32;round++){
  seed=1101+round;
  for(unsigned i=0;i<25000;i++){
   cycle();
   SensorStatus expected[2];
   unsigned good[2]={soil_info.good,weather_info.good};
   for(int j=0;j<2;j++){
    Bus *x=buses+j;
    memcpy(x->rx,j?w:s,j?sizeof w:sizeof s);
    unsigned fault=i%2?0:rnd()%10;
    switch(fault){
     case 1:feed(x,1);expected[j]=SENSOR_CRC;break;
     case 2:x->rx[0]=2+rnd()%245;feed(x,0);expected[j]=SENSOR_FRAME;break;
     case 3:x->rx[2]=1+2*(rnd()%128);feed(x,0);expected[j]=SENSOR_FRAME;break;
     case 4:x->rx[1]=131;x->rx[2]=2;feed(x,0);expected[j]=SENSOR_EXCEPTION;break;
     case 5:HAL_UART_ErrorCallback(x->uart);expected[j]=SENSOR_UART;break;
     case 6:HAL_UART_RxCpltCallback(x->uart);expected[j]=SENSOR_TIMEOUT;break;
     case 7:x->rx[3]=255;feed(x,0);expected[j]=SENSOR_RANGE;break;
     case 8:expected[j]=SENSOR_TIMEOUT;break;
     case 9:x->rx[1]=4;feed(x,0);expected[j]=SENSOR_FRAME;break;
     default:feed(x,0);expected[j]=SENSOR_OK;
    }
   }
   tick+=500+rnd()%200;Sensors_Poll();
   for(int j=0;j<2;j++){
     SensorInfo *info=buses[j].info;
     assert(info->status==expected[j]);
     assert(info->good==good[j]+(expected[j]==SENSOR_OK));
     assert((j?Sensors_WeatherFresh():Sensors_SoilFresh())==(expected[j]==SENSOR_OK));
     results[info->status]++;n++;
   }
   assert(Sensors_Progressing(tick));
  }
 }
 printf("frames=%u ok=%u timeout=%u crc=%u frame=%u exception=%u uart=%u range=%u\n",n,results[1],results[2],results[3],results[4],results[5],results[6],results[7]);
 for(unsigned delay=499;delay<=501;delay++){
   cycle();memcpy(buses[1].rx,w,sizeof w);tick+=delay;feed(buses+1,0);Sensors_Poll();
   printf("arrival=%ums status=%d\n",delay,weather_info.status);
   assert((weather_info.status==SENSOR_OK)==(delay<500));
   tick++;Sensors_Poll();
 }
}
"""
subprocess.run([str(build("sensors",code,["-I"+str(t),"-I"+str(src)]))],check=True)
