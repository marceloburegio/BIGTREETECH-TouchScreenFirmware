#define _GNU_SOURCE

#include "ui_draw.h"
#include "includes.h"
#include <stdio.h>
#include <malloc.h>

#if (THUMBNAIL_PARSER == PARSER_BASE64PNG)
  #include "pngle.h"
  #include "base64.h"
#endif

// thumbnail decoding hot path compiled for speed (the rest of the file stays -Os).
// All functions of the path need the same level, or GCC will not inline them into each other.
#define THUMB_FAST __attribute__((optimize("O2")))

#ifdef DEBUG_THUMB_TIMING  // diagnostic build only
  THUMB_TIMING thumbTiming;
  #define THUMB_TIME_START(t)        uint32_t t = OS_GetTimeMs()
  #define THUMB_TIME_ADD(field, t)   thumbTiming.field += OS_GetTimeMs() - (t)
#else
  #define THUMB_TIME_START(t)
  #define THUMB_TIME_ADD(field, t)
#endif

#define COLOR_BYTE_SIZE sizeof(uint16_t)  // RGB565 color byte is equal to uint16_t

#ifdef STM32_HAS_FSMC

// defined and implemented on lcd_dma.h / .c
void lcd_frame_display(uint16_t sx, uint16_t sy, uint16_t w, uint16_t h, uint32_t addr);

#else

void lcd_frame_display(uint16_t sx, uint16_t sy, uint16_t w, uint16_t h, uint32_t addr)
{
  uint16_t x, y;
  uint16_t color = 0;

  LCD_SetWindow(sx, sy, sx + w - 1, sy + h - 1);

  W25Qxx_SPI_CS_Set(0);
  W25Qxx_SPI_Read_Write_Byte(CMD_READ_DATA);
  W25Qxx_SPI_Read_Write_Byte((addr & 0xFF0000) >> 16);
  W25Qxx_SPI_Read_Write_Byte((addr & 0xFF00) >> 8);
  W25Qxx_SPI_Read_Write_Byte(addr & 0xFF);

  for (y = sy; y < sy + h; y++)
  {
    for (x = sx; x < sx + w; x++)
    {
      color = (W25Qxx_SPI_Read_Write_Byte(W25QXX_DUMMY_BYTE) << 8);
      color |= W25Qxx_SPI_Read_Write_Byte(W25QXX_DUMMY_BYTE);
      LCD_WR_16BITS_DATA(color);
    }
  }

  W25Qxx_SPI_CS_Set(1);
}

#endif

void lcd_buffer_display(uint16_t sx, uint16_t sy, uint16_t w, uint16_t h, uint16_t * buf, GUI_RECT * limit)
{
  uint16_t wl = w - limit->x1;
  uint16_t hl = h - limit->y1;
  uint16_t x;
  uint16_t y;

  LCD_SetWindow(sx + limit->x0, sy + limit->y0, sx + wl - 1, sy + hl - 1);

  for (y = limit->y0; y < hl; y++)
  {
    for (x = limit->x0; x < wl; x++)
    {
      LCD_WR_16BITS_DATA(buf[(y * w) + x]);
    }
  }
}

void getBMPsize(BMP_INFO * bmp)
{
  if (!bmp->address && bmp->index < ICON_NULL)
    bmp->address = ICON_ADDR(bmp->index);

  W25Qxx_ReadBuffer((uint8_t *) &bmp->width, bmp->address, COLOR_BYTE_SIZE);
  bmp->address += COLOR_BYTE_SIZE;
  W25Qxx_ReadBuffer((uint8_t *) &bmp->height, bmp->address, COLOR_BYTE_SIZE);
  bmp->address += COLOR_BYTE_SIZE;
}

static inline void bmpToBuffer(uint16_t * buf, GUI_POINT startPoint, GUI_POINT endPoint, BMP_INFO * iconInfo)
{
  uint16_t frameLines = (endPoint.y - startPoint.y);  // total lines in frame
  uint16_t blockLines = (endPoint.y >= iconInfo->height) ? (iconInfo->height - startPoint.y) : frameLines;  // total drawable lines

  uint16_t frameWidth = (endPoint.x - startPoint.x);  // total frame width
  uint16_t blockWidth = (endPoint.x >= iconInfo->width) ? (iconInfo->width - startPoint.x) : frameWidth;  // total drawable width
  uint16_t bgWidth = frameWidth - blockWidth;  // total empty width to be filled with bg color
  uint16_t color = 0;

  // move address to block starting point
  iconInfo->address += ((iconInfo->width * startPoint.y) + startPoint.x) * COLOR_BYTE_SIZE;

  for (uint16_t y = 0; y < blockLines; y++)
  {
    W25Qxx_SPI_CS_Set(0);
    W25Qxx_SPI_Read_Write_Byte(CMD_READ_DATA);
    W25Qxx_SPI_Read_Write_Byte((iconInfo->address & 0xFF0000) >> 16);
    W25Qxx_SPI_Read_Write_Byte((iconInfo->address & 0xFF00) >> 8);
    W25Qxx_SPI_Read_Write_Byte(iconInfo->address & 0xFF);

    for (uint8_t x = 0; x < blockWidth; x++)
    {
      color = (W25Qxx_SPI_Read_Write_Byte(W25QXX_DUMMY_BYTE) << 8);
      color |= W25Qxx_SPI_Read_Write_Byte(W25QXX_DUMMY_BYTE);
      buf[(y * frameWidth) + x] = color;
    }

    W25Qxx_SPI_CS_Set(1);

    if (bgWidth)
    {
      for (uint8_t x = blockWidth; x < frameWidth; x++)
      {
        buf[(y * frameWidth) + x] = infoSettings.bg_color;
      }
    }

    iconInfo->address += iconInfo->width * COLOR_BYTE_SIZE;
  }

  // fill empty frame lines with background color
  for (uint16_t i = (blockLines * frameWidth); i < (frameLines * frameWidth); i++)
  {
    buf[i] = infoSettings.bg_color;
  }
}

// draw an image from specific address on flash (sx & sy cordinates for top left of image, w width, h height, addr flash byte address)
void IMAGE_ReadDisplay(uint16_t sx, uint16_t sy, uint32_t address)
{
  BMP_INFO bmpInfo = {.index = ICON_NULL, .address = address};

  getBMPsize(&bmpInfo);
  lcd_frame_display(sx, sy, bmpInfo.width, bmpInfo.height, bmpInfo.address);
}

void LOGO_ReadDisplay(void)
{
  IMAGE_ReadDisplay(0, 0, LOGO_ADDR);
}

void ICON_ReadDisplay(uint16_t sx, uint16_t sy, uint8_t icon)
{
  IMAGE_ReadDisplay(sx, sy, ICON_ADDR(icon));
}

// load the selected area of bmp icon from flash to buffer
void ICON_ReadBuffer(uint16_t * buf, uint16_t x, uint16_t y, int16_t w, int16_t h, uint16_t icon)
{
  BMP_INFO iconInfo = {.index = icon, .address = 0};
  GUI_POINT startPoint = {.x = x, .y = y};
  GUI_POINT endPoint = {.x = x + w, .y = y + h};

  getBMPsize(&iconInfo);
  bmpToBuffer(buf, startPoint, endPoint, &iconInfo);
}

uint16_t ICON_ReadPixel(uint32_t address, uint16_t w, uint16_t h, int16_t x, int16_t y)
{
  // out of range calls
  if (x > w || y > h)
    return infoSettings.bg_color;

  address += ((w * y) + x) * COLOR_BYTE_SIZE;

  W25Qxx_SPI_CS_Set(0);
  W25Qxx_SPI_Read_Write_Byte(CMD_READ_DATA);
  W25Qxx_SPI_Read_Write_Byte((address & 0xFF0000) >> 16);
  W25Qxx_SPI_Read_Write_Byte((address & 0xFF00) >> 8);
  W25Qxx_SPI_Read_Write_Byte(address & 0xFF);

  uint16_t color;

  color = (W25Qxx_SPI_Read_Write_Byte(W25QXX_DUMMY_BYTE) << 8);
  color |= W25Qxx_SPI_Read_Write_Byte(W25QXX_DUMMY_BYTE);

  W25Qxx_SPI_CS_Set(1);

  return color;
}

static uint16_t modelFileReadHalfword(FIL * fp)
{
  uint8_t buf[4];
  uint8_t ascii[4];
  uint8_t * pd = ascii;
  UINT mybr;
  uint8_t rest = 4;

  while (rest > 0)
  {
    f_read(fp, buf, rest, &mybr);

    if (mybr != rest)
      return 0;

    // check buf for non-valid character i.e. not 0-9, a-f or A-F and skip
    for (uint8_t * ps = buf; ps < buf + rest; )
    {
      char c = *ps++;

      if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))
        *pd++ = c;
    }

    rest = (ascii + 4) - pd;
  }

  return string_2_uint32(ascii, 2);
}

#if (THUMBNAIL_PARSER == PARSER_RGB565) || (THUMBNAIL_PARSER == PARSER_BASE64PNG)

// define where to search for dedicated thumbnail comments at max (defaults to first 100kb)
#define BLOCKSIZE_THUMBNAIL_SEARCH (512)
#define MAX_THUMBNAIL_SEARCH_BLOCKS (100 * 2)

// search for the gcode thumbnail comment signature within the first BLOCKSIZE_THUMBNAIL_SEARCH * MAX_THUMBNAIL_SEARCH_BLOCKS bytes
//
// the search also stops at the first line that is not a comment or a blank line.
// Slicers write thumbnails in the header, before any G-code, so there is no need to scan up to
// 100 KB of G-code (for every file shown in the list) when the signature is not there.
// The check only applies when the search starts at the beginning of the file (header scan).
static bool modelFileFind(FIL * fp, char * find)
{
  char search_buf[BLOCKSIZE_THUMBNAIL_SEARCH];
  char * cFind = find;
  bool headerScan = (f_tell(fp) == 0);
  bool lineStart = headerScan;

  dbg_printf("Find: '%s' starting from %d\n", find, f_tell(fp));

  for (int block = 0; block < MAX_THUMBNAIL_SEARCH_BLOCKS; block++)
  {
    UINT len = 0;

    if (f_read(fp, search_buf, BLOCKSIZE_THUMBNAIL_SEARCH, &len) != FR_OK)
      return false;

    if (len == 0)
      return false;

    for (char * cSearch = search_buf; cSearch < search_buf + len; cSearch++)
    {
      if (headerScan)
      {
        const char c = *cSearch;

        if (lineStart && c != ';' && c != ' ' && c != '\t' && c != '\r' && c != '\n' &&
            (uint8_t) c < 0x80)  // (>= 0x80: UTF-8 BOM at the start of the file)
        {
          dbg_printf("End of header at %d\n", f_tell(fp) - (search_buf + len - cSearch));
          return false;  // first G-code line reached: no thumbnail in the header
        }

        lineStart = (c == '\n') || (lineStart && (c == ' ' || c == '\t' || c == '\r'));
      }

      if (*cSearch == *cFind)
        cFind++;
      else
        cFind = find;

      if (*cFind == 0)
      {
        // seek to the end of the found string
        f_lseek(fp, f_tell(fp) - (search_buf + len - cSearch) + 1);

        return true;
      }
    }
  }

  return false;
}

#endif

#if (THUMBNAIL_PARSER == PARSER_BASE64PNG)

// read an unsigned int value from a file
static inline uint32_t modelFileReadValue(FIL * fp)
{
  char current = 0;
  UINT br = 0;
  uint32_t value = 0;

  while (f_read(fp, &current, 1, &br) == FR_OK)
  {
    if (br == 0)
      return 0;

    if (current < '0' || current > '9')
      return value;

    value *= 10;
    value += current - '0';
  }

  return 0;
}

// also used for QOI thumbnails (PrusaSlicer "; thumbnail_QOI begin WxH LEN")
static inline uint32_t modelFileSeekToThumbnailBase64(FIL * fp, uint16_t width, uint16_t height, bool qoi)
{
  uint32_t len = 0;
  char buf[32];

  // find thumbnail begin marker for the right thumbnail resolution and read the base64 length
  if (qoi)
    snprintf(buf, sizeof(buf), "; thumbnail_QOI begin %hux%hu ", width, height);
  else
    snprintf(buf, sizeof(buf), "; thumbnail begin %hux%hu ", width, height);
  dbg_print("Start search\n");

  // seek to the beginning of the file as the file pointer was moved during the RGB565 thumbnail search
  f_lseek(fp, 0);

  if (!modelFileFind(fp, buf))
    return 0;

  dbg_printf("Found signature '%s' at %ld\n", buf, f_tell(fp));
  // get the base64 length of the encoded PNG thumbnail file
  len = modelFileReadValue(fp);
  dbg_printf("Base64 len=%d\n", len);

  if (len == 0)
    return 0;

  // seek to the start of the base64 block
  if (!modelFileFind(fp, ";"))
    return 0;

  return len;
}

static b64_decoder_t gcode_thumb_b64;

static THUMB_FAST uint16_t color_alpha_565(const uint8_t r0, const uint8_t g0, const uint8_t b0, const uint8_t r1, const uint8_t g1, const uint8_t b1, const uint8_t alpha)
{
  if (alpha == 255)  // opaque pixel (almost all of them): no blending, no divisions
    return ((r1 >> 3) << 11) | ((g1 >> 2) << 5) | (b1 >> 3);

  const uint8_t r = ((255 - alpha) * r0 + alpha * r1) / 255;
  const uint8_t g = ((255 - alpha) * g0 + alpha * g1) / 255;
  const uint8_t b = ((255 - alpha) * b0 + alpha * b1) / 255;

  return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
}

// The thumbnail is decoded one row at a time into thumbRow, and each complete row is sent to the LCD in a single
// window (it used to set one LCD window per pixel, so the icon was painted slowly, line by line). A buffer for the
// whole thumbnail would need ICON_WIDTH x ICON_HEIGHT x 2 bytes of RAM (18 KB on 480x320, 45 KB on 800x480), more
// than some TFTs with the PNG parser have left.
static uint16_t thumbRow[ICON_WIDTH];

typedef void (* THUMB_ROW_CALLBACK)(void * ctx, uint16_t y);  // thumbRow holds row y of the thumbnail

static void thumbRowToLcd(void * ctx, uint16_t y)
{
  const GUI_POINT * pos = (const GUI_POINT *) ctx;

  THUMB_TIME_START(tLcd);
  LCD_SetWindow(pos->x, pos->y + y, pos->x + ICON_WIDTH - 1, pos->y + y);

  for (uint16_t x = 0; x < ICON_WIDTH; x++)
  {
    LCD_WR_16BITS_DATA(thumbRow[x]);
  }

  THUMB_TIME_ADD(lcd, tLcd);
}

static inline THUMB_FAST void on_draw_png_pixel(pngle_t * pngle, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t rgba[4])
{
  const uint16_t color = color_alpha_565(0, 0, 0, rgba[0], rgba[1], rgba[2], rgba[3]);

  if (w == 1 && h == 1)  // non interlaced PNG: pixels come in row order
  {
    if (x < ICON_WIDTH)
      thumbRow[x] = color;

    if (x == ICON_WIDTH - 1 && y < ICON_HEIGHT)
      thumbRowToLcd(pngle_get_user_data(pngle), y);
  }
  else  // interlaced PNG (progressive blocks, rare in G-code thumbnails): draw each block
  {
    const GUI_POINT * pos = (const GUI_POINT *) pngle_get_user_data(pngle);

    if (x < ICON_WIDTH && y < ICON_HEIGHT)
      GUI_FillRectColor(pos->x + x, pos->y + y, pos->x + MIN(x + w, ICON_WIDTH), pos->y + MIN(y + h, ICON_HEIGHT), color);
  }
}

typedef struct
{
    uint16_t bnum;
    uint32_t addr;
    uint8_t buf[256];
} W25Qxx_DECODE;

static void on_decode_png_pixel(pngle_t * pngle, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t rgba[4])
{
  W25Qxx_DECODE * session = (W25Qxx_DECODE *) pngle_get_user_data(pngle);

  uint16_t color = color_alpha_565(0, 0, 0, rgba[0], rgba[1], rgba[2], rgba[3]);

  session->buf[session->bnum++] = (uint8_t) (color >> 8);
  session->buf[session->bnum++] = (uint8_t) (color & 0xFF);

  if (session->bnum == 256)
  {
    W25Qxx_WritePage(session->buf, session->addr, 256);
    session->addr += 256;
    session->bnum = 0;
  }
}

static inline void on_decode_png_pixel_done(pngle_t * pngle)
{
  W25Qxx_DECODE * session = (W25Qxx_DECODE *) pngle_get_user_data(pngle);
  W25Qxx_WritePage(session->buf, session->addr, session->bnum);
}

/**
 * Thumbnail is a Base64 encoded PNG file.
 * Gcode format:
 * ; thumbnail begin <WIDTH>x<HEIGHT> <BASE64_LEN>
 * <BASE64 encoded PNG>
 * ; thumbnail end
 */
static bool model_Process_Base64PNG(FIL * gcodeFile, void * user_data, pngle_draw_callback_t draw_callback,
                                    pngle_done_callback_t done_callback)
{
  uint32_t base64_len;
  char buf[256];

  dbg_printf("Finding BASE64PNG\n");

  // find thumbnail block with correct picture size
  THUMB_TIME_START(tSearch);
  base64_len = modelFileSeekToThumbnailBase64(gcodeFile, ICON_WIDTH, ICON_HEIGHT, false);
  THUMB_TIME_ADD(search, tSearch);

  if (base64_len == 0)
  {
    dbg_printf("thumbnail for w=%d,h=%d not found.\n", ICON_WIDTH, ICON_HEIGHT);

    return false;
  }

  THUMB_TIME_START(tDecode);

  // Base64 decode on the fly while reading the PNG
  b64_init(&gcode_thumb_b64, gcodeFile, base64_len);

  pngle_t * pngle = pngle_new();

  if (!pngle)
    goto pngle_new_failed;

  pngle_set_draw_callback(pngle, draw_callback);

  if (done_callback)
    pngle_set_done_callback(pngle, done_callback);

  pngle_set_user_data(pngle, user_data);

  int remain = 0;
  int len;

  while ((len = b64_read(&gcode_thumb_b64, buf, sizeof(buf) - remain)) > 0)
  {
    int fed = pngle_feed(pngle, buf, remain + len);

    if (fed < 0)
    {
      dbg_printf("pngle error: %s\n", pngle_error(pngle));

      goto pngle_failed;
    }

    remain = remain + len - fed;

    if (remain > 0)
      memmove(buf, buf + fed, remain);
  }

  pngle_destroy(pngle);
  THUMB_TIME_ADD(decode, tDecode);

  return true;

pngle_failed:
  pngle_destroy(pngle);

pngle_new_failed:
  return false;
}

static inline bool model_DirectDisplay_Base64PNG(GUI_POINT pos, FIL * gcodeFile)
{
  if (!model_Process_Base64PNG(gcodeFile, &pos, on_draw_png_pixel, NULL))
    return false;  // the caller shows the generic file icon (over any rows already drawn)

  #ifdef DEBUG_THUMB_TIMING
    thumbTiming.found++;
  #endif

  return true;
}

static inline bool model_DecodeToFlash_Base64PNG(FIL * gcodeFile, uint32_t addr)
{
  uint16_t w = ICON_WIDTH;
  uint16_t h = ICON_HEIGHT;

  W25Qxx_DECODE session = {0, addr, {}};

  memcpy(session.buf, (uint8_t *) &w, sizeof(uint16_t));
  session.bnum += sizeof(uint16_t);
  memcpy(session.buf + session.bnum, (uint8_t *) &h, sizeof(uint16_t));
  session.bnum += sizeof(uint16_t);

  return model_Process_Base64PNG(gcodeFile, &session, on_decode_png_pixel, on_decode_png_pixel_done);
}

/**
 * QOI thumbnail ("Quite OK Image", https://qoiformat.org, specification 1.0).
 * PrusaSlicer writes it with "thumbnails = 95x95/QOI":
 *   ; thumbnail_QOI begin <WIDTH>x<HEIGHT> <BASE64_LEN>
 *   ; <base64 encoded QOI>
 *   ; thumbnail_QOI end
 * Decoding is a single pass with a few operations per pixel (no inflate as in PNG): measured on the TFT,
 * a 95x95 PNG takes ~108 ms to decode, most of the time spent to show a thumbnail.
 */
typedef struct
{
  b64_decoder_t * b64;
  uint8_t buf[256];  // fewer b64_read calls
  int16_t len;
  int16_t pos;
} QOI_READER;

static inline THUMB_FAST int qoiReadByte(QOI_READER * r)
{
  if (r->pos >= r->len)
  {
    r->len = b64_read(r->b64, (char *) r->buf, sizeof(r->buf));
    r->pos = 0;

    if (r->len <= 0)
      return -1;
  }

  return r->buf[r->pos++];
}

// decode the QOI thumbnail of the right size row by row (RGB565, alpha blended over black); row_cb gets each row
static THUMB_FAST bool model_Decode_Base64QOI(FIL * gcodeFile, THUMB_ROW_CALLBACK row_cb, void * ctx)
{
  THUMB_TIME_START(tSearch);
  uint32_t base64_len = modelFileSeekToThumbnailBase64(gcodeFile, ICON_WIDTH, ICON_HEIGHT, true);
  THUMB_TIME_ADD(search, tSearch);

  if (base64_len == 0)
    return false;

  THUMB_TIME_START(tDecode);
  b64_init(&gcode_thumb_b64, gcodeFile, base64_len);

  QOI_READER r = {&gcode_thumb_b64, {0}, 0, 0};
  uint8_t header[14];

  for (uint8_t i = 0; i < sizeof(header); i++)
  {
    int c = qoiReadByte(&r);

    if (c < 0)
      return false;

    header[i] = (uint8_t) c;
  }

  const uint32_t width = ((uint32_t) header[4] << 24) | ((uint32_t) header[5] << 16) | ((uint32_t) header[6] << 8) | header[7];
  const uint32_t height = ((uint32_t) header[8] << 24) | ((uint32_t) header[9] << 16) | ((uint32_t) header[10] << 8) | header[11];

  if (memcmp(header, "qoif", 4) != 0 || width != ICON_WIDTH || height != ICON_HEIGHT)
    return false;

  uint8_t index[64][4];
  uint8_t px[4] = {0, 0, 0, 255};  // r, g, b, a
  uint8_t run = 0;
  uint16_t col = 0, row = 0;

  memset(index, 0, sizeof(index));

  for (uint32_t p = 0; p < ICON_WIDTH * ICON_HEIGHT; p++)
  {
    if (run > 0)
    {
      run--;
    }
    else
    {
      int b1 = qoiReadByte(&r);

      if (b1 < 0)
        return false;

      if (b1 == 0xFE)  // QOI_OP_RGB
      {
        for (uint8_t c = 0; c < 3; c++)
        {
          int v = qoiReadByte(&r);

          if (v < 0)
            return false;

          px[c] = (uint8_t) v;
        }
      }
      else if (b1 == 0xFF)  // QOI_OP_RGBA
      {
        for (uint8_t c = 0; c < 4; c++)
        {
          int v = qoiReadByte(&r);

          if (v < 0)
            return false;

          px[c] = (uint8_t) v;
        }
      }
      else if ((b1 & 0xC0) == 0x00)  // QOI_OP_INDEX
      {
        memcpy(px, index[b1], 4);
      }
      else if ((b1 & 0xC0) == 0x40)  // QOI_OP_DIFF
      {
        px[0] += ((b1 >> 4) & 0x03) - 2;
        px[1] += ((b1 >> 2) & 0x03) - 2;
        px[2] += (b1 & 0x03) - 2;
      }
      else if ((b1 & 0xC0) == 0x80)  // QOI_OP_LUMA
      {
        int b2 = qoiReadByte(&r);

        if (b2 < 0)
          return false;

        const int vg = (b1 & 0x3F) - 32;

        px[0] += vg - 8 + ((b2 >> 4) & 0x0F);
        px[1] += vg;
        px[2] += vg - 8 + (b2 & 0x0F);
      }
      else  // QOI_OP_RUN
      {
        run = b1 & 0x3F;
      }

      memcpy(index[(px[0] * 3 + px[1] * 5 + px[2] * 7 + px[3] * 11) % 64], px, 4);
    }

    thumbRow[col] = color_alpha_565(0, 0, 0, px[0], px[1], px[2], px[3]);

    if (++col == ICON_WIDTH)
    {
      if (row_cb != NULL)
        row_cb(ctx, row);

      col = 0;
      row++;
    }
  }

  THUMB_TIME_ADD(decode, tDecode);

  return true;
}

static inline bool model_DirectDisplay_Base64QOI(GUI_POINT pos, FIL * gcodeFile)
{
  if (!model_Decode_Base64QOI(gcodeFile, thumbRowToLcd, &pos))
    return false;

  #ifdef DEBUG_THUMB_TIMING
    thumbTiming.found++;
  #endif

  return true;
}

static void thumbRowToFlash(void * ctx, uint16_t y)
{
  W25Qxx_DECODE * session = (W25Qxx_DECODE *) ctx;

  (void) y;

  for (uint16_t x = 0; x < ICON_WIDTH; x++)
  {
    session->buf[session->bnum++] = (uint8_t) (thumbRow[x] >> 8);
    session->buf[session->bnum++] = (uint8_t) (thumbRow[x] & 0xFF);

    if (session->bnum == 256)
    {
      W25Qxx_WritePage(session->buf, session->addr, 256);
      session->addr += 256;
      session->bnum = 0;
    }
  }
}

// same flash layout as model_DecodeToFlash_Base64PNG(): width, height, then RGB565 pixels high byte first
static inline bool model_DecodeToFlash_Base64QOI(FIL * gcodeFile, uint32_t addr)
{
  uint16_t w = ICON_WIDTH;
  uint16_t h = ICON_HEIGHT;

  // first pass only validates: the SPI flash pages cannot be written twice without an erase, so a thumbnail that
  // fails half way must not be written (the PNG decoder that runs next writes to the same pages)
  if (!model_Decode_Base64QOI(gcodeFile, NULL, NULL))
    return false;

  W25Qxx_DECODE session = {0, addr, {}};

  memcpy(session.buf, (uint8_t *) &w, sizeof(uint16_t));
  session.bnum += sizeof(uint16_t);
  memcpy(session.buf + session.bnum, (uint8_t *) &h, sizeof(uint16_t));
  session.bnum += sizeof(uint16_t);

  if (!model_Decode_Base64QOI(gcodeFile, thumbRowToFlash, &session))  // the search seeks to the start of the file
    return false;

  W25Qxx_WritePage(session.buf, session.addr, session.bnum);

  return true;
}

#endif

#if (THUMBNAIL_PARSER == PARSER_BASE64PNG) || (THUMBNAIL_PARSER == PARSER_RGB565)

static inline bool modelFileSeekToThumbnailRGB565(FIL * fp, uint16_t width, uint16_t height)
{
  char buf[39];

  dbg_printf("Finding RGB565 by signature\n");

  // find thumbnail begin marker for the right thumbnail resolution and read the base64 length
  snprintf(buf, sizeof(buf), "; bigtree thumbnail begin %hux%hu", width, height);

  if (modelFileFind(fp, buf))
  {
    dbg_printf("Found signature '%s' at %ld\n", buf, f_tell(fp));

    // seek to the start of the RGB565 block
    if (modelFileFind(fp, ";"))
      return true;
  }

  dbg_printf("bigtree thumbnail for w=%d,h=%d not found.\n", ICON_WIDTH, ICON_HEIGHT);

  return false;
}

#endif

/**
 * Thumbnail is a raw RGB565 file encoded as hexstring.
 * Gcode format:
 * ; bigtreetech thumbnail begin <WIDTH>x<HEIGHT>
 * <WIDTHxHEIGHT 16-Bit RGB565 Data as Hexstring>
 * ; bigtreetech thumbnail end
 */
static inline bool model_DirectDisplay_Classic(GUI_POINT pos, FIL * gcodeFile)
{
  // try finding RGB565 thumbnail signature
  #if (THUMBNAIL_PARSER >= PARSER_RGB565)
    // move the file cursor to the signature location if found
    if (!modelFileSeekToThumbnailRGB565(gcodeFile, ICON_WIDTH, ICON_HEIGHT))
  #endif
  {
    dbg_printf("Finding RGB565 by predefined offset\n");

    // move the file cursor to the predefined location
    f_lseek(gcodeFile, MODEL_PREVIEW_OFFSET);

    // check whether the icon size matches
    if (modelFileReadHalfword(gcodeFile) != ICON_WIDTH || modelFileReadHalfword(gcodeFile) != ICON_HEIGHT)
    {
      dbg_printf("RGB565 not found\n");

      return false;
    }
  }

  LCD_SetWindow(pos.x, pos.y, pos.x + ICON_WIDTH - 1, pos.y + ICON_HEIGHT - 1);

  for (uint16_t i = 0; i < ICON_WIDTH * ICON_HEIGHT; i++)
  {
    LCD_WR_16BITS_DATA(modelFileReadHalfword(gcodeFile));
  }

  return true;
}

bool model_DirectDisplay(GUI_POINT pos, char * gcode)
{
  FIL gcodeFile;
  bool drawn = false;

  THUMB_TIME_START(tTotal);
  dbg_printf("Opening file: %s\n", gcode);

  if (f_open(&gcodeFile, gcode, FA_OPEN_EXISTING | FA_READ) != FR_OK)
    return false;

  THUMB_TIME_ADD(open, tTotal);

  // with the PNG parser, try QOI first (fastest to decode), then PNG (PrusaSlicer/Orca/Cura
  // write them in the first lines), then the BTT formats (RGB565 signature, then fixed offset)
  #if (THUMBNAIL_PARSER == PARSER_BASE64PNG)
    drawn = model_DirectDisplay_Base64QOI(pos, &gcodeFile);

    if (!drawn)
      drawn = model_DirectDisplay_Base64PNG(pos, &gcodeFile);  // both seek to the start of the file

    if (!drawn)
      f_lseek(&gcodeFile, 0);  // the PNG search moved the file pointer
  #endif

  if (!drawn)
    drawn = model_DirectDisplay_Classic(pos, &gcodeFile);

  f_close(&gcodeFile);  // the original never closed the file

  THUMB_TIME_ADD(total, tTotal);
  #ifdef DEBUG_THUMB_TIMING
    thumbTiming.count++;
  #endif

  return drawn;
}

static inline bool model_DecodeToFlash_Classic(FIL * gcodeFile, uint32_t addr)
{
  uint16_t bnum = 0;
  uint16_t w = ICON_WIDTH;
  uint16_t h = ICON_HEIGHT;
  uint8_t buf[256];

  // move the file cursor to the corresponding resolution area
  f_lseek(gcodeFile, MODEL_PREVIEW_OFFSET);

  // check whether the icon size matches
  if (modelFileReadHalfword(gcodeFile) != w || modelFileReadHalfword(gcodeFile) != h)
    return false;

  // move to next line
  f_lseek(gcodeFile, gcodeFile->fptr + 3);

  memcpy(buf, (uint8_t *) &w, sizeof(uint16_t));
  bnum += sizeof(uint16_t);
  memcpy(buf + bnum, (uint8_t *) &h, sizeof(uint16_t));
  bnum += sizeof(uint16_t);

  for (uint16_t y = 0; y < h; y++)
  {
    for (uint16_t x = 0; x < w; x++)
    {
      uint16_t color = modelFileReadHalfword(gcodeFile);

      buf[bnum++] = (uint8_t) (color >> 8);
      buf[bnum++] = (uint8_t) (color & 0xFF);

      if (bnum == 256)
      {
        W25Qxx_WritePage(buf, addr, 256);
        addr += 256;
        bnum = 0;
      }
    }

    // move to next line
    f_lseek(gcodeFile, gcodeFile->fptr + 3);
  }

  W25Qxx_WritePage(buf, addr, bnum);

  return true;
}

bool model_DecodeToFlash(char * gcode)
{
  FIL gcodeFile;

  if (f_open(&gcodeFile, gcode, FA_OPEN_EXISTING | FA_READ) != FR_OK)
    return false;

  uint32_t addr = ICON_ADDR(ICON_PREVIEW);

  for (uint16_t bnum = 0;
       bnum < (ICON_WIDTH * ICON_HEIGHT * 2 + W25QXX_SECTOR_SIZE - 1) / W25QXX_SECTOR_SIZE; bnum++)
  {
    W25Qxx_EraseSector(addr + bnum * W25QXX_SECTOR_SIZE);
  }

  if (model_DecodeToFlash_Classic(&gcodeFile, addr))
    return true;

  #if (THUMBNAIL_PARSER == PARSER_BASE64PNG)
    if (model_DecodeToFlash_Base64QOI(&gcodeFile, addr))
      return true;

    if (model_DecodeToFlash_Base64PNG(&gcodeFile, addr))
      return true;
  #endif

  return false;
}

void SMALLICON_ReadDisplay(uint16_t sx, uint16_t sy, uint8_t icon)
{
  lcd_frame_display(sx, sy, SMALLICON_WIDTH, SMALLICON_HEIGHT, SMALL_ICON_ADDR(icon));
}

void ICON_PressedDisplay(uint16_t sx, uint16_t sy, uint8_t icon)
{
  uint16_t mode = 0x0FF0;
  uint16_t x, y;
  uint16_t color = 0;
  BMP_INFO bmpInfo = {.index = icon, .address = 0};

  getBMPsize(&bmpInfo);

  LCD_SetWindow(sx, sy, sx + bmpInfo.width - 1, sy + bmpInfo.height - 1);

  W25Qxx_SPI_CS_Set(0);
  W25Qxx_SPI_Read_Write_Byte(CMD_READ_DATA);
  W25Qxx_SPI_Read_Write_Byte((bmpInfo.address & 0xFF0000) >> 16);
  W25Qxx_SPI_Read_Write_Byte((bmpInfo.address & 0xFF00) >> 8);
  W25Qxx_SPI_Read_Write_Byte(bmpInfo.address & 0xFF);

  for (y = sy; y < sy + bmpInfo.width; y++)
  {
    for (x = sx; x < sx + bmpInfo.height; x++)
    {
      color  = (W25Qxx_SPI_Read_Write_Byte(W25QXX_DUMMY_BYTE) << 8);
      color |= W25Qxx_SPI_Read_Write_Byte(W25QXX_DUMMY_BYTE);
      LCD_WR_16BITS_DATA(color & mode);
    }
  }

  W25Qxx_SPI_CS_Set(1);
}
