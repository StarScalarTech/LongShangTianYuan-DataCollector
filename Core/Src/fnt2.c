#include "fnt2.h"

#include <string.h>

enum { HEADER_SIZE = 128, DESCRIPTOR_OFFSET = 64, MAX_GLYPH_BYTES = 512 };

static uint16_t read_le16(const uint8_t *p)
{
  return (uint16_t)((uint16_t)p[0] | (uint16_t)p[1] << 8);
}

static uint32_t read_le32(const uint8_t *p)
{
  return (uint32_t)read_le16(p) | ((uint32_t)read_le16(p + 2) << 16);
}

HAL_StatusTypeDef Fnt2_Open(Fnt2Font *font, W25Q512 *flash, uint32_t base, uint32_t bank_size)
{
  uint8_t header[HEADER_SIZE];
  if (base >= W25Q512_CAPACITY || bank_size > W25Q512_CAPACITY - base ||
      bank_size < sizeof header || W25Q512_Read(flash, base, header, sizeof header) != HAL_OK)
  {
    return HAL_ERROR;
  }

  const uint32_t size = read_le32(header + 8);
  const uint32_t header_bytes = read_le16(header + 6);
  const uint8_t *desc = header + DESCRIPTOR_OFFSET;
  if (memcmp(header, "FNT2", 4U) != 0 || read_le16(header + 4) != 1U ||
      read_le16(header + 16) != 1U || read_le16(header + 18) != 64U ||
      read_le32(header + 20) != DESCRIPTOR_OFFSET || desc[30] != 4U || desc[31] != 1U ||
      header_bytes < sizeof header || header_bytes > size || size > bank_size)
  {
    return HAL_ERROR;
  }

  const uint16_t width = read_le16(desc + 24);
  const uint16_t height = read_le16(desc + 26);
  const uint16_t row_bytes = read_le16(desc + 32);
  const uint16_t glyph_bytes = read_le16(desc + 34);
  const uint32_t count = read_le32(desc + 36);
  const uint32_t index = read_le32(desc + 40);
  const uint32_t bitmap = read_le32(desc + 44);

  if (width == 0U || height == 0U || row_bytes != (width + 1U) / 2U ||
      glyph_bytes != (uint32_t)row_bytes * height || glyph_bytes > MAX_GLYPH_BYTES ||
      count == 0U || index < header_bytes || index > bitmap || bitmap > size ||
      count > (bitmap - index) / 4U || count > (size - bitmap) / glyph_bytes)
  {
    return HAL_ERROR;
  }

  *font = (Fnt2Font){
    .flash = flash,
    .unicode_table = base + index,
    .bitmap_table = base + bitmap,
    .glyph_count = count,
    .fallback = read_le32(desc + 56),
    .width = width,
    .height = height,
    .row_bytes = row_bytes,
    .glyph_bytes = glyph_bytes,
  };
  return HAL_OK;
}

static uint32_t utf8_next(const char **text)
{
  const uint8_t *s = (const uint8_t *)*text;
  const uint8_t first = *s++;
  *text = (const char *)s;
  if (first < 0x80U)
  {
    return first;
  }

  uint32_t code;
  uint32_t minimum;
  unsigned count;
  if (first >= 0xC2U && first <= 0xDFU)
  {
    code = first & 0x1FU;
    minimum = 0x80U;
    count = 1;
  }
  else if (first >= 0xE0U && first <= 0xEFU)
  {
    code = first & 0x0FU;
    minimum = 0x800U;
    count = 2;
  }
  else if (first >= 0xF0U && first <= 0xF4U)
  {
    code = first & 7U;
    minimum = 0x10000U;
    count = 3;
  }
  else
  {
    return 0xFFFDU;
  }

  while (count-- != 0U)
  {
    if ((*s & 0xC0U) != 0x80U)
    {
      return 0xFFFDU;
    }
    code = (code << 6) | (*s++ & 0x3FU);
  }
  *text = (const char *)s;
  if (code < minimum || code > 0x10FFFFU || (code >= 0xD800U && code <= 0xDFFFU))
  {
    return 0xFFFDU;
  }
  return code;
}

static HAL_StatusTypeDef find_glyph(const Fnt2Font *font, uint32_t code, uint32_t *glyph)
{
  uint32_t lower = 0;
  uint32_t upper = font->glyph_count;
  while (lower < upper)
  {
    uint8_t word[4];
    const uint32_t mid = lower + (upper - lower) / 2U;
    if (W25Q512_Read(font->flash, font->unicode_table + mid * 4U, word, sizeof word) != HAL_OK)
    {
      return HAL_ERROR;
    }
    const uint32_t key = read_le32(word);
    if (key == code)
    {
      *glyph = mid;
      return HAL_OK;
    }
    if (key < code)
    {
      lower = mid + 1U;
    }
    else
    {
      upper = mid;
    }
  }
  *glyph = font->glyph_count;
  return HAL_OK;
}

static unsigned blend_component(unsigned fg, unsigned bg, unsigned coverage)
{
  return (fg * coverage + bg * (15U - coverage) + 7U) / 15U;
}

static uint16_t blend565(uint16_t fg, uint16_t bg, uint8_t coverage)
{
  const unsigned red = blend_component(fg >> 11, bg >> 11, coverage);
  const unsigned green = blend_component((fg >> 5) & 63U, (bg >> 5) & 63U, coverage);
  const unsigned blue = blend_component(fg & 31U, bg & 31U, coverage);
  return (uint16_t)((red << 11) | (green << 5) | blue);
}

static void draw_glyph(const Fnt2Font *font, const Fnt2Surface *surface, int x, int y,
                       uint16_t color, const uint8_t *glyph)
{
  for (int row = 0; row < font->height; ++row)
  {
    const int py = y + row;
    if (py < 0 || py >= surface->height)
    {
      continue;
    }
    for (int col = 0; col < font->width; ++col)
    {
      const int px = x + col;
      if (px < 0 || px >= surface->width)
      {
        continue;
      }
      const uint8_t packed = glyph[row * font->row_bytes + col / 2];
      const uint8_t coverage = (col & 1) == 0 ? packed >> 4 : packed & 15U;
      if (coverage != 0U)
      {
        uint16_t *pixel = &surface->pixels[(uint32_t)py * surface->width + (uint32_t)px];
        *pixel = blend565(color, *pixel, coverage);
      }
    }
  }
}

HAL_StatusTypeDef Fnt2_Draw(const Fnt2Font *font, const Fnt2Surface *surface,
                          int x, int y, uint16_t color, const char *text)
{
  uint8_t glyph[MAX_GLYPH_BYTES];
  while (*text != '\0' && x < surface->width)
  {
    uint32_t index;
    const uint32_t code = utf8_next(&text);
    if (find_glyph(font, code, &index) != HAL_OK)
    {
      return HAL_ERROR;
    }
    if (index == font->glyph_count && code != font->fallback &&
        find_glyph(font, font->fallback, &index) != HAL_OK)
    {
      return HAL_ERROR;
    }
    if (index == font->glyph_count ||
        W25Q512_Read(font->flash, font->bitmap_table + index * font->glyph_bytes,
                     glyph, font->glyph_bytes) != HAL_OK)
    {
      return HAL_ERROR;
    }
    draw_glyph(font, surface, x, y, color, glyph);
    x += font->width;
  }
  return HAL_OK;
}
