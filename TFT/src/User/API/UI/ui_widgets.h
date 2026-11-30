// Drawing primitives of the new UI: rounded rectangle, progress bar, icon with alpha and text in the built-in
// 8x16 sans serif font (ui_assets.c). The algorithms are the same as in the layout engine (tools/ui/engine.py),
// so the screen matches the layout preview pixel by pixel.
#ifndef _UI_WIDGETS_H_
#define _UI_WIDGETS_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>
#include "GUI.h"
#include "ui_assets.h"

typedef enum
{
  UI_ALIGN_LEFT = 0,
  UI_ALIGN_RIGHT,
  UI_ALIGN_CENTER,
} UI_ALIGN;

// filled rounded rectangle; rect with exclusive x1/y1 (as GUI_RECT)
void uiFillRoundRect(const GUI_RECT * rect, uint16_t radius, uint16_t color);
// rounded progress bar (radius = half the height): track + filled part (0..100)
void uiDrawBar(const GUI_RECT * rect, uint8_t percent, uint16_t fill, uint16_t track);
// icon with 4 coverage levels, blended between the color and the background
void uiDrawIcon(int16_t x, int16_t y, const UI_ICON * icon, uint16_t color, uint16_t bg);
// width in pixels of a UTF-8 text in the 8x16 font (fixed width)
uint16_t uiSansWidth(const char * str);
// UTF-8 text in the 8x16 font inside rect (exclusive x1/y1), aligned; the rest of rect is painted with bg (no
// flicker). A text wider than rect ends with "...". A character missing in the font is drawn as '?'.
void uiSansText(const GUI_RECT * rect, const char * str, UI_ALIGN align, bool bold, uint16_t color, uint16_t bg);

#ifdef __cplusplus
}
#endif

#endif
