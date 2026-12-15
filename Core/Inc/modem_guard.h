#ifndef MODEM_GUARD_H
#define MODEM_GUARD_H
#include <stdint.h>

/* Observe the DTU command port, not Internet or broker availability. */
enum { MODEM_BOOT_MS=30000U, MODEM_OFF_MS=3000U, MODEM_GAP_MS=10000U,
       MODEM_COOLDOWN_MS=300000U, MODEM_CHECK_MS=15000U };
typedef enum { MODEM_BOOT, MODEM_RUN, MODEM_OFF } ModemPhase;
typedef struct {
  ModemPhase phase;
  uint32_t since, last_probe, last_miss, misses, resets, last_reset;
  unsigned cooldown;
} ModemGuard;

static inline void Modem_Observe(ModemGuard *g,uint32_t now,int replied)
{
  if (g->phase!=MODEM_RUN) return;
  g->last_probe=now;
  if (replied) g->misses=0;
  else if (!g->misses || now-g->last_miss>=MODEM_GAP_MS) {
    g->last_miss=now;
    if (g->misses<3U) ++g->misses;
  }
}

/* +1 cuts power, -1 restores it, 0 leaves EN untouched. */
static inline int Modem_Step(ModemGuard *g,uint32_t now,int active)
{
  if (!active) g->misses=0;
  if (g->cooldown && now-g->last_reset>=MODEM_COOLDOWN_MS) g->cooldown=0;
  if (g->phase==MODEM_OFF && now-g->since>=MODEM_OFF_MS) {
    g->phase=MODEM_BOOT;
    g->since=now;
    return -1;
  }
  if (g->phase==MODEM_BOOT && now-g->since>=MODEM_BOOT_MS) {
    g->phase=MODEM_RUN;
    g->last_probe=now;
  }
  if (g->phase==MODEM_RUN && active && !g->cooldown && g->misses>=3U &&
      now-g->last_probe<2000U) {
    g->misses=0;
    g->phase=MODEM_OFF;
    g->since=g->last_reset=now;
    ++g->resets;
    g->cooldown=1;
    return 1;
  }
  return 0;
}
#endif
