#ifndef VCP_RING_H
#define VCP_RING_H
#include "main.h"
void Vcp_Init(void);
int Vcp_Get(uint8_t *byte);
HAL_StatusTypeDef Vcp_Read(uint8_t *data, uint16_t size, uint32_t timeout);
HAL_StatusTypeDef Vcp_Write(const uint8_t *data, uint16_t size, uint32_t timeout);
HAL_StatusTypeDef Vcp_Frame(const void *head, uint16_t h, const void *body, uint16_t b, uint32_t timeout);
void Vcp_Report(char *out, unsigned size);
#endif
