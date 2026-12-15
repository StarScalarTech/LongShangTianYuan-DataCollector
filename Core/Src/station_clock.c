#include "station_clock.h"
#include "main.h"
#include <stdio.h>

#define SYNC_INTERVAL 1800000U
#define RETRY_INTERVAL 60000U
#define MAGIC 0x55435431U
#define YEAR_2000 946684800U
#define MIN_TIME 1704067200U
#define END_TIME 4102444800U

static uint32_t next_sync, successes, failures, last_epoch;
static unsigned hw_ready, retained, valid, recovering, gate_repairs, anomalies;
static uint32_t sample_tick, ref_tick, ml_tick;
static uint64_t ref_ms, ml_ms;
static void request_repair(void)
{
  if (!recovering) {
    recovering=1;
    ++anomalies;
    next_sync=HAL_GetTick();
  }
}

/* 2000..2099, UTC only. No dependency on libc local time or 32-bit time_t. */
typedef struct { unsigned year, month, day, weekday, hour, minute, second; } Calendar;
static unsigned days(unsigned year, unsigned month)
{
  static const uint8_t lengths[]={31,28,31,30,31,30,31,31,30,31,30,31};
  return lengths[month-1]+(month==2 && year%4==0);
}
static int split(uint32_t epoch, Calendar *c)
{
  if (epoch<MIN_TIME || epoch>=END_TIME) return 0;
  unsigned d=(epoch-YEAR_2000)/86400U;
  c->weekday=(d+5)%7+1;
  c->year=2000;
  while (d>=365U+(c->year%4==0)) {
    d-=365U+(c->year%4==0);
    ++c->year;
  }
  c->month=1;
  while (d>=days(c->year,c->month)) {
    d-=days(c->year,c->month);
    ++c->month;
  }
  c->day=d+1;
  c->hour=epoch/3600U%24;
  c->minute=epoch/60U%60;
  c->second=epoch%60;
  return 1;
}
static uint32_t join(Calendar c)
{
  if (c.year<2024 || c.year>2099 || !c.month || c.month>12 || !c.day ||
      c.day>days(c.year,c.month) || c.hour>23 || c.minute>59 || c.second>59) return 0;
  unsigned d=c.day-1;
  for (unsigned y=2000;y<c.year;y++) d+=365+(y%4==0);
  for (unsigned m=1;m<c.month;m++) d+=days(c.year,m);
  return YEAR_2000+d*86400U+c.hour*3600U+c.minute*60U+c.second;
}
static unsigned bcd(unsigned n) { return (n/10U)*16U+n%10U; }
static unsigned dec(unsigned n) { return (n&15U)>9U ? 255U : (n>>4)*10U+(n&15U); }

int StationClock_Format(uint64_t ms,char out[25])
{
  Calendar c;
  if (!split((uint32_t)(ms/1000U),&c)) return 0;
  return snprintf(out,25,"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
    c.year,c.month,c.day,c.hour,c.minute,c.second,(unsigned)(ms%1000U))==24;
}

/* Leave the backup domain intact across NRST, software reset and VBAT operation. */
static int enable_clock(void)
{
  /* Debug hot-plug can gate APB4 independently of the running calendar. */
  if (!(RCC->APB4ENR & RCC_APB4ENR_RTCAPBEN)) {
    __HAL_RCC_RTC_CLK_ENABLE();
    if (hw_ready) { ++gate_repairs; request_repair(); }
    if (!(RCC->APB4ENR & RCC_APB4ENR_RTCAPBEN)) return 0;
  }
  if (!(RCC->BDCR & RCC_BDCR_LSEON)) SET_BIT(RCC->BDCR,RCC_BDCR_LSEON);
  if (!(RCC->BDCR & RCC_BDCR_LSERDY)) return 0;
  if (hw_ready && (RCC->BDCR & RCC_BDCR_RTCEN) &&
      (RCC->BDCR & RCC_BDCR_RTCSEL)==RCC_RTCCLKSOURCE_LSE) return 1;
  if (hw_ready) { hw_ready=valid=0; request_repair(); }
  uint32_t source=RCC->BDCR & RCC_BDCR_RTCSEL;
  if (source && source!=RCC_RTCCLKSOURCE_LSE) return 0;
  if (!source) SET_BIT(RCC->BDCR,RCC_RTCCLKSOURCE_LSE);
  __HAL_RCC_RTC_ENABLE();
  __HAL_RCC_RTC_CLK_ENABLE();
  hw_ready=1;
  if ((RTC->ICSR & RTC_ICSR_INITS) && TAMP->BKP0R==MAGIC && RTC->PRER==0x007F00FFU) {
    retained=valid=1;
    last_epoch=TAMP->BKP1R;
  }
  return 1;
}
void StationClock_Init(void)
{
  HAL_PWR_EnableBkUpAccess();
  uint32_t begin=HAL_GetTick();
  while (!(PWR->CR1 & PWR_CR1_DBP) && HAL_GetTick()-begin<50U) {}
  if (!(RCC->BDCR & RCC_BDCR_LSEON)) {
    __HAL_RCC_LSEDRIVE_CONFIG(RCC_LSEDRIVE_MEDIUMLOW);
    SET_BIT(RCC->BDCR,RCC_BDCR_LSEON);
  }
  enable_clock();
  next_sync=HAL_GetTick()+6000U;
}

static uint64_t read_calendar(void)
{
  if (!enable_clock() || !valid || RTC->PRER!=0x007F00FFU ||
      (RTC->ICSR & RTC_ICSR_INIT) || (RTC->CR & RTC_CR_FMT)) return 0;
  /* BYPSHAD is enabled. Reject a read crossing a second boundary. */
  for (unsigned i=0;i<4;i++) {
    uint32_t sub=RTC->SSR, tr=RTC->TR, dr=RTC->DR;
    if (sub>255U || sub!=RTC->SSR || tr!=RTC->TR || dr!=RTC->DR) continue;
    Calendar c={2000+dec((dr>>16)&255U),dec((dr>>8)&31U),dec(dr&63U),0,
                dec((tr>>16)&63U),dec((tr>>8)&127U),dec(tr&127U)};
    uint32_t sec=join(c);
    if (sec) return sec*1000ULL+((255U-sub)*1000U)/256U;
  }
  return 0;
}
uint64_t StationClock_Now(void)
{
  uint32_t tick=HAL_GetTick();
  uint64_t raw=read_calendar();
  if (ml_ms && tick-ml_tick>=3600000U) ml_ms=0;
  if (raw && ref_ms) {
    uint64_t expected=ref_ms+(uint32_t)(tick-ref_tick);
    if (raw+3000ULL<expected || raw>expected+3000ULL) raw=0;
  }
  if (raw) {
    if (!ref_ms || tick-ref_tick>=60000U) { ref_ms=raw; ref_tick=tick; }
    return raw;
  }
  if (valid) { valid=0; request_repair(); }
  /* Bounded holdover from a validated ML307C reading, never from a bad RTC. */
  return ml_ms ? ml_ms+(uint32_t)(tick-ml_tick) : 0;
}
int StationClock_Due(void)
{
  if (HAL_GetTick()-sample_tick>=1000U) {
    sample_tick=HAL_GetTick();
    (void)StationClock_Now();
  }
  return (int32_t)(HAL_GetTick()-next_sync)>=0;
}
void StationClock_Force(void) { next_sync=HAL_GetTick(); }
void StationClock_ConfirmLater(void) { next_sync=HAL_GetTick()+6000U; }
void StationClock_Retry(void)
{
  ++failures;
  next_sync=HAL_GetTick()+(recovering || !valid ? 15000U : RETRY_INTERVAL);
}
int StationClock_Set(uint32_t epoch)
{
  Calendar c;
  if (!split(epoch,&c)) return 0;
  ml_tick=HAL_GetTick();
  ml_ms=epoch*1000ULL;
  if (!enable_clock()) { valid=0; request_repair(); return 0; }
  if (!valid || read_calendar()/1000U!=epoch) {
    RTC->WPR=0xCA;
    RTC->WPR=0x53;
    valid=0;
    SET_BIT(RTC->ICSR,RTC_ICSR_INIT);
    uint32_t t=HAL_GetTick();
    while (!(RTC->ICSR & RTC_ICSR_INITF)) {
      if (HAL_GetTick()-t>=100U) {
        CLEAR_BIT(RTC->ICSR,RTC_ICSR_INIT);
        RTC->WPR=0xFF;
        return 0;
      }
    }
    MODIFY_REG(RTC->CR,RTC_CR_FMT|RTC_CR_BYPSHAD,RTC_CR_BYPSHAD);
    RTC->PRER=(127U<<16)|255U;
    RTC->TR=(bcd(c.hour)<<16)|(bcd(c.minute)<<8)|bcd(c.second);
    RTC->DR=(bcd(c.year-2000)<<16)|(c.weekday<<13)|(bcd(c.month)<<8)|bcd(c.day);
    CLEAR_BIT(RTC->ICSR,RTC_ICSR_INIT);
    RTC->WPR=0xFF;
    valid=1;
    HAL_Delay(1);
    uint32_t actual=read_calendar()/1000U;
    if (actual!=epoch && actual!=epoch+1U) { valid=0; return 0; }
  }
  ref_ms=ml_ms;
  ref_tick=ml_tick;
  recovering=0;
  TAMP->BKP1R=epoch;
  TAMP->BKP0R=MAGIC;
  last_epoch=epoch;
  ++successes;
  next_sync=HAL_GetTick()+SYNC_INTERVAL;
  return 1;
}
void StationClock_Report(char *out,unsigned size)
{
  char iso[25]={0};
  uint64_t now=StationClock_Now();
  StationClock_Format(now,iso);
  int32_t wait=(int32_t)(next_sync-HAL_GetTick());
  snprintf(out,size,"{\"utc\":\"%s\",\"lse\":%u,\"retained\":%u,\"sync_count\":%lu,"
    "\"failed\":%lu,\"last_sync_epoch\":%lu,\"next_s\":%lu,\"gate_repairs\":%u,\"faults\":%u,\"source\":\"%s\"}",
    iso,!!(RCC->BDCR & RCC_BDCR_LSERDY),retained,(unsigned long)successes,
    (unsigned long)failures,(unsigned long)last_epoch,(unsigned long)(wait>0 ? (wait+999)/1000 : 0),
    gate_repairs,anomalies,now?(valid?"rtc":"ml307c_tick"):"none");
}
