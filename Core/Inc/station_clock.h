#ifndef STATION_CLOCK_H
#define STATION_CLOCK_H
#include <stdint.h>
void StationClock_Init(void);
int StationClock_Due(void);
int StationClock_Set(uint32_t epoch);
void StationClock_ConfirmLater(void);
void StationClock_Retry(void);
void StationClock_Force(void);
uint64_t StationClock_Now(void);
int StationClock_Format(uint64_t utc_ms, char out[25]);
void StationClock_Report(char *out, unsigned size);
#endif
