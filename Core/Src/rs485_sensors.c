#include "station_clock.h"
#include "rs485_sensors.h"
#include <stdio.h>


#define SOIL_ID 81U
#define WEATHER_ID 1U

#define TIMEOUT_MS 500U

SoilData soil;
WeatherData weather;
uint64_t weather_utc_ms;
SensorInfo soil_info, weather_info;

typedef enum { IDLE, TX, HEADER, BODY, DONE, ERROR_RX, BAD_HEADER } Phase;
typedef struct {
  UART_HandleTypeDef *uart;
  SensorInfo *info;
  uint32_t started, completed;
  volatile uint32_t received_ms;
  volatile Phase phase;
  uint8_t tx[8], rx[23];
} Bus;
static Bus buses[2];
static unsigned enabled[2] = {1, 1};
static unsigned soil_seen, soil_manual;
static unsigned period[2] = {2000, 2000};

static uint16_t crc16(const uint8_t *p, unsigned n)
{
  uint16_t crc = 0xffff;
  while (n--) {
    crc ^= *p++;
    for (unsigned i = 0; i < 8; ++i)
      crc = (crc >> 1) ^ ((crc & 1U) ? 0xa001U : 0U);
  }
  return crc;
}

static void setup(Bus *b, UART_HandleTypeDef *uart, SensorInfo *info,
                  uint8_t id, uint16_t start, uint8_t count, IRQn_Type irq)
{
  b->uart = uart;
  b->info = info;
  b->started = b->completed = HAL_GetTick();
  b->tx[0] = id;
  b->tx[1] = 3;
  b->tx[2] = start >> 8;
  b->tx[3] = start;
  b->tx[4] = 0;
  b->tx[5] = count;
  uint16_t crc = crc16(b->tx, 6);
  b->tx[6] = crc;
  b->tx[7] = crc >> 8;
  HAL_NVIC_SetPriority(irq, 6, 0);
  HAL_NVIC_EnableIRQ(irq);
}

void Sensors_Init(UART_HandleTypeDef *first, UART_HandleTypeDef *second)
{
  setup(&buses[0], first, &soil_info, SOIL_ID, 0, 4, USART1_IRQn);
  setup(&buses[1], second, &weather_info, WEATHER_ID, 500, 8, USART3_IRQn);
}

static Bus *lookup(UART_HandleTypeDef *u)
{
  for (unsigned i = 0; i < 2; ++i)
    if (buses[i].uart == u) return &buses[i];
  return NULL;
}

void USART1_IRQHandler(void) { HAL_UART_IRQHandler(buses[0].uart); }
void USART3_IRQHandler(void) { HAL_UART_IRQHandler(buses[1].uart); }

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *u)
{
  Bus *b = lookup(u);
  if (!b || b->phase != TX) return;
  /* TC: hardware DE is released, discard any local echo. */
  __HAL_UART_SEND_REQ(u, UART_RXDATA_FLUSH_REQUEST);
  __HAL_UART_CLEAR_FLAG(u, UART_CLEAR_OREF | UART_CLEAR_FEF | UART_CLEAR_NEF);
  b->phase = HEADER;
  if (HAL_UART_Receive_IT(u, b->rx, 3) != HAL_OK) b->phase = ERROR_RX;
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *u)
{
  Bus *b = lookup(u);
  if (!b) return;
  if (b->phase == BODY) {
    b->received_ms=HAL_GetTick();
    b->phase = DONE;
  } else if (b->phase == HEADER) {
    uint8_t *r = b->rx;
    if (r[0] != b->tx[0] || (r[1] != 0x83 &&
        (r[1] != 3 || r[2] != b->tx[5] * 2U))) {
      b->phase = BAD_HEADER;
      return;
    }
    b->phase = BODY;
    if (HAL_UART_Receive_IT(u, r + 3, r[1] == 0x83 ? 2 : r[2] + 2) != HAL_OK)
      b->phase = ERROR_RX;
  }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *u)
{
  Bus *b = lookup(u);
  if (b && (b->phase == HEADER || b->phase == BODY)) b->phase = ERROR_RX;
}

static SensorStatus decode(Bus *b)
{
  const uint8_t *r = b->rx;
  unsigned n = r[1] == 0x83 ? 3U : 3U + r[2];
  if (crc16(r, n) != (r[n] | (r[n+1] << 8))) return SENSOR_CRC;
  if (r[1] == 0x83) {
    b->info->exception = r[2];
    return SENSOR_EXCEPTION;
  }
  uint16_t v[9];
  for (unsigned i = 0; i < b->tx[5]; ++i)
    v[i] = (r[3+2*i] << 8) | r[4+2*i];
  /* Reject impossible values before replacing the last good reading. */
  if (b==&buses[1]) {
    if (v[0]>1000U || (int16_t)v[1]<-400 || (int16_t)v[1]>1200 ||
        v[3]==0xffffU || !v[5] || v[5]>1200U ||
        (((uint32_t)v[6]<<16)|v[7])>200000U) return SENSOR_RANGE;
  } else if (v[0]>1000U || v[3]>140U || v[2]==0xffffU ||
             (int16_t)v[1]<-500 || (int16_t)v[1]>1250) return SENSOR_RANGE;
  if (b == &buses[0])
    soil = (SoilData){.moisture_x10=v[0], .ec_us_cm=v[2], .ph_x10=v[3], .temp_c_x10=(int16_t)v[1]};
  else
    /* CO2 variant: 502 and 504 are reserved. */
    weather = (WeatherData){.rh_x10=v[0], .temp_c_x10=(int16_t)v[1],
                            .co2_ppm=v[3], .pressure_kpa_x10=v[5],
                            .lux=((uint32_t)v[6] << 16) | v[7]};
  return SENSOR_OK;
}

static void poll_bus(Bus *b, uint32_t now)
{
  uint32_t elapsed = now - b->started;
  Phase phase = b->phase;
  SensorInfo *s = b->info;
  if (phase == IDLE) {
    if (elapsed < period[b - buses]) return;
    b->started = now;
    b->phase = TX;
    if (HAL_UART_Transmit_IT(b->uart, b->tx, 8) != HAL_OK) b->phase = ERROR_RX;
    return;
  }
  if (phase != DONE && phase != BAD_HEADER && phase != ERROR_RX && elapsed < TIMEOUT_MS)
    return;
  b->completed=now;
  s->exception = 0;
  if (phase == DONE && b->received_ms-b->started < TIMEOUT_MS) s->status = decode(b);
  else {
    b->phase = IDLE;
    HAL_UART_Abort(b->uart);
    s->status = phase == BAD_HEADER ? SENSOR_FRAME :
                phase == ERROR_RX ? SENSOR_UART : SENSOR_TIMEOUT;
  }
  if (s->status == SENSOR_OK) {
    if (b==&buses[0]) soil_seen=1;
    s->good++;
    s->last_good_ms = b->received_ms;
    if (b==&buses[1]) {
      uint64_t utc=StationClock_Now();
      uint32_t age=HAL_GetTick()-b->received_ms;
      weather_utc_ms=utc>age ? utc-age : 0;
    }
  } else s->failed++;
  b->phase = IDLE;
}

int Sensors_Progressing(uint32_t now)
{
  for (unsigned i=0;i<2;i++)
    if (enabled[i] && now-buses[i].completed>period[i]+TIMEOUT_MS+4000U) return 0;
  return 1;
}

void Sensors_Poll(void)
{
  if (enabled[0]) poll_bus(&buses[0], HAL_GetTick());
  if (enabled[1]) poll_bus(&buses[1], HAL_GetTick());
}

/* Never resume simulated telemetry after a real sample during this boot. */
int Sensors_SoilDemoAllowed(void) { return !soil_seen && (!soil_manual || !enabled[0]); }
int Sensors_SoilEnabled(void) { return enabled[0]!=0; }
int Sensors_SoilFresh(void)
{
  return enabled[0] && soil_info.status==SENSOR_OK &&
         HAL_GetTick()-soil_info.last_good_ms<=period[0]+TIMEOUT_MS;
}

int Sensors_WeatherFresh(void)
{
  return enabled[1] && weather_info.status == SENSOR_OK &&
         HAL_GetTick() - weather_info.last_good_ms <= period[1]+1000U;
}

void Sensors_ConfigReport(char *out, unsigned size)
{
  snprintf(out, size, "{\"soil\":[%u,%u,%lu,%u],\"weather\":[%u,%u,%lu,%u]}",
           enabled[0], buses[0].tx[0], (unsigned long)buses[0].uart->Init.BaudRate, period[0],
           enabled[1], buses[1].tx[0], (unsigned long)buses[1].uart->Init.BaudRate, period[1]);
}

/* Volatile master settings only. No write commands go to the sensors. */
int Sensors_Configure(const char *args)
{
  unsigned v[5] = {0};
  for (unsigned i=0; i<5; ++i) {
    if (*args<'0' || *args>'9') return 0;
    while (*args>='0' && *args<='9') {
      v[i]=v[i]*10U+(unsigned)(*args++-'0');
      if (v[i]>115200U) return 0;
    }
    if (i<4 && *args++!=' ') return 0;
  }
  if (*args || v[0]<1 || v[0]>2 || v[1]>1 || v[2]<1 || v[2]>254 ||
      v[3]<1200 || v[4]<1000 || v[4]>60000) return 0;
  unsigned i=v[0]-1;
  Bus *b=&buses[i];
  IRQn_Type irq=i ? USART3_IRQn : USART1_IRQn;
  HAL_NVIC_DisableIRQ(irq);
  HAL_UART_Abort(b->uart);
  b->phase=IDLE;
  b->uart->Init.BaudRate=v[3];
  if (HAL_RS485Ex_Init(b->uart, UART_DE_POLARITY_HIGH, 0, 0)!=HAL_OK) {
    enabled[i]=0;
    b->info->status=SENSOR_UART;
    HAL_NVIC_EnableIRQ(irq);
    return 0;
  }
  if (!i) soil_manual=1;
  enabled[i]=v[1];
  period[i]=v[4];
  *b->info=(SensorInfo){0};
  if (i) weather_utc_ms=0;
  if (i) weather=(WeatherData){0}; else soil=(SoilData){0};
  setup(b,b->uart,b->info,v[2],i ? 500 : 0,i ? 8 : 4,irq);
  b->started=HAL_GetTick()-period[i]+200U;
  return 1;
}

void Sensors_Report(char *out, unsigned size)
{
  static const char *const names[] = {"wait","ok","timeout","crc","frame","exception","uart","range"};
  if (size < 2U) return;
  *out++ = '{';
  --size;
  if (enabled[0]) {
  int used = snprintf(out, size,
    "\"soil\":{\"status\":\"%s\",\"ex\":%u,\"good\":%lu,\"failed\":%lu,\"last_ms\":%lu,"
    "\"moisture_x10\":%u,\"temp_c_x10\":%d,\"ec_us_cm\":%u,\"ph_x10\":%u,"
    "\"npk_stored\":[%u,%u,%u],\"salinity\":%u,\"tds\":%u},",
    names[soil_info.status==SENSOR_OK && !Sensors_SoilFresh() ? SENSOR_TIMEOUT : soil_info.status], soil_info.exception, (unsigned long)soil_info.good,
    (unsigned long)soil_info.failed, (unsigned long)soil_info.last_good_ms,
    soil.moisture_x10, soil.temp_c_x10, soil.ec_us_cm, soil.ph_x10,
    soil.npk_stored[0], soil.npk_stored[1], soil.npk_stored[2], soil.salinity, soil.tds);
  if (used < 0 || (unsigned)used >= size) return;
  out += used;
  size -= (unsigned)used;
  }
  snprintf(out, size,
    "\"weather\":{\"status\":\"%s\",\"ex\":%u,\"good\":%lu,\"failed\":%lu,\"last_ms\":%lu,"
    "\"rh_x10\":%u,\"temp_c_x10\":%d,\"co2_ppm\":%u,"
    "\"pressure_kpa_x10\":%u,\"lux\":%lu}}\r\n",
    enabled[1] ? names[weather_info.status] : "off", weather_info.exception, (unsigned long)weather_info.good,
    (unsigned long)weather_info.failed, (unsigned long)weather_info.last_good_ms,
    weather.rh_x10, weather.temp_c_x10, weather.co2_ppm, weather.pressure_kpa_x10, (unsigned long)weather.lux);
}
