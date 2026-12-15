#include "station_guard.h"
#include "rs485_sensors.h"
#include "w25q512.h"

enum
{
  READ_ID = 0x9F, READ_STATUS = 0x05, WRITE_ENABLE = 0x06,
  READ_4B = 0x13, PROGRAM_4B = 0x12, ERASE_4K_4B = 0x21, ERASE_64K_4B = 0xDC,
  STATUS_BUSY = 1, STATUS_WEL = 2, PAGE_SIZE = 256, BUS_TIMEOUT = 100
};

static HAL_StatusTypeDef command(W25Q512 *flash, uint8_t opcode, uint32_t offset,
                                 uint32_t size)
{
  OSPI_RegularCmdTypeDef cmd = {0};
  cmd.OperationType = HAL_OSPI_OPTYPE_COMMON_CFG;
  cmd.FlashId = HAL_OSPI_FLASH_ID_1;
  cmd.Instruction = opcode;
  cmd.InstructionMode = HAL_OSPI_INSTRUCTION_1_LINE;
  cmd.InstructionSize = HAL_OSPI_INSTRUCTION_8_BITS;
  cmd.Address = offset;
  cmd.AddressMode = (opcode == READ_4B || opcode == PROGRAM_4B ||
                     opcode == ERASE_4K_4B || opcode == ERASE_64K_4B)
                      ? HAL_OSPI_ADDRESS_1_LINE : HAL_OSPI_ADDRESS_NONE;
  cmd.AddressSize = HAL_OSPI_ADDRESS_32_BITS;
  cmd.DataMode = size != 0U ? HAL_OSPI_DATA_1_LINE : HAL_OSPI_DATA_NONE;
  cmd.NbData = size;
  cmd.SIOOMode = HAL_OSPI_SIOO_INST_EVERY_CMD;
  return HAL_OSPI_Command(flash->bus, &cmd, BUS_TIMEOUT);
}

static HAL_StatusTypeDef read_status(W25Q512 *flash, uint8_t *status)
{
  if (command(flash, READ_STATUS, 0, 1) != HAL_OK)
  {
    return HAL_ERROR;
  }
  return HAL_OSPI_Receive(flash->bus, status, BUS_TIMEOUT);
}

static HAL_StatusTypeDef wait_ready(W25Q512 *flash, uint32_t timeout)
{
  const uint32_t start = HAL_GetTick();
  do
  {
    uint8_t status;
    if (read_status(flash, &status) != HAL_OK)
    {
      return HAL_ERROR;
    }
    if ((status & STATUS_BUSY) == 0)
    {
      return HAL_OK;
    }
  } while ((HAL_GetTick() - start) < timeout);
  return HAL_TIMEOUT;
}

static HAL_StatusTypeDef write_enable(W25Q512 *flash)
{
  uint8_t status;
  if (command(flash, WRITE_ENABLE, 0, 0) != HAL_OK ||
      read_status(flash, &status) != HAL_OK ||
      (status & STATUS_WEL) == 0)
  {
    return HAL_ERROR;
  }
  return HAL_OK;
}

static HAL_StatusTypeDef write_complete(W25Q512 *flash, uint32_t timeout)
{
  HAL_StatusTypeDef result = wait_ready(flash, timeout);
  if (result != HAL_OK)
  {
    return result;
  }
  uint8_t status;
  if (read_status(flash, &status) != HAL_OK || (status & STATUS_WEL) != 0U)
  {
    return HAL_ERROR;
  }
  return HAL_OK;
}

static int valid_range(const W25Q512 *flash, uint32_t offset, uint32_t size)
{
  return flash != NULL && (flash->jedec_id == 0xEF4020U || flash->jedec_id == 0xEF7020U) &&
         size != 0U && offset < W25Q512_CAPACITY && size <= W25Q512_CAPACITY - offset;
}

HAL_StatusTypeDef W25Q512_Init(W25Q512 *flash, OSPI_HandleTypeDef *bus)
{
  uint8_t bytes[3];
  flash->retry_pending=0;
  flash->bus = bus;
  flash->jedec_id = 0;
  if (command(flash, READ_ID, 0, sizeof bytes) != HAL_OK ||
      HAL_OSPI_Receive(bus, bytes, BUS_TIMEOUT) != HAL_OK)
  {
    return HAL_ERROR;
  }
  flash->jedec_id = ((uint32_t)bytes[0] << 16) | ((uint32_t)bytes[1] << 8) | bytes[2];
  if (!valid_range(flash, 0, 1))
  {
    return HAL_ERROR;
  }
  if (wait_ready(flash,500)==HAL_OK) return HAL_OK;
  flash->jedec_id=0;
  return HAL_ERROR;
}

/* No erase/program during recovery. Only one bounded attempt per deadline. */
void W25Q512_Service(W25Q512 *flash)
{
  if (!flash || !flash->bus || valid_range(flash,0,1)) return;
  if (flash->retry_pending && (int32_t)(HAL_GetTick()-flash->retry_at)<0) return;
  OSPI_HandleTypeDef *bus=flash->bus;
  OSPIM_CfgTypeDef cfg={0};
  cfg.ClkPort=1; cfg.NCSPort=1; cfg.IOLowPort=HAL_OSPIM_IOPORT_1_LOW;
  (void)HAL_OSPI_Abort(bus);
  if (HAL_OSPI_DeInit(bus)==HAL_OK && HAL_OSPI_Init(bus)==HAL_OK &&
      HAL_OSPIM_Config(bus,&cfg,200)==HAL_OK && W25Q512_Init(flash,bus)==HAL_OK) {
    ++flash->recoveries;
    return;
  }
  flash->jedec_id=0;
  ++flash->init_errors;
  flash->retry_pending=1;
  flash->retry_at=HAL_GetTick()+(flash->init_errors<4U?2000U:30000U);
}

HAL_StatusTypeDef W25Q512_Read(W25Q512 *flash, uint32_t offset, uint8_t *data, uint32_t size)
{
  if (!data || !valid_range(flash,offset,size)) return HAL_ERROR;
  if (command(flash,READ_4B,offset,size)==HAL_OK &&
      HAL_OSPI_Receive(flash->bus,data,BUS_TIMEOUT)==HAL_OK) return HAL_OK;
  flash->jedec_id=0;
  return HAL_ERROR;
}

HAL_StatusTypeDef W25Q512_Program(W25Q512 *flash, uint32_t offset, const uint8_t *data,
                                  uint32_t size)
{
  if (data == NULL || !valid_range(flash, offset, size))
  {
    return HAL_ERROR;
  }
  while (size != 0U)
  {
    uint32_t chunk = PAGE_SIZE - (offset % PAGE_SIZE);
    if (chunk > size)
    {
      chunk = size;
    }
    if (write_enable(flash) != HAL_OK ||
        command(flash, PROGRAM_4B, offset, chunk) != HAL_OK ||
        HAL_OSPI_Transmit(flash->bus, (uint8_t *)data, BUS_TIMEOUT) != HAL_OK)
    {
      return HAL_ERROR;
    }
    HAL_StatusTypeDef result = write_complete(flash, 30);
    if (result != HAL_OK)
    {
      return result;
    }
    offset += chunk;
    data += chunk;
    size -= chunk;
    Sensors_Poll();
    Guard_Progress();
  }
  return HAL_OK;
}

HAL_StatusTypeDef W25Q512_Erase(W25Q512 *flash, uint32_t offset, uint32_t size)
{
  if (!valid_range(flash, offset, size) ||
      ((offset | size) % W25Q512_SECTOR_SIZE) != 0U)
  {
    return HAL_ERROR;
  }
  while (size != 0U)
  {
    const int block = (offset % W25Q512_BLOCK_SIZE) == 0U && size >= W25Q512_BLOCK_SIZE;
    const uint32_t chunk = block ? W25Q512_BLOCK_SIZE : W25Q512_SECTOR_SIZE;
    if (write_enable(flash) != HAL_OK ||
        command(flash, block ? ERASE_64K_4B : ERASE_4K_4B, offset, 0) != HAL_OK)
    {
      return HAL_ERROR;
    }
    HAL_StatusTypeDef result = write_complete(flash, block ? 3000U : 1000U);
    if (result != HAL_OK)
    {
      return result;
    }
    offset += chunk;
    size -= chunk;
    Sensors_Poll();
    Guard_Progress();
  }
  return HAL_OK;
}
