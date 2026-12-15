#ifndef FNT2_H
#define FNT2_H

#include "w25q512.h"

typedef struct
{
  W25Q512 *flash;
  uint32_t unicode_table;
  uint32_t bitmap_table;
  uint32_t glyph_count;
  uint32_t fallback;
  uint16_t width;
  uint16_t height;
  uint16_t row_bytes;
  uint16_t glyph_bytes;
} Fnt2Font;

typedef struct
{
  uint16_t *pixels;
  uint16_t width;
  uint16_t height;
} Fnt2Surface;

HAL_StatusTypeDef Fnt2_Open(Fnt2Font *font, W25Q512 *flash, uint32_t base, uint32_t bank_size);
HAL_StatusTypeDef Fnt2_Draw(const Fnt2Font *font, const Fnt2Surface *surface,
                          int x, int y, uint16_t color, const char *text);

#endif
