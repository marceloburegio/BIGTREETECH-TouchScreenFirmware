// Heating window. Opens over the Printing menu while Marlin waits for heaters (M190/M109, the G29 preheat and heat
// soak) or runs a long G4 (see API/HeatWait.c), printing from the TFT media or from the onboard media.
// It only shows information: it never sends anything.
// Positions and colors: layout_heating.h (generated from tools/ui/screens/heating.json). Drawing: API/UI/ui_widgets.c.
#include "HeatWaitMenu.h"
#include "includes.h"
#include "layout_heating.h"

#define HW_SHOW_DELAY_MS    2000  // wait already running for 2 s (no flashing on an M109 with the nozzle already hot)
#define HW_CLOSE_DELAY_MS   3000  // between two waits (M190 -> M117 -> G4) the window stays open
#define HW_UPDATE_MS        250
// The estimate uses 30 s of history and is smoothed: with 10 s and whole degrees it jumped around (1m30s, 40s,
// 1m30s...), since one degree more or less changes the rate a lot and the PID heats in cycles.
#define HW_RATE_SAMPLES     30    // temperature samples, one per second, to estimate the time left
#define HW_RATE_MIN_SAMPLES 10    // estimate only with at least 10 s of history
#define HW_REACHED_RANGE    2     // within 2 degrees of the target = reached
#define HW_DEGREE           "\xC2\xB0"

enum
{
  HW_ROW_NOZZLE = 0,
  HW_ROW_BED,
  HW_ROW_COUNT
};

typedef struct
{
  int16_t start;                  // temperature when the current target was set (0% of the bar)
  int16_t startTarget;
  int16_t hist[HW_RATE_SAMPLES];  // history for the estimate
  uint8_t histCount;
  uint8_t histPos;
  int32_t eta;                    // smoothed estimate in seconds (-1 = none), updated every second
  // what is on screen (to redraw only what changed)
  int16_t shownCur;
  int16_t shownTgt;
  int8_t  shownPct;
  int16_t shownEta;               // -1 = nothing, -2 = "reached" icon, >= 0 seconds
} HW_ROW;

static const GUI_RECT hwBtnRect = LY_HEATING_BTN_HIDE_RECT;
static HW_ROW hwRow[HW_ROW_COUNT];
static uint32_t hwSampleTime = 0;
static bool hwForce = true;
static int32_t hwShownLeft = -1;  // seconds left shown on the countdown row (-1 = row hidden)

static uint8_t hwHeater(uint8_t row)
{
  return (row == HW_ROW_NOZZLE) ? heatGetCurrentHotend() : BED;
}

bool heatWaitShouldShow(void)
{
  HEAT_WAIT_STATE st;

  if (!isPrinting() || isPaused() || heatWaitIsHidden())  // TFT media or onboard media
    return false;

  heatWaitGetState(&st);

  return (st.kind != HEAT_WAIT_NONE && OS_GetTimeMs() - st.sinceMs >= HW_SHOW_DELAY_MS);
}

// Language label with a single "%s" or "%d" (spec). A hand edited language pack may bring another format: in that
// case the text built into the firmware (default_pack) is used. textSelect() returns a shared buffer, so the text is
// copied right away.
static void hwFormatLabel(char * buf, size_t size, uint16_t label, char spec, const char * s, long d)
{
  char fmt[64];
  const char * p;
  uint8_t count = 0;
  bool ok = true;

  strncpy_no_pad(fmt, textSelect(label), sizeof(fmt));

  for (p = fmt; (p = strchr(p, '%')) != NULL; p += 2)
  {
    count++;

    if (p[1] != spec)
    {
      ok = false;  // another format, "%%" or '%' at the end of the text
      break;
    }
  }

  if (!ok || count != 1)
    strncpy_no_pad(fmt, default_pack[label], sizeof(fmt));

  if (spec == 's')
    snprintf(buf, size, fmt, s);
  else
    snprintf(buf, size, fmt, d);
}

static void hwDrawButton(uint8_t position, uint8_t is_press)
{
  GUI_RECT label = {hwBtnRect.x0, hwBtnRect.y0 + ((hwBtnRect.y1 - hwBtnRect.y0) - SANS_HEIGHT) / 2, hwBtnRect.x1, 0};
  uint16_t fill = is_press ? LY_COLOR_TEXT_DIM : LY_COLOR_CARD_HI;  // pressed: light button

  (void)position;

  label.y1 = label.y0 + SANS_HEIGHT;
  uiFillRoundRect(&hwBtnRect, 10, fill);
  uiSansText(&label, textSelect(LABEL_HEAT_WAIT_HIDE), UI_ALIGN_CENTER, true, is_press ? LY_COLOR_CARD : LY_COLOR_TEXT, fill);
}

// Called to "redraw the title" of a full screen menu (curMenuRedrawHandle). While Marlin sends "busy: processing"
// every 2 s, the firmware draws the busy dot in the top right corner (drawBusySign, radius 3 at (LCD_WIDTH - 3, 3))
// and, 2 s later, calls this to erase it (loopBusySignClear). Redrawing the whole screen here made the window flash
// every 4 s. On a full screen menu nothing else is drawn on the title bar (reminders and toasts are skipped), so
// repainting the background of that corner is enough.
static void hwRepairTitleArea(void)
{
  GUI_FillRectColor(LCD_WIDTH - 7, 0, LCD_WIDTH, 7, LY_COLOR_BG);
}

static void hwDrawMenu(void)
{
  static const GUI_RECT window = LY_HEATING_WINDOW_RECT;
  static const GUI_RECT title = LY_HEATING_TITLE_RECT;
  static const GUI_RECT lblNozzle = LY_HEATING_LBL_NOZZLE_RECT;
  static const GUI_RECT lblBed = LY_HEATING_LBL_BED_RECT;
  static const GUI_RECT icTitle = LY_HEATING_ICON_TITLE_RECT;

  setMenu(MENU_TYPE_FULLSCREEN, NULL, 1, &hwBtnRect, hwDrawButton, &hwRepairTitleArea);

  GUI_Clear(LY_COLOR_BG);
  uiFillRoundRect(&window, 16, LY_COLOR_CARD);
  uiDrawIcon(icTitle.x0, icTitle.y0, &uiIconThermo, LY_COLOR_HOT, LY_COLOR_CARD);

  GUI_SetTextMode(GUI_TEXTMODE_NORMAL);
  GUI_SetColor(LY_COLOR_TEXT);
  GUI_SetBkColor(LY_COLOR_CARD);
  setFontSize(FONT_SIZE_NORMAL);
  // texts from the language system; the title uses the regular font (any language), clipped to the window
  GUI_SetRange(title.x0, title.y0, window.x1 - 20, title.y1);
  GUI_DispString(title.x0, title.y0, (const uint8_t *)textSelect(LABEL_HEAT_WAIT_TITLE));
  GUI_CancelRange();
  GUI_RestoreColorDefault();

  uiSansText(&lblNozzle, textSelect(LABEL_NOZZLE), UI_ALIGN_LEFT, false, LY_COLOR_TEXT_DIM, LY_COLOR_CARD);
  uiSansText(&lblBed, textSelect(LABEL_BED), UI_ALIGN_LEFT, false, LY_COLOR_TEXT_DIM, LY_COLOR_CARD);
  hwDrawButton(0, 0);

  hwForce = true;  // the dynamic parts are drawn by the next update
}

// seconds left at the rate of the last HW_RATE_SAMPLES seconds (-1 = no estimate)
static int32_t hwEstimate(HW_ROW * r, int16_t cur, int16_t tgt)
{
  uint8_t n = r->histCount;
  int16_t oldest, diff;
  int32_t eta;

  if (n < HW_RATE_MIN_SAMPLES || tgt <= cur)
    return -1;

  oldest = r->hist[(r->histPos + HW_RATE_SAMPLES - n) % HW_RATE_SAMPLES];
  diff = cur - oldest;

  if (diff <= 0)
    return -1;

  eta = (int32_t)(tgt - cur) * (n - 1) / diff;  // n samples = n - 1 seconds

  return (eta > 99 * 60) ? -1 : eta;
}

// Smoothing (1/4 of the new estimate every second, minus the second that passed) and rounding for display:
// 5 s steps below 1 min, 10 s steps above. Returns -1 if there is no estimate.
static int32_t hwSmoothEta(HW_ROW * r, int32_t raw)
{
  if (raw < 0)
    r->eta = -1;
  else if (r->eta < 0)
    r->eta = raw;
  else
    r->eta = (MAX(r->eta - 1, 0) * 3 + raw) / 4;

  return r->eta;
}

static int16_t hwRoundEta(int32_t eta)
{
  if (eta < 0)
    return -1;

  if (eta < 60)
    return (int16_t)(MAX((eta + 2) / 5, 1) * 5);

  return (int16_t)MIN(((eta + 5) / 10) * 10, 99 * 60);
}

static void hwDrawRow(uint8_t row)
{
  static const GUI_RECT valRect[HW_ROW_COUNT] = {LY_HEATING_NOZZLE_VAL_RECT, LY_HEATING_BED_VAL_RECT};
  static const GUI_RECT etaRect[HW_ROW_COUNT] = {LY_HEATING_NOZZLE_ETA_RECT, LY_HEATING_NOZZLE_ETA_RECT};
  static const GUI_RECT barRect[HW_ROW_COUNT] = {LY_HEATING_NOZZLE_BAR_RECT, LY_HEATING_BED_BAR_RECT};
  static const GUI_RECT icRect[HW_ROW_COUNT] = {LY_HEATING_ICON_NOZZLE_RECT, LY_HEATING_ICON_BED_RECT};
  static const GUI_RECT okRect = LY_HEATING_ICON_BED_OK_RECT;
  static const GUI_RECT bedVal = LY_HEATING_BED_VAL_RECT;
  HW_ROW * r = &hwRow[row];
  uint8_t heater = hwHeater(row);
  int16_t cur = heatGetCurrentTemp(heater);
  int16_t tgt = heatGetTargetTemp(heater);
  int16_t dy = valRect[row].y0 - bedVal.y0;  // offset of this row from the bed row (where the "reached" icon is placed)
  bool reached = (tgt > 0 && cur >= tgt - HW_REACHED_RANGE);
  int8_t pct;
  int16_t eta;
  uint16_t color;
  char buf[24];

  if (tgt != r->startTarget)  // new target: the bar starts again from the current temperature
  {
    r->startTarget = tgt;
    r->start = cur;
  }

  if (tgt <= 0)
    pct = 0;
  else if (reached)
    pct = 100;
  else if (tgt - r->start > 0)
    pct = MAX(0, MIN(99, (int32_t)(cur - r->start) * 100 / (tgt - r->start)));
  else
    pct = 0;

  eta = reached ? -2 : hwRoundEta(r->eta);  // smoothed estimate (hwSample)
  color = reached ? LY_COLOR_ACCENT : LY_COLOR_HOT;

  if (hwForce || (r->shownPct == 100) != reached)
    uiDrawIcon(icRect[row].x0, icRect[row].y0, (row == HW_ROW_NOZZLE) ? &uiIconNozzle : &uiIconBed, color, LY_COLOR_CARD);

  if (hwForce || cur != r->shownCur || tgt != r->shownTgt)
  {
    if (tgt > 0)
      sprintf(buf, "%d / %d" HW_DEGREE, cur, tgt);
    else
      sprintf(buf, "%d" HW_DEGREE, cur);

    uiSansText(&valRect[row], buf, UI_ALIGN_LEFT, false, LY_COLOR_TEXT, LY_COLOR_CARD);
  }

  if (hwForce || eta != r->shownEta)
  {
    GUI_RECT area = {etaRect[row].x0, okRect.y0 + dy, etaRect[row].x1, okRect.y1 + dy};
    GUI_RECT text = {etaRect[row].x0, valRect[row].y0, etaRect[row].x1, valRect[row].y0 + SANS_HEIGHT};

    GUI_FillRectColor(area.x0, area.y0, area.x1, area.y1, LY_COLOR_CARD);

    if (eta == -2)
    {
      uiDrawIcon(okRect.x0, okRect.y0 + dy, &uiIconCheck, LY_COLOR_ACCENT, LY_COLOR_CARD);
    }
    else if (eta >= 0)
    {
      if (eta < 60)
        sprintf(buf, "~%ds", eta);
      else
        sprintf(buf, "~%dm%02ds", eta / 60, eta % 60);

      uiSansText(&text, buf, UI_ALIGN_RIGHT, false, LY_COLOR_TEXT_DIM, LY_COLOR_CARD);
    }
  }

  if (hwForce || pct != r->shownPct || (r->shownPct == 100) != reached)
    uiDrawBar(&barRect[row], pct, color, LY_COLOR_TRACK);

  r->shownCur = cur;
  r->shownTgt = tgt;
  r->shownPct = pct;
  r->shownEta = eta;
}

static void hwDrawDwell(const HEAT_WAIT_STATE * st)
{
  static const GUI_RECT icRect = LY_HEATING_ICON_WAIT_RECT;
  static const GUI_RECT msgRect = LY_HEATING_WAIT_MSG_RECT;
  static const GUI_RECT leftRect = LY_HEATING_WAIT_LEFT_RECT;
  static const GUI_RECT barRect = LY_HEATING_WAIT_BAR_RECT;
  static uint8_t shownKind = HEAT_WAIT_NONE;  // the text differs between G4 (M117) and heat soak
  int32_t left = -1;
  uint32_t elapsed = 0;
  char buf[24];

  // G4 (counted by the TFT) or G29 heat soak (time left sent by Marlin in W:)
  if ((st->kind == HEAT_WAIT_DWELL || st->kind == HEAT_WAIT_SOAK) && st->totalMs > 0)
  {
    elapsed = st->totalMs - MIN(st->leftMs, st->totalMs);
    left = (st->leftMs + 999) / 1000;
  }

  if (left >= 0 && st->kind != shownKind)
    hwShownLeft = -1;  // another countdown: redraw icon and text

  if (!hwForce && left == hwShownLeft)
    return;

  shownKind = (left >= 0) ? st->kind : HEAT_WAIT_NONE;

  if (left < 0)
  { // no countdown: the row is cleared
    GUI_FillRectColor(icRect.x0, icRect.y0, barRect.x1, barRect.y1, LY_COLOR_CARD);
  }
  else
  {
    if (hwForce || hwShownLeft < 0)
    {
      uiDrawIcon(icRect.x0, icRect.y0, &uiIconClock, LY_COLOR_WARN, LY_COLOR_CARD);
      char msg[HEAT_WAIT_MSG_SIZE + 16];

      if (st->kind == HEAT_WAIT_SOAK)  // "Settling the bed (9 min)" in the screen language
        hwFormatLabel(msg, sizeof(msg), LABEL_HEAT_WAIT_SOAK, 'd', NULL, (long)((st->totalMs / 1000 + 59) / 60));
      else if (st->msg[0] != '\0')    // G4: the text of the M117 sent before it
        strncpy_no_pad(msg, st->msg, sizeof(msg));
      else
        strncpy_no_pad(msg, textSelect(LABEL_HEAT_WAIT_DWELL), sizeof(msg));

      uiSansText(&msgRect, msg, UI_ALIGN_LEFT, false, LY_COLOR_TEXT_DIM, LY_COLOR_CARD);
    }

    char clock[12];

    sprintf(clock, "%ld:%02ld", (long)(left / 60), (long)(left % 60));
    hwFormatLabel(buf, sizeof(buf), LABEL_HEAT_WAIT_LEFT, 's', clock, 0);  // e.g. "6:12 left"
    uiSansText(&leftRect, buf, UI_ALIGN_RIGHT, false, LY_COLOR_TEXT, LY_COLOR_CARD);
    uiDrawBar(&barRect, (uint8_t)(elapsed * 100 / st->totalMs), LY_COLOR_WARN, LY_COLOR_TRACK);
  }

  hwShownLeft = left;
}

static void hwSample(void)
{
  if (OS_GetTimeMs() - hwSampleTime < 1000)
    return;

  hwSampleTime = OS_GetTimeMs();

  for (uint8_t row = 0; row < HW_ROW_COUNT; row++)
  {
    HW_ROW * r = &hwRow[row];

    int16_t cur = heatGetCurrentTemp(hwHeater(row));

    r->hist[r->histPos] = cur;
    r->histPos = (r->histPos + 1) % HW_RATE_SAMPLES;

    if (r->histCount < HW_RATE_SAMPLES)
      r->histCount++;

    hwSmoothEta(r, hwEstimate(r, cur, heatGetTargetTemp(hwHeater(row))));
  }
}

void menuHeatWait(void)
{
  HEAT_WAIT_STATE st;
  uint32_t lastUpdate = 0;
  uint32_t noneSince = 0;

  // the history restarts only if the window was closed (coming back from a popup keeps the estimate)
  if (hwSampleTime == 0 || OS_GetTimeMs() - hwSampleTime > 5000)
  {
    for (uint8_t row = 0; row < HW_ROW_COUNT; row++)
    {
      hwRow[row].histCount = hwRow[row].histPos = 0;
      hwRow[row].eta = -1;
    }

    hwSampleTime = 0;
  }

  hwDrawMenu();

  while (MENU_IS(menuHeatWait))
  {
    if (menuKeyGetValue() == 0)  // Hide
    {
      heatWaitSetHidden();
      CLOSE_MENU();
      break;
    }

    heatWaitGetState(&st);

    if (!isPrinting() || isPaused())  // TFT media or onboard media
    {
      CLOSE_MENU();
      break;
    }

    if (st.kind == HEAT_WAIT_NONE)
    {
      if (noneSince == 0)
        noneSince = OS_GetTimeMs();
      else if (OS_GetTimeMs() - noneSince >= HW_CLOSE_DELAY_MS)
      {
        CLOSE_MENU();
        break;
      }
    }
    else
    {
      noneSince = 0;
    }

    hwSample();

    if (hwForce || OS_GetTimeMs() - lastUpdate >= HW_UPDATE_MS)
    {
      lastUpdate = OS_GetTimeMs();

      hwDrawRow(HW_ROW_NOZZLE);
      hwDrawRow(HW_ROW_BED);
      hwDrawDwell(&st);
      hwForce = false;
    }

    loopProcess();
  }
}
