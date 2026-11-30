// Drawing primitives of the new UI. See ui_widgets.h.
// Everything is drawn in whole lines (one LCD window per line or per glyph), without anti-aliasing, as in the
// layout engine.
#include "ui_widgets.h"
#include "includes.h"

// fonts and icons (ui_assets.bin) live in the SPI flash at UI_ASSETS_ADDR: header + payload
#define UI_PAYLOAD_ADDR (UI_ASSETS_ADDR + UI_ASSETS_HEADER_SIZE)

_Static_assert(UI_ASSETS_HEADER_SIZE + UI_ASSETS_SIZE <= UI_ASSETS_MAX_SIZE, "ui_assets.bin does not fit in UI_ASSETS_MAX_SIZE");
_Static_assert(UI_ASSETS_ADDR % W25QXX_SECTOR_SIZE == 0, "UI_ASSETS_ADDR must start on a sector");

static bool uiAssetsValid = false;

static uint32_t crc32Update(uint32_t crc, const uint8_t * buf, uint16_t len)  // same as zlib.crc32 (start with 0)
{
  crc = ~crc;

  while (len--)
  {
    crc ^= *buf++;

    for (uint8_t k = 0; k < 8; k++)
      crc = (crc >> 1) ^ (0xEDB88320UL & -(crc & 1));
  }

  return ~crc;
}

static bool uiHeaderOk(const uint32_t * header)  // magic, signature, size, version
{
  return header[0] == UI_ASSETS_MAGIC && header[1] == UI_ASSETS_SIGN && header[2] == UI_ASSETS_SIZE &&
         header[3] == UI_ASSETS_VERSION;
}

bool uiAssetsCheck(void)
{
  uint32_t header[UI_ASSETS_HEADER_SIZE / 4];
  uint8_t buf[64];
  uint32_t crc = 0;

  W25Qxx_ReadBuffer((uint8_t *) header, UI_ASSETS_ADDR, sizeof(header));
  uiAssetsValid = false;

  if (!uiHeaderOk(header))
    return false;

  for (uint32_t pos = 0; pos < UI_ASSETS_SIZE; pos += sizeof(buf))
  {
    uint16_t len = MIN(sizeof(buf), UI_ASSETS_SIZE - pos);

    W25Qxx_ReadBuffer(buf, UI_PAYLOAD_ADDR + pos, len);
    crc = crc32Update(crc, buf, len);
  }

  uiAssetsValid = (crc == UI_ASSETS_SIGN);

  return uiAssetsValid;
}

bool uiAssetsOk(void)
{
  return uiAssetsValid;
}

UI_ASSETS_UPDATE uiAssetsUpdate(const char * path)
{
  FIL fp;
  UINT rnum;
  uint32_t header[UI_ASSETS_HEADER_SIZE / 4];
  uint8_t buf[256];
  UI_ASSETS_UPDATE result = UI_ASSETS_FILE_MISMATCH;

  if (f_open(&fp, path, FA_OPEN_EXISTING | FA_READ) != FR_OK)
    return UI_ASSETS_NO_FILE;

  if (f_read(&fp, header, sizeof(header), &rnum) != FR_OK || rnum != sizeof(header) || !uiHeaderOk(header) ||
      f_size(&fp) != UI_ASSETS_HEADER_SIZE + UI_ASSETS_SIZE)
    goto done;  // a file of another firmware build: keep what is in the SPI flash

  if (uiAssetsCheck())
  {
    result = UI_ASSETS_UP_TO_DATE;  // same data already in the SPI flash: no write
    goto done;
  }

  for (uint32_t addr = UI_ASSETS_ADDR; addr < UI_ASSETS_ADDR + UI_ASSETS_HEADER_SIZE + UI_ASSETS_SIZE; addr += W25QXX_SECTOR_SIZE)
  {
    W25Qxx_EraseSector(addr);
  }

  // payload first, header last: an interrupted copy never looks valid
  for (uint32_t pos = 0; pos < UI_ASSETS_SIZE; pos += rnum)
  {
    if (f_read(&fp, buf, sizeof(buf), &rnum) != FR_OK || rnum == 0)
      break;

    W25Qxx_WriteBuffer(buf, UI_PAYLOAD_ADDR + pos, rnum);
  }

  W25Qxx_WriteBuffer((uint8_t *) header, UI_ASSETS_ADDR, sizeof(header));
  result = uiAssetsCheck() ? UI_ASSETS_UPDATED : UI_ASSETS_WRITE_FAILED;

done:
  f_close(&fp);

  return result;
}

static uint16_t isqrt16(uint32_t v)  // largest n with n * n <= v
{
  uint32_t n = 0;

  while ((n + 1) * (n + 1) <= v)
    n++;

  return n;
}

// Span [*a, *b] (inclusive) of line y inside the rounded rectangle (x0, y0)-(x1, y1) (inclusive).
// Same rule as fill_round_rect() in tools/ui/engine.py: 3 rectangles + 4 quarter circles with dx^2 + dy^2 <= r^2 + r.
static void roundRectSpan(int16_t y, int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t r, int16_t * a, int16_t * b)
{
  int16_t dy;

  if (y >= y0 + r && y <= y1 - r)
  {
    *a = x0;
    *b = x1;
    return;
  }

  dy = (y < y0 + r) ? (y0 + r - y) : (y - (y1 - r));

  int16_t dx = isqrt16((uint32_t)(r * r + r - dy * dy));

  *a = MAX(x0, x0 + r - dx);
  *b = MIN(x1, x1 - r + dx);
}

static int16_t clampRadius(int16_t r, int16_t x0, int16_t y0, int16_t x1, int16_t y1)
{
  r = MIN(r, (x1 - x0) / 2);
  r = MIN(r, (y1 - y0) / 2);

  return MAX(r, 0);
}

void uiFillRoundRect(const GUI_RECT * rect, uint16_t radius, uint16_t color)
{
  int16_t x0 = rect->x0, y0 = rect->y0, x1 = rect->x1 - 1, y1 = rect->y1 - 1;
  int16_t r = clampRadius(radius, x0, y0, x1, y1);
  int16_t a, b;

  if (x1 < x0 || y1 < y0)
    return;

  // middle part (all lines with the full width) in a single window
  if (y1 - r >= y0 + r)
    GUI_FillRectColor(x0, y0 + r, x1 + 1, y1 - r + 1, color);

  for (int16_t i = 0; i < r; i++)
  {
    roundRectSpan(y0 + i, x0, y0, x1, y1, r, &a, &b);
    GUI_FillRectColor(a, y0 + i, b + 1, y0 + i + 1, color);

    roundRectSpan(y1 - i, x0, y0, x1, y1, r, &a, &b);
    GUI_FillRectColor(a, y1 - i, b + 1, y1 - i + 1, color);
  }
}

void uiDrawBar(const GUI_RECT * rect, uint8_t percent, uint16_t fill, uint16_t track)
{
  int16_t x0 = rect->x0, y0 = rect->y0, x1 = rect->x1 - 1, y1 = rect->y1 - 1;
  int16_t w = rect->x1 - rect->x0;
  int16_t r = clampRadius((rect->y1 - rect->y0) / 2, x0, y0, x1, y1);
  int16_t fx1 = x0 - 1;  // last column of the filled part (x0 - 1 = empty)
  int16_t fr = r;
  int16_t ta, tb, fa, fb;

  if (percent > 100)
    percent = 100;

  if (percent > 0)
  {
    int16_t fw = MAX(2 * r, (w * percent + 50) / 100);

    fx1 = MIN(x1, x0 + fw - 1);
    fr = clampRadius(r, x0, y0, fx1, y1);
  }

  // line by line: the filled part over the track, each pixel painted only once (no flicker)
  for (int16_t y = y0; y <= y1; y++)
  {
    roundRectSpan(y, x0, y0, x1, y1, r, &ta, &tb);

    if (fx1 >= x0)
    {
      roundRectSpan(y, x0, y0, fx1, y1, fr, &fa, &fb);
      GUI_FillRectColor(fa, y, fb + 1, y + 1, fill);
      ta = MAX(ta, fb + 1);
    }

    if (tb >= ta)
      GUI_FillRectColor(ta, y, tb + 1, y + 1, track);
  }
}

static uint16_t blend565(uint16_t fg, uint16_t bg, uint8_t a, uint8_t amax)  // bg + (fg - bg) * a / amax
{
  int32_t r = (bg >> 11) & 0x1F, g = (bg >> 5) & 0x3F, b = bg & 0x1F;

  r += ((((fg >> 11) & 0x1F) - r) * a) / amax;
  g += ((((fg >> 5) & 0x3F) - g) * a) / amax;
  b += (((fg & 0x1F) - b) * a) / amax;

  return (uint16_t)((r << 11) | (g << 5) | b);
}

void uiDrawIcon(int16_t x, int16_t y, const UI_ICON * icon, uint16_t color, uint16_t bg)
{
  uint16_t shade[4] = {bg, blend565(color, bg, 1, 3), blend565(color, bg, 2, 3), color};
  uint16_t n = icon->width * icon->height;
  uint8_t buf[32] = {0};

  if (!uiAssetsValid)
  { // no ui_assets.bin: leave the place of the icon empty
    GUI_FillRectColor(x, y, x + icon->width, y + icon->height, bg);
    return;
  }

  LCD_SetWindow(x, y, x + icon->width - 1, y + icon->height - 1);

  for (uint16_t i = 0; i < n; i++)
  {
    if ((i >> 2) % sizeof(buf) == 0 && (i & 3) == 0)  // next 32 bytes (128 pixels) of the alpha
      W25Qxx_ReadBuffer(buf, UI_PAYLOAD_ADDR + icon->offset + (i >> 2), MIN(sizeof(buf), (n + 3) / 4 - (i >> 2)));

    uint8_t a = (buf[(i >> 2) % sizeof(buf)] >> (6 - 2 * (i & 3))) & 3;

    LCD_WR_16BITS_DATA(shade[a]);
  }
}

// glyph index: 0..SANS_ASCII_COUNT-1 = 0x20..0x7E, then the extra glyphs (normal font only)
#define SANS_GLYPH_END  -1

// next UTF-8 character -> glyph index (SANS_GLYPH_END = end). Advances *p.
static int16_t sansNextGlyph(const char ** p, bool bold)
{
  const uint8_t * s = (const uint8_t *)*p;
  uint32_t cp;

  if (*s == 0)
    return SANS_GLYPH_END;

  if (s[0] < 0x80)
  {
    cp = s[0];
    *p += 1;
  }
  else if ((s[0] & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80)
  {
    cp = ((s[0] & 0x1F) << 6) | (s[1] & 0x3F);
    *p += 2;
  }
  else
  { // 3 and 4 bytes (or broken UTF-8): skip the sequence and show '?'
    uint8_t len = ((s[0] & 0xF0) == 0xE0) ? 3 : ((s[0] & 0xF8) == 0xF0) ? 4 : 1;

    for (uint8_t i = 1; i < len && s[i] != 0; i++)
      *p += 1;

    *p += 1;
    cp = '?';
  }

  if (cp >= 0x20 && cp <= 0x7E)
    return cp - 0x20;

  for (uint8_t i = 0; i < SANS_EXTRA_COUNT; i++)
  {
    if (sansExtraCodes[i] == cp)  // the bold font has no extra glyphs: drawn with the ASCII fallback
      return bold ? (sansExtraBase[i] - 0x20) : (SANS_ASCII_COUNT + i);
  }

  return '?' - 0x20;
}

uint16_t uiSansWidth(const char * str)
{
  uint16_t n = 0;

  while (sansNextGlyph(&str, false) != SANS_GLYPH_END)
    n++;

  return n * SANS_WIDTH;
}

static void sansDrawGlyph(int16_t x, int16_t y, int16_t glyph, bool bold, uint16_t color, uint16_t bg)
{
  uint8_t g[SANS_GLYPH_BYTES];

  LCD_SetWindow(x, y, x + SANS_WIDTH - 1, y + SANS_HEIGHT - 1);

  if (!uiAssetsValid)
  { // no ui_assets.bin: plain ASCII 8x16 font of the SPI flash (row major, high bit = left pixel), no accents
    char ch = (glyph >= SANS_ASCII_COUNT) ? sansExtraBase[glyph - SANS_ASCII_COUNT] : (char)(glyph + 0x20);

    W25Qxx_ReadBuffer(g, _8X16_FONT_ADDR + (ch - 0x20) * SANS_GLYPH_BYTES, SANS_GLYPH_BYTES);

    for (uint8_t row = 0; row < SANS_HEIGHT; row++)
    {
      for (uint8_t col = 0; col < SANS_WIDTH; col++)
      {
        LCD_WR_16BITS_DATA((g[row] & (0x80 >> col)) ? color : bg);
      }
    }

    return;
  }

  W25Qxx_ReadBuffer(g, UI_PAYLOAD_ADDR + (bold ? SANS_BOLD_OFFSET : SANS_NORMAL_OFFSET) + glyph * SANS_GLYPH_BYTES,
                    SANS_GLYPH_BYTES);

  for (uint8_t row = 0; row < SANS_HEIGHT; row++)
  {
    uint16_t mask = 0x8000 >> row;

    for (uint8_t col = 0; col < SANS_WIDTH; col++)
    {
      uint16_t bits = (g[2 * col] << 8) | g[2 * col + 1];

      LCD_WR_16BITS_DATA((bits & mask) ? color : bg);
    }
  }
}

void uiSansText(const GUI_RECT * rect, const char * str, UI_ALIGN align, bool bold, uint16_t color, uint16_t bg)
{
  static const char dots[] = "...";
  int16_t maxChars = (rect->x1 - rect->x0) / SANS_WIDTH;
  int16_t count = uiSansWidth(str) / SANS_WIDTH;
  int16_t shown = count;
  bool ellipsis = false;
  int16_t x, y = rect->y0;
  int16_t g;
  const char * p = str;

  if (count > maxChars)
  {
    shown = MAX(maxChars - 3, 0);
    ellipsis = true;
    count = MIN(shown + 3, maxChars);
  }

  if (align == UI_ALIGN_RIGHT)
    x = rect->x1 - count * SANS_WIDTH;
  else if (align == UI_ALIGN_CENTER)
    x = rect->x0 + ((rect->x1 - rect->x0) - count * SANS_WIDTH) / 2;
  else
    x = rect->x0;

  if (x > rect->x0)
    GUI_FillRectColor(rect->x0, y, x, y + SANS_HEIGHT, bg);

  for (int16_t i = 0; i < shown && (g = sansNextGlyph(&p, bold)) != SANS_GLYPH_END; i++, x += SANS_WIDTH)
  {
    sansDrawGlyph(x, y, g, bold, color, bg);
  }

  if (ellipsis)
  {
    p = dots;

    for (int16_t i = shown; i < count && (g = sansNextGlyph(&p, bold)) != SANS_GLYPH_END; i++, x += SANS_WIDTH)
    {
      sansDrawGlyph(x, y, g, bold, color, bg);
    }
  }

  if (x < rect->x1)
    GUI_FillRectColor(x, y, rect->x1, y + SANS_HEIGHT, bg);
}
