#ifndef PLATFORM_JSON_H
#define PLATFORM_JSON_H
#include <stdint.h>
#define DEVICE_ID "demo001"
int Platform_Format(char *out,unsigned size,uint64_t sample_ms);
void Platform_Demo(unsigned enable);
#endif
