// Heating window support: knows when Marlin is waiting for heaters (or for the bed to settle) during a print,
// for the heating window (Menu/HeatWaitMenu.c). It only observes: it never changes or sends any gcode.
//
// Two sources, the first one that applies wins:
//  1. Signals sent by Marlin itself (2.1.3), printing from the TFT media or from the onboard media:
//     - during any heating wait (M109, M190 and the G29 preheat) Marlin sends the temperature line every second
//       ending with " W:<s>" (or " W:?" while still heating up);
//     - for the G29 heat soak (PREHEAT_BEFORE_LEVELING + LEVELING_HEAT_SOAK_TIME) it sends "Heat soak for <N>s"
//       once and, from then on, W: is the time left of the soak.
//  2. Printing from the TFT media: the gcode Marlin is executing. With advanced_ok/tx_slots the TFT sends up to N
//     gcodes ahead and Marlin answers one "ok" per gcode, in order, when each one is done (the "ok" of M190/M109
//     only comes with the temperature reached; the one of G4 at the end of the dwell). A queue with one entry per
//     gcode sent and still without "ok" (the same count as infoHost.tx_count) tells which one: the oldest. Used
//     for long G4 dwells (no W: is sent) and as a fallback.
#ifndef _HEAT_WAIT_H_
#define _HEAT_WAIT_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

#define HEAT_WAIT_MIN_DWELL_MS  30000  // a shorter G4 does not open the window
#define HEAT_WAIT_MSG_SIZE      48     // text of the last M117 (e.g. "Settling the bed (9 min)")
#define HEAT_WAIT_W_TIMEOUT_MS  3000   // Marlin sends W: every second; no W: for 3 s = the wait is over

typedef enum
{
  HEAT_WAIT_NONE = 0,
  HEAT_WAIT_BED,     // M190 (TFT queue)
  HEAT_WAIT_NOZZLE,  // M109 (TFT queue)
  HEAT_WAIT_DWELL,   // G4 of HEAT_WAIT_MIN_DWELL_MS or more (TFT queue)
  HEAT_WAIT_HEAT,    // Marlin is sending W: (any heating wait)
  HEAT_WAIT_SOAK,    // G29 heat soak ("Heat soak for <N>s" + W:<s>)
} HEAT_WAIT_KIND;

typedef struct
{
  HEAT_WAIT_KIND kind;         // what Marlin is doing now
  uint32_t       sinceMs;      // since when (OS_GetTimeMs)
  uint32_t       totalMs;      // countdown duration (DWELL and SOAK; 0 otherwise)
  uint32_t       leftMs;       // time left (DWELL and SOAK)
  uint16_t       id;           // changes on every new wait of the TFT queue
  const char *   msg;          // DWELL: the M117 sent before the G4 ("" if none); SOAK: "" (language label)
} HEAT_WAIT_STATE;

void heatWaitOnSent(const char * cmd);  // Mainboard_CmdHandler.c: gcode sent to Marlin (tx_count++)
void heatWaitOnAck(void);               // Mainboard_FlowControl.c: "ok" received (tx_count--)
void heatWaitReset(void);               // InfoHost_Init (tx_count = 0)
void heatWaitOnM117(const char * msg);  // Mainboard_CmdHandler.c: M117 sent
void heatWaitOnMarlinW(int32_t secs);   // Mainboard_AckHandler.c: " W:<s>" in the temperature line (-1 = "W:?")
void heatWaitOnSoakStart(int32_t secs); // Mainboard_AckHandler.c: "Heat soak for <N>s"
void heatWaitNewPrint(void);            // Printing.c: a new print started
void heatWaitGetState(HEAT_WAIT_STATE * state);
void heatWaitSetHidden(void);           // "Hide" button: the window does not open again until the next print
bool heatWaitIsHidden(void);

#ifdef __cplusplus
}
#endif

#endif
