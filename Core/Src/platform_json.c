#include "platform_json.h"
#include "station_clock.h"
#include "rs485_sensors.h"
#include <stdio.h>
#include <math.h>

static unsigned winter_demo=1;
void Platform_Demo(unsigned enable) { winter_demo=!!enable; }

/* Smooth, bounded synthetic data, deterministic for each sample instant. */
static float level(uint32_t k)
{
  k ^= k >> 16; k *= 0x7feb352dU;
  k ^= k >> 15; k *= 0x846ca68bU;
  k ^= k >> 16;
  return (int)(k & 65535U)/32767.5f-1.0f;
}
static float noise(uint32_t t,unsigned period,unsigned salt)
{
  uint32_t k=(t/period)*37U+salt;
  float a=level(k), x=(float)(t%period)/period;
  return a+(level(k+37U)-a)*x*x*(3.0f-2.0f*x);
}
static void tenth(char *s,unsigned n,int v)
{
  unsigned mag=(unsigned)(v<0 ? -v : v);
  snprintf(s,n,"%s%u.%u",v<0 ? "-" : "",mag/10,mag%10);
}
static void soil_json(char *out,unsigned size,uint32_t epoch)
{
  unsigned mock=0;
  SoilData current=soil;
  unsigned ph100=current.ph_x10*10U;
  if (Sensors_SoilDemoAllowed() && winter_demo) {
    mock=1;
    float hour=((epoch+28800U)%86400U)/3600.0f;
    float temp=5.6f+1.35f*cosf((hour-17.0f)*0.261799388f)+0.035f*noise(epoch,240,1);
    float water=29.8f-0.12f*(temp-5.6f)+0.12f*noise(epoch,520,2)+0.035f*noise(epoch,75,3);
    float ph=6.68f+0.018f*noise(epoch,760,4)+0.006f*noise(epoch,110,5);
    float ec=732+7*(temp-5.6f)+9*(water-29.8f)+3*noise(epoch,180,6)+1.1f*noise(epoch,28,7);
    current.temp_c_x10=(int16_t)(temp*10+0.5f);
    current.moisture_x10=(uint16_t)(water*10+0.5f);
    ph100=(unsigned)(ph*100+0.5f);
    current.ec_us_cm=(uint16_t)(ec+0.5f);
  } else if (!Sensors_SoilFresh()) {
    snprintf(out,size,"null");
    return;
  }
  char temp[16];
  tenth(temp,sizeof temp,current.temp_c_x10);
  snprintf(out,size,"{\"simulated\":%s,\"temperature_c\":%s,\"moisture_pct\":%u.%u,"
     "\"ph\":%u.%02u,\"ec_us_cm\":%u}",mock?"true":"false",temp,
     current.moisture_x10/10U,current.moisture_x10%10U,ph100/100U,ph100%100U,current.ec_us_cm);
}
int Platform_Format(char *out,unsigned size,uint64_t sample_ms)
{
  char iso[25], temp[16], ground[144];
  if (!StationClock_Format(sample_ms,iso)) return 0;
  tenth(temp,sizeof temp,weather.temp_c_x10);
  soil_json(ground,sizeof ground,(uint32_t)(sample_ms/1000U));
  int n=snprintf(out,size,"{\"protocol_version\":\"1.0\",\"device_id\":\"" DEVICE_ID "\","
    "\"timestamp\":\"%s\",\"weather\":{\"simulated\":false,\"temperature_c\":%s,"
    "\"humidity_pct\":%u.%u,\"pressure_kpa\":%u.%u,\"co2_ppm\":%u,"
    "\"illuminance_lux\":%lu},\"soil\":%s}",iso,temp,weather.rh_x10/10U,
    weather.rh_x10%10U,weather.pressure_kpa_x10/10U,weather.pressure_kpa_x10%10U,
    weather.co2_ppm,(unsigned long)weather.lux,ground);
  return n>0 && (unsigned)n<size ? n : 0;
}
