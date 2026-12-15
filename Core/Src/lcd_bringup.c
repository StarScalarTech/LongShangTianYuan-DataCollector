#include "lcd_bringup.h"
#include "fnt2.h"

enum { LCD_WIDTH = 400, LCD_HEIGHT = 960 };

/* ST7701S command, length, parameters, from the regen display baseline. */
static const uint8_t panel_sequence[] =
{
  0xFF, 0x05, 0x77, 0x01, 0x00, 0x00, 0x13, 0xEF, 0x01, 0x08, 0xFF, 0x05,
  0x77, 0x01, 0x00, 0x00, 0x10, 0xC0, 0x02, 0x77, 0x00, 0xC1, 0x02, 0x0E,
  0x0C, 0xC2, 0x02, 0x07, 0x02, 0xCC, 0x01, 0x30, 0xB0, 0x10, 0x00, 0x17,
  0x1F, 0x0E, 0x11, 0x06, 0x0D, 0x08, 0x07, 0x26, 0x03, 0x11, 0x0F, 0x2A,
  0x31, 0x1C, 0xB1, 0x10, 0x00, 0x17, 0x1F, 0x0D, 0x11, 0x07, 0x0C, 0x08,
  0x08, 0x26, 0x04, 0x11, 0x0F, 0x2A, 0x31, 0x1C, 0xFF, 0x05, 0x77, 0x01,
  0x00, 0x00, 0x11, 0xB0, 0x01, 0x75, 0xB1, 0x01, 0x69, 0xB2, 0x01, 0x85,
  0xB3, 0x01, 0x80, 0xB5, 0x01, 0x49, 0xB7, 0x01, 0x87, 0xB8, 0x01, 0x13,
  0xB9, 0x02, 0x10, 0x1F, 0xBB, 0x01, 0x03, 0xC0, 0x01, 0x01, 0xC1, 0x01,
  0x88, 0xC2, 0x01, 0x88, 0xD0, 0x01, 0x88, 0xE0, 0x06, 0x00, 0x00, 0x02,
  0x00, 0x00, 0x0C, 0xE1, 0x0B, 0x03, 0x96, 0x05, 0x96, 0x02, 0x96, 0x04,
  0x96, 0x00, 0x44, 0x44, 0xE2, 0x0C, 0x00, 0x00, 0x03, 0x03, 0x00, 0x00,
  0x02, 0x00, 0x00, 0x00, 0x02, 0x00, 0xE3, 0x04, 0x00, 0x00, 0x33, 0x33,
  0xE4, 0x02, 0x44, 0x44, 0xE5, 0x10, 0x0B, 0xD4, 0x28, 0x9C, 0x0D, 0xD6,
  0x28, 0x9C, 0x07, 0xD0, 0x28, 0x9C, 0x09, 0xD2, 0x28, 0x9C, 0xE6, 0x04,
  0x00, 0x00, 0x33, 0x33, 0xE7, 0x02, 0x44, 0x44, 0xE8, 0x10, 0x0A, 0xD5,
  0x28, 0x9C, 0x0C, 0xD7, 0x28, 0x9C, 0x06, 0xD1, 0x28, 0x9C, 0x08, 0xD3,
  0x28, 0x9C, 0xEB, 0x07, 0x00, 0x01, 0xE4, 0xE4, 0x44, 0x88, 0x40, 0xED,
  0x10, 0xFF, 0x45, 0x67, 0xFC, 0x01, 0x3F, 0xAB, 0xFF, 0xFF, 0xBA, 0xF3,
  0x10, 0xCF, 0x76, 0x54, 0xFF, 0xEF, 0x06, 0x08, 0x08, 0x08, 0x45, 0x3F,
  0x54, 0xFF, 0x05, 0x77, 0x01, 0x00, 0x00, 0x13, 0xE8, 0x02, 0x00, 0x0E,
  0xFF, 0x05, 0x77, 0x01, 0x00, 0x00, 0x00, 0x3A, 0x01, 0x66, 0x36, 0x01,
  0x00, 0x11, 0x00, 0xFF, 0x05, 0x77, 0x01, 0x00, 0x00, 0x13, 0xE8, 0x02,
  0x00, 0x0C, 0xE8, 0x02, 0x40, 0x00, 0xFF, 0x05, 0x77, 0x01, 0x00, 0x00,
  0x00, 0x29, 0x00, 0x35, 0x01, 0x00, 0x00, 0x00,
};

/* RGB565 fits a full frame in the H7B0 AXI SRAM. */
static uint16_t framebuffer[LCD_WIDTH * LCD_HEIGHT] __attribute__((aligned(32)));
volatile uint32_t lcd_frame_period_us;

static void spi_delay(void)
{
  const uint32_t start = DWT->CYCCNT;
  const uint32_t cycles = SystemCoreClock / 1000000U;

  while ((uint32_t)(DWT->CYCCNT - start) < cycles)
  {
  }
}

static void panel_frame(uint8_t data, uint8_t value)
{
  const uint16_t frame = ((uint16_t)data << 8) | value;

  for (uint16_t bit = 0x100U; bit != 0U; bit >>= 1)
  {
    HAL_GPIO_WritePin(LCD_SDA_GPIO_Port, LCD_SDA_Pin,
                      (frame & bit) != 0U ? GPIO_PIN_SET : GPIO_PIN_RESET);
    spi_delay();
    HAL_GPIO_WritePin(LCD_SCL_GPIO_Port, LCD_SCL_Pin, GPIO_PIN_SET);
    spi_delay();
    HAL_GPIO_WritePin(LCD_SCL_GPIO_Port, LCD_SCL_Pin, GPIO_PIN_RESET);
    spi_delay();
  }
}

static void panel_init(void)
{
  HAL_GPIO_WritePin(LCD_CS_GPIO_Port, LCD_CS_Pin, GPIO_PIN_SET);
  HAL_GPIO_WritePin(LCD_SCL_GPIO_Port, LCD_SCL_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LCD_RESET_GPIO_Port, LCD_RESET_Pin, GPIO_PIN_RESET);
  HAL_Delay(20);
  HAL_GPIO_WritePin(LCD_RESET_GPIO_Port, LCD_RESET_Pin, GPIO_PIN_SET);
  HAL_Delay(120);

  const uint8_t *entry = panel_sequence;
  while (entry[0] != 0U || entry[1] != 0U)
  {
    const uint8_t command = *entry++;
    const uint8_t length = *entry++;

    HAL_GPIO_WritePin(LCD_CS_GPIO_Port, LCD_CS_Pin, GPIO_PIN_RESET);
    panel_frame(0, command);
    for (uint32_t i = 0; i < length; ++i)
    {
      panel_frame(1, *entry++);
    }
    HAL_GPIO_WritePin(LCD_CS_GPIO_Port, LCD_CS_Pin, GPIO_PIN_SET);
    HAL_Delay(command == 0x11U ? 121U : 1U);
  }
}

static void fill_color_bars(void)
{
  static const uint16_t colors[] = {
    0xFFFF, 0xFFE0, 0x07FF, 0x07E0, 0xF81F, 0xF800, 0x001F, 0x0000,
  };

  for (uint32_t y = 0; y < LCD_HEIGHT; ++y)
  {
    for (uint32_t x = 0; x < LCD_WIDTH; ++x)
    {
      framebuffer[y * LCD_WIDTH + x] = colors[x / 50U];
    }
  }
  __DSB();
}

static HAL_StatusTypeDef draw_font_sample(W25Q512 *flash)
{
  static const struct
  {
    uint32_t offset;
    uint32_t size;
    uint16_t y;
    const char *text;
  } lines[] = {
    {0x00010000U, 0x00010000U, 232, "EN16  Flash font"},
    {0x00020000U, 0x00010000U, 344, "EN24  Aa09"},
    {0x00610000U, 0x00640000U, 456, "中文点阵 CN24"},
    {0x01050000U, 0x00B00000U, 568, "中文显示 CN32"},
  };
  const Fnt2Surface surface = {
    .pixels = framebuffer,
    .width = LCD_WIDTH,
    .height = LCD_HEIGHT,
  };
  for (uint32_t y = 0; y < LCD_HEIGHT; ++y)
  {
    for (uint32_t x = 0; x < LCD_WIDTH; ++x)
    {
      framebuffer[y * LCD_WIDTH + x] = 0xF7BEU;
    }
  }

  for (uint32_t i = 0; i < sizeof lines / sizeof lines[0]; ++i)
  {
    Fnt2Font font;
    if (Fnt2_Open(&font, flash, lines[i].offset, lines[i].size) != HAL_OK ||
        Fnt2_Draw(&font, &surface, 32, lines[i].y, 0x1128U, lines[i].text) != HAL_OK)
    {
      return HAL_ERROR;
    }
  }
  return HAL_OK;
}

static uint32_t measure_frame_period(void)
{
  uint32_t start = 0;
  uint32_t edges = 0;
  uint32_t previous = LTDC->CDSR & LTDC_CDSR_VSYNCS;
  const uint32_t timeout = HAL_GetTick();

  while ((uint32_t)(HAL_GetTick() - timeout) < 80U)
  {
    const uint32_t sync = LTDC->CDSR & LTDC_CDSR_VSYNCS;
    if (previous == 0U && sync != 0U)
    {
      const uint32_t now = DWT->CYCCNT;
      if (edges++ == 1U)
      {
        return (now - start) / (SystemCoreClock / 1000000U);
      }
      start = now;
    }
    previous = sync;
  }
  return 0;
}

HAL_StatusTypeDef LCD_BringUp(LTDC_HandleTypeDef *ltdc, TIM_HandleTypeDef *backlight,
                              W25Q512 *flash)
{
  LTDC_LayerCfgTypeDef layer = {
    .WindowX1 = LCD_WIDTH,
    .WindowY1 = LCD_HEIGHT,
    .PixelFormat = LTDC_PIXEL_FORMAT_RGB565,
    .Alpha = 255,
    .BlendingFactor1 = LTDC_BLENDING_FACTOR1_CA,
    .BlendingFactor2 = LTDC_BLENDING_FACTOR2_CA,
    .FBStartAdress = (uint32_t)framebuffer,
    .ImageWidth = LCD_WIDTH,
    .ImageHeight = LCD_HEIGHT,
  };

  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  __HAL_LTDC_LAYER_DISABLE(ltdc, 0);
  __HAL_LTDC_LAYER_DISABLE(ltdc, 1);
  (void)HAL_LTDC_Reload(ltdc, LTDC_RELOAD_IMMEDIATE);

  if (draw_font_sample(flash) != HAL_OK)
  {
    /* Keep the display and serial recovery path available if a font is missing. */
    fill_color_bars();
  }
  __DSB();
  panel_init();
  if (HAL_LTDC_ConfigLayer(ltdc, &layer, 0) != HAL_OK)
  {
    return HAL_ERROR;
  }

  __HAL_TIM_SET_COMPARE(backlight, TIM_CHANNEL_2,
                        (__HAL_TIM_GET_AUTORELOAD(backlight) + 1U) / 2U);
  if (HAL_TIM_PWM_Start(backlight, TIM_CHANNEL_2) != HAL_OK)
  {
    return HAL_ERROR;
  }
  lcd_frame_period_us = measure_frame_period();
  return HAL_OK;
}
