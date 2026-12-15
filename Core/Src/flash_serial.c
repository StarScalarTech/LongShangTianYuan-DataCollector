#include "cloud_backup.h"
#include "station_guard.h"
#include "rs485_sensors.h"
#include "vcp_ring.h"
#include "flash_serial.h"
#include "rs485_sensors.h"

#include <string.h>

enum { INFO = 1, READ, ERASE, WRITE, CALC_CRC };
enum { OK = 0, INVALID, IO_ERROR, BAD_CRC };
enum { TRANSFER_TIMEOUT = 1000, BUFFER_SIZE = 8192 };

static const uint8_t magic[] = {'F', 'L', 'S', '1'};
static uint8_t buffer[BUFFER_SIZE];

static uint32_t get_u32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_u32(uint8_t *p, uint32_t value)
{
  for (unsigned i = 0; i < 4U; ++i)
  {
    p[i] = (uint8_t)(value >> (8U * i));
  }
}

static uint32_t crc_update(uint32_t crc, const uint8_t *data, uint32_t size)
{
  static const uint32_t table[16] = {
    0x00000000U, 0x1DB71064U, 0x3B6E20C8U, 0x26D930ACU,
    0x76DC4190U, 0x6B6B51F4U, 0x4DB26158U, 0x5005713CU,
    0xEDB88320U, 0xF00F9344U, 0xD6D6A3E8U, 0xCB61B38CU,
    0x9B64C2B0U, 0x86D3D2D4U, 0xA00AE278U, 0xBDBDF21CU,
  };
  for (uint32_t i = 0; i < size; ++i)
  {
    crc ^= data[i];
    crc = (crc >> 4) ^ table[crc & 15U];
    crc = (crc >> 4) ^ table[crc & 15U];
  }
  return crc;
}

static HAL_StatusTypeDef reply(UART_HandleTypeDef *uart, uint32_t status, uint32_t value)
{
  uint8_t msg[12];
  memcpy(msg, magic, sizeof magic);
  put_u32(msg + 4, status);
  put_u32(msg + 8, value);
  return Vcp_Write(msg, sizeof msg, TRANSFER_TIMEOUT);
}

static HAL_StatusTypeDef flash_crc(W25Q512 *flash, uint32_t offset, uint32_t size,
                                  uint32_t *result)
{
  uint32_t crc = UINT32_MAX;
  while (size != 0U)
  {
    const uint32_t chunk = size > sizeof buffer ? sizeof buffer : size;
    if (W25Q512_Read(flash, offset, buffer, chunk) != HAL_OK)
    {
      return HAL_ERROR;
    }
    crc = crc_update(crc, buffer, chunk);
    offset += chunk;
    size -= chunk;
    Sensors_Poll();
    Guard_Progress();
  }
  *result = ~crc;
  return HAL_OK;
}

static unsigned matched;
void FlashSerial_Reset(void) { matched=0; }

void FlashSerial_HandleByte(W25Q512 *flash, UART_HandleTypeDef *uart, uint8_t byte)
{
  uint8_t request[16];
  if (byte != magic[matched])
  {
    matched = byte == magic[0] ? 1U : 0U;
    return;
  }
  if (++matched < sizeof magic)
  {
    return;
  }
  matched = 0;
  if (Vcp_Read(request, sizeof request, TRANSFER_TIMEOUT) != HAL_OK)
  {
    return;
  }

  const uint32_t op = get_u32(request);
  const uint32_t offset = get_u32(request + 4);
  const uint32_t size = get_u32(request + 8);
  const uint32_t expected_crc = get_u32(request + 12);
  if (op == INFO)
  {
    (void)reply(uart, OK, flash->jedec_id);
    return;
  }
  if (offset >= W25Q512_CAPACITY || size == 0U || size > W25Q512_CAPACITY - offset ||
      (offset < 0x03FF5000U && offset+size > 0x03FF0000U) ||
      ((op == READ || op == WRITE) && size > sizeof buffer) ||
      (op == ERASE && ((offset | size) % W25Q512_SECTOR_SIZE) != 0U))
  {
    (void)reply(uart, INVALID, 0);
    return;
  }
  switch (op)
  {
    case READ:
      if (W25Q512_Read(flash, offset, buffer, size) != HAL_OK)
      {
        (void)reply(uart, IO_ERROR, 0);
      }
      else if (reply(uart, OK, size) == HAL_OK)
      {
        (void)Vcp_Write(buffer, (uint16_t)size, TRANSFER_TIMEOUT);
      }
      break;
    case ERASE:
      (void)reply(uart, W25Q512_Erase(flash, offset, size) == HAL_OK ? OK : IO_ERROR, 0);
      break;
    case WRITE:
      if (reply(uart, OK, size) != HAL_OK ||
          Vcp_Read(buffer, (uint16_t)size, TRANSFER_TIMEOUT) != HAL_OK)
      {
        (void)reply(uart, IO_ERROR, 0);
      }
      else if (~crc_update(UINT32_MAX, buffer, size) != expected_crc)
      {
        (void)reply(uart, BAD_CRC, 0);
      }
      else
      {
        (void)reply(uart, W25Q512_Program(flash, offset, buffer, size) == HAL_OK ? OK : IO_ERROR, 0);
      }
      break;
    case CALC_CRC:
    {
      uint32_t crc = 0;
      const HAL_StatusTypeDef result = flash_crc(flash, offset, size, &crc);
      (void)reply(uart, result == HAL_OK ? OK : IO_ERROR, crc);
      break;
    }
    default:
      (void)reply(uart, INVALID, 0);
      break;
  }
}
