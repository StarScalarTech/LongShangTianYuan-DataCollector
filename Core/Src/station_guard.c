#include "main.h"
#include "station_guard.h"
#include "rs485_sensors.h"
#include <stdio.h>

static uint32_t reset_flags, boots, trips, last_feed, max_gap;
static unsigned stored;
uint32_t Guard_Trips(void) { return trips; }
const char *Guard_Cause(void)
{
  if (reset_flags&RCC_RSR_IWDGRSTF) return "iwdg";
  if (reset_flags&RCC_RSR_WWDGRSTF) return "wwdg";
  if (reset_flags&RCC_RSR_SFTRSTF) return "software";
  if (reset_flags&RCC_RSR_PORRSTF) return "power";
  if (reset_flags&RCC_RSR_BORRSTF) return "brownout";
  if (reset_flags&RCC_RSR_PINRSTF) return "pin";
  return "other";
}

void Guard_Start(void)
{
  reset_flags=RCC->RSR;
  /* A halted debug session can intentionally last longer than the timeout. */
  DBGMCU->APB4FZ1 |= DBGMCU_APB4FZ1_DBG_IWDG1;
  IWDG1->KR=0xCCCC;
  IWDG1->KR=0x5555;
  IWDG1->PR=5; /* /128, 3000 counts, nominal 12 seconds at 32 kHz */
  IWDG1->RLR=2999;
  while (IWDG1->SR) {} /* already running, failure to latch forces reset */
  IWDG1->KR=0xAAAA;
}

void Guard_RecordBoot(void)
{
  /* BKP0..1 belong to the UTC calendar. Never reset the backup domain. */
  __HAL_RCC_RTC_CLK_ENABLE();
  if (TAMP->BKP2R==0x47524431U) {
    boots=TAMP->BKP3R;
    trips=TAMP->BKP4R;
  }
  ++boots;
  if (reset_flags&RCC_RSR_IWDGRSTF) ++trips;
  TAMP->BKP3R=boots;
  TAMP->BKP4R=trips;
  TAMP->BKP2R=0x47524431U;
  stored=TAMP->BKP3R==boots && TAMP->BKP4R==trips;
  RCC->RSR |= RCC_RSR_RMVF;
}

/* Called after a completed foreground pass or a completed flash chunk only.
   A failed bus transaction counts as progress. No IRQ can feed this watchdog. */
void Guard_Progress(void)
{
  uint32_t now=HAL_GetTick(), gap=now-last_feed;
  if (gap<250U || !Sensors_Progressing(now)) return;
  if (gap>max_gap) max_gap=gap;
  IWDG1->KR=0xAAAA;
  last_feed=now;
}

void Guard_Report(char *out,unsigned size)
{
  snprintf(out,size,"{\"uptime_ms\":%lu,\"reset\":\"%s\",\"rsr\":%lu,\"boots\":%lu,"
    "\"iwdg_resets\":%lu,\"backup_ok\":%u,\"iwdg_nominal_ms\":12000,\"max_feed_gap_ms\":%lu}",
    (unsigned long)HAL_GetTick(),Guard_Cause(),(unsigned long)reset_flags,(unsigned long)boots,
    (unsigned long)trips,stored,(unsigned long)max_gap);
}
