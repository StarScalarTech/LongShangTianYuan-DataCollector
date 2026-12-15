#ifndef W25Q512_H
#define W25Q512_H

#include "stm32h7xx_hal.h"

#define W25Q512_CAPACITY     (64U * 1024U * 1024U)
#define W25Q512_SECTOR_SIZE  4096U
#define W25Q512_BLOCK_SIZE   65536U

typedef struct
{
  OSPI_HandleTypeDef *bus;
  uint32_t jedec_id, retry_at, recoveries, init_errors;
  unsigned retry_pending;
} W25Q512;

HAL_StatusTypeDef W25Q512_Init(W25Q512 *flash, OSPI_HandleTypeDef *bus);
void W25Q512_Service(W25Q512 *flash);
HAL_StatusTypeDef W25Q512_Read(W25Q512 *flash, uint32_t offset, uint8_t *data, uint32_t size);
/* Program in already erased space. Splits writes at 256-byte page boundaries. */
HAL_StatusTypeDef W25Q512_Program(W25Q512 *flash, uint32_t offset, const uint8_t *data, uint32_t size);
/* Erase whole sectors, using 64 KiB block erase when aligned. */
HAL_StatusTypeDef W25Q512_Erase(W25Q512 *flash, uint32_t offset, uint32_t size);

#endif
