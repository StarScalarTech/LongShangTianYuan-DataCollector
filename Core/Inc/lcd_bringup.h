#ifndef LCD_BRINGUP_H
#define LCD_BRINGUP_H

#include "main.h"
#include "w25q512.h"

HAL_StatusTypeDef LCD_BringUp(LTDC_HandleTypeDef *ltdc, TIM_HandleTypeDef *backlight,
                              W25Q512 *flash);

#endif
