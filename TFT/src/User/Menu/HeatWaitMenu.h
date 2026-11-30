// Heating window (layout: tools/ui/screens/heating.json).
#ifndef _HEAT_WAIT_MENU_H_
#define _HEAT_WAIT_MENU_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>

bool heatWaitShouldShow(void);  // called from the Printing menu loop (PrintingMenu.c)
void menuHeatWait(void);

#ifdef __cplusplus
}
#endif

#endif
