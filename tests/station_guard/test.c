#include "rs485_sensors.c"
#include <assert.h>
#include <string.h>
static void cycle(void){
 tick+=2000; Sensors_Poll();
 for(int i=0;i<2;i++){assert(buses[i].phase==TX); HAL_UART_TxCpltCallback(buses[i].uart);}
}
static void feed(Bus *b,int bad){
 HAL_UART_RxCpltCallback(b->uart);
 if(b->phase!=BODY)return;
 int n=b->rx[1]==131?3:b->rx[2]+3;
 unsigned c=crc16(b->rx,n)^bad;
 b->rx[n]=c;b->rx[n+1]=c>>8;
 HAL_UART_RxCpltCallback(b->uart);
}
uint64_t StationClock_Now(void){return tick;} int main(void){
 UART_HandleTypeDef a={0},b={0};Sensors_Init(&a,&b);
 assert(Sensors_SoilEnabled() && Sensors_SoilDemoAllowed());
 cycle();tick+=501;Sensors_Poll();
 assert(soil_info.status==SENSOR_TIMEOUT && !Sensors_SoilFresh() && Sensors_SoilDemoAllowed());
 uint8_t sample[]={3,3,1,244,0,2};
 assert(crc16(sample,6)==0xe785);
 uint8_t s[]={81,3,8,1,44,255,246,0,99,0,65};
 uint8_t w[]={1,3,16,2,146,255,155,1,24,0,21,0,45,3,245,0,2,0,1};
 memcpy(buses[0].rx,s,sizeof s);memcpy(buses[1].rx,w,sizeof w);
 cycle();feed(buses,0);feed(buses+1,0);Sensors_Poll();
 assert(weather.temp_c_x10==-101&&weather.lux==131073&&soil.temp_c_x10==-10&&soil.ph_x10==65&&soil.ec_us_cm==99&&soil.moisture_x10==300);
 assert(Sensors_SoilFresh() && !Sensors_SoilDemoAllowed());
 char buf[640];Sensors_Report(buf,sizeof buf);puts(buf);
 cycle();feed(buses,1);tick+=501;Sensors_Poll();
 assert(soil_info.status==SENSOR_CRC&&weather_info.status==SENSOR_TIMEOUT);
 cycle();buses[0].rx[1]=131;buses[0].rx[2]=2;buses[1].rx[2]=255;
 feed(buses,0);feed(buses+1,0);Sensors_Poll();
 assert(soil_info.exception==2&&weather_info.status==SENSOR_FRAME);
 cycle();memcpy(buses[0].rx,s,sizeof s);memcpy(buses[1].rx,w,sizeof w);
 feed(buses,0);feed(buses+1,0);Sensors_Poll();
 assert(soil_info.good==2&&weather_info.good==2); cycle();buses[1].rx[3]=255;feed(buses,0);feed(buses+1,0);Sensors_Poll();
 assert(weather_info.status==SENSOR_RANGE && !Sensors_WeatherFresh() && weather.rh_x10==658);
 cycle();memcpy(buses[1].rx,w,sizeof w);buses[1].rx[15]=0xff;feed(buses+1,0);feed(buses,0);Sensors_Poll();
 assert(weather_info.status==SENSOR_RANGE && weather.lux==131073);
 cycle();memcpy(buses[1].rx,w,sizeof w);tick+=501;feed(buses+1,0);feed(buses,0);Sensors_Poll();
 assert(weather_info.status==SENSOR_TIMEOUT);
 cycle();feed(buses+1,0);feed(buses,0);Sensors_Poll();
 assert(Sensors_WeatherFresh() && Sensors_Progressing(tick));
 assert(!Sensors_Progressing(tick+7000));
 tick=0xffffff00U-2000;cycle();feed(buses,0);feed(buses+1,0);Sensors_Poll();
 tick=25;fprintf(stderr,"status %u last %u comp %u %u fresh %d progress %d\n",weather_info.status,weather_info.last_good_ms,buses[0].completed,buses[1].completed,Sensors_WeatherFresh(),Sensors_Progressing(tick));assert(Sensors_WeatherFresh() && Sensors_Progressing(tick));
 cycle();feed(buses+1,0);tick+=501;Sensors_Poll();
 assert(!Sensors_SoilFresh() && !Sensors_SoilDemoAllowed() && Sensors_WeatherFresh());
 cycle();memcpy(buses[0].rx,s,sizeof s);feed(buses,0);feed(buses+1,0);Sensors_Poll();
 assert(Sensors_SoilFresh() && !Sensors_SoilDemoAllowed());
 puts("PASS sensor guard");
}




