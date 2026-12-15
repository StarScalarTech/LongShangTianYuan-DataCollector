#ifndef FLASH_SERIAL_H
#define FLASH_SERIAL_H

#include "w25q512.h"

void FlashSerial_Reset(void);
void FlashSerial_HandleByte(W25Q512 *flash, UART_HandleTypeDef *uart, uint8_t byte);

#endif
