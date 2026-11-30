// Heating window support: tracks the waits of Marlin (M190, M109, long G4, W: and heat soak). See HeatWait.h.
#include "HeatWait.h"
#include "includes.h"

#define HW_QUEUE_SIZE MAX_TX_SLOTS  // never more gcodes without "ok" than tx_slots

typedef struct
{
  uint8_t  kind;     // HEAT_WAIT_KIND
  uint32_t dwellMs;
} HW_ENTRY;

static HW_ENTRY hwQueue[HW_QUEUE_SIZE];
static uint8_t hwHead = 0;
static uint8_t hwCount = 0;
static bool hwOverflow = false;  // the queue lost track: ignore everything until it is empty
static uint32_t hwSinceMs = 0;
static uint16_t hwId = 0;
static bool hwHidden = false;
static char hwLastMsg[HEAT_WAIT_MSG_SIZE] = "";
static char hwDwellMsg[HEAT_WAIT_MSG_SIZE] = "";

// signals sent by Marlin (W: and "Heat soak for")
static uint32_t mwLastMs = 0;   // last W: received (0 = never)
static uint32_t mwSinceMs = 0;  // start of the current sequence of W:
static int32_t mwLeft = -1;     // last W: value (-1 = "W:?")
static bool mwSoak = false;     // this sequence of W: is a heat soak
static int32_t mwSoakTotal = 0;

static bool mwFresh(void)
{
  return (mwLastMs != 0 && OS_GetTimeMs() - mwLastMs < HEAT_WAIT_W_TIMEOUT_MS);
}

static void mwTouch(void)  // a signal arrived: if the previous sequence was over, start a new one
{
  if (!mwFresh())
  {
    mwSinceMs = OS_GetTimeMs();
    mwSoak = false;
  }

  mwLastMs = OS_GetTimeMs();

  if (mwLastMs == 0)
    mwLastMs = 1;
}

void heatWaitOnMarlinW(int32_t secs)
{
  mwTouch();
  mwLeft = secs;

  // W: can grow during the soak: when a heater leaves its range and comes back, Marlin restarts its timer. Follow
  // Marlin (a longer soak) instead of clamping to the time announced by "Heat soak for", which froze the countdown.
  if (mwSoak && secs > mwSoakTotal)
    mwSoakTotal = secs;
}

void heatWaitOnSoakStart(int32_t secs)
{
  mwTouch();
  mwSoak = true;
  mwSoakTotal = MAX(secs, 1);
  mwLeft = secs;
}

// numeric value of parameter 'letter' (e.g. 'S' in "M190 S75"); false if missing. Stops at a comment/checksum.
static bool hwParam(const char * cmd, char letter, long * value)
{
  for (const char * p = cmd; *p && *p != ';' && *p != '*' && *p != '\n'; p++)
  {
    if (*p == letter && (p[-1] == ' ' || p[-1] == '\t') && ((p[1] >= '0' && p[1] <= '9') || p[1] == '-' || p[1] == '.'))
    {
      *value = strtol(p + 1, NULL, 10);
      return true;
    }
  }

  return false;
}

static HEAT_WAIT_KIND hwClassify(const char * cmd, uint32_t * dwellMs)
{
  const char * p = cmd;
  char * end;
  long code, v;

  while (*p == ' ')
    p++;

  if (*p != 'M' && *p != 'G')
    return HEAT_WAIT_NONE;

  code = strtol(p + 1, &end, 10);

  if (end == p + 1 || *end == '.')
    return HEAT_WAIT_NONE;

  if (*p == 'M' && (code == 190 || code == 109))
  { // waits if S/R is greater than zero (or if neither is given: waits for the current target)
    bool hasS = hwParam(end, 'S', &v);

    if (hasS && v <= 0)
      return HEAT_WAIT_NONE;

    if (!hasS && hwParam(end, 'R', &v) && v <= 0)
      return HEAT_WAIT_NONE;

    return (code == 190) ? HEAT_WAIT_BED : HEAT_WAIT_NOZZLE;
  }

  if (*p == 'G' && code == 4)
  {
    uint32_t ms = 0;

    if (hwParam(end, 'S', &v) && v > 0)
      ms = (uint32_t)v * 1000;
    else if (hwParam(end, 'P', &v) && v > 0)
      ms = (uint32_t)v;

    if (ms >= HEAT_WAIT_MIN_DWELL_MS)
    {
      *dwellMs = ms;
      return HEAT_WAIT_DWELL;
    }
  }

  return HEAT_WAIT_NONE;
}

// the oldest gcode changed: if it is a wait, mark its start
static void hwHeadChanged(void)
{
  hwSinceMs = OS_GetTimeMs();

  if (hwCount > 0 && hwQueue[hwHead].kind != HEAT_WAIT_NONE)
    hwId++;
}

void heatWaitOnSent(const char * cmd)
{
  HW_ENTRY e = {HEAT_WAIT_NONE, 0};

  if (hwCount >= HW_QUEUE_SIZE)
  {
    hwOverflow = true;  // should not happen (tx_count <= tx_slots); disabled until the queue is empty
    return;
  }

  if (!hwOverflow && cmd != NULL && isPrintingFromTFT())
  {
    e.kind = hwClassify(cmd, &e.dwellMs);

    if (e.kind == HEAT_WAIT_DWELL)
      strncpy_no_pad(hwDwellMsg, hwLastMsg, sizeof(hwDwellMsg));  // the M117 sent before this G4
  }

  hwQueue[(hwHead + hwCount) % HW_QUEUE_SIZE] = e;
  hwCount++;

  if (hwCount == 1)
    hwHeadChanged();
}

void heatWaitOnAck(void)
{
  if (hwCount == 0)
    return;

  hwHead = (hwHead + 1) % HW_QUEUE_SIZE;
  hwCount--;

  if (hwCount == 0)
    hwOverflow = false;

  hwHeadChanged();
}

void heatWaitReset(void)
{
  hwHead = hwCount = 0;
  hwOverflow = false;
  hwSinceMs = OS_GetTimeMs();
}

void heatWaitOnM117(const char * msg)
{
  if (msg != NULL && isPrintingFromTFT())
    strncpy_no_pad(hwLastMsg, msg, sizeof(hwLastMsg));
}

void heatWaitNewPrint(void)
{
  hwHidden = false;
  hwLastMsg[0] = hwDwellMsg[0] = '\0';
}

void heatWaitGetState(HEAT_WAIT_STATE * state)
{
  bool marlinWaiting = mwFresh();

  state->kind = HEAT_WAIT_NONE;
  state->totalMs = state->leftMs = 0;
  state->sinceMs = hwSinceMs;
  state->id = hwId;
  state->msg = hwDwellMsg;

  if (!isPrinting())  // printing from the TFT media or from the onboard media
    return;

  // 1. G29 heat soak: the countdown comes from Marlin
  if (marlinWaiting && mwSoak && mwLeft >= 0)
  {
    state->kind = HEAT_WAIT_SOAK;
    state->sinceMs = mwSinceMs;
    state->totalMs = (uint32_t)mwSoakTotal * 1000;
    state->leftMs = (uint32_t)MIN(mwLeft, mwSoakTotal) * 1000;
    state->msg = "";  // the text (LABEL_HEAT_WAIT_SOAK) is built by the window, in the screen language
    return;
  }

  // 2. gcode Marlin is executing (TFT media only)
  if (hwCount != 0 && !hwOverflow && isPrintingFromTFT())
  {
    state->kind = hwQueue[hwHead].kind;

    if (state->kind == HEAT_WAIT_DWELL)
    {
      uint32_t elapsed = MIN(OS_GetTimeMs() - hwSinceMs, hwQueue[hwHead].dwellMs);

      state->totalMs = hwQueue[hwHead].dwellMs;
      state->leftMs = state->totalMs - elapsed;
    }
  }

  // 3. any other heating wait announced by Marlin with W:
  if (state->kind == HEAT_WAIT_NONE && marlinWaiting)
  {
    state->kind = HEAT_WAIT_HEAT;
    state->sinceMs = mwSinceMs;
  }
}

void heatWaitSetHidden(void)
{
  hwHidden = true;
}

bool heatWaitIsHidden(void)
{
  return hwHidden;
}
