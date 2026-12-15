#ifndef RS485_SENSORS_H
#define RS485_SENSORS_H
#include "main.h"

typedef struct {
  uint16_t moisture_x10, ec_us_cm, ph_x10, npk_stored[3], salinity, tds;
  int16_t temp_c_x10;
} SoilData;

typedef struct {
  uint16_t rh_x10, co2_ppm, pressure_kpa_x10;
  int16_t temp_c_x10;
  uint32_t lux;
} WeatherData;

typedef enum { SENSOR_WAIT, SENSOR_OK, SENSOR_TIMEOUT, SENSOR_CRC,
               SENSOR_FRAME, SENSOR_EXCEPTION, SENSOR_UART, SENSOR_RANGE } SensorStatus;
typedef struct {
  SensorStatus status;
  uint8_t exception;
  uint32_t good, failed, last_good_ms;
} SensorInfo;

/* Updated in main context only. Data retained on failure; check info first. */
extern SoilData soil;
extern WeatherData weather;
extern SensorInfo soil_info, weather_info;
void Sensors_Init(UART_HandleTypeDef *first, UART_HandleTypeDef *second);
void Sensors_ConfigReport(char *out, unsigned size);
int Sensors_Configure(const char *args);
int Sensors_SoilDemoAllowed(void);
int Sensors_SoilEnabled(void);
int Sensors_SoilFresh(void);
extern uint64_t weather_utc_ms;
int Sensors_WeatherFresh(void);
void Sensors_Poll(void);
int Sensors_Progressing(uint32_t now);
void Sensors_Report(char *out, unsigned size);
#endif
