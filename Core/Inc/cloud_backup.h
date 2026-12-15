#ifndef CLOUD_BACKUP_H
#define CLOUD_BACKUP_H
#include "w25q512.h"
#define CLOUD_BASE 0x03FF1000U
#define CLOUD_END  0x03FF3000U
int Cloud_Signal(UART_HandleTypeDef *uart);
void Cloud_Begin(void);
void Cloud_Maintain(W25Q512 *flash);
int Cloud_Ready(void);
int Cloud_Save(W25Q512 *flash, UART_HandleTypeDef *uart);
void Cloud_Status(char *out,unsigned size);
/* 0 idle, 1 verified, 2 rebooting, -1 timeout, -2 rejected/invalid. */
int Cloud_Check(W25Q512 *flash,UART_HandleTypeDef *uart);
#endif
