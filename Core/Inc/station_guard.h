#pragma once
#include <stdint.h>
uint32_t Guard_Trips(void);
const char *Guard_Cause(void);
void Guard_Start(void);
void Guard_RecordBoot(void);
void Guard_Progress(void);
void Guard_Report(char *out, unsigned size);
