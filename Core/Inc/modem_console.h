#ifndef MODEM_CONSOLE_H
#define MODEM_CONSOLE_H

#include "w25q512.h"

HAL_StatusTypeDef ModemConsole_Init(UART_HandleTypeDef *uart4, UART_HandleTypeDef *uart5);
void ModemConsole_Poll(W25Q512 *flash, UART_HandleTypeDef *debug_uart);

#endif
