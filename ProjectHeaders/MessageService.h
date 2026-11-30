/****************************************************************************

  Header file for the Message Service (what the display shows, scrolling)
  based on the Gen 2 Events and Services Framework

 ****************************************************************************/

#ifndef MessageService_H
#define MessageService_H

#include <stdint.h>
#include <stdbool.h>

#include "ES_Events.h"
#include "ES_Port.h"                // needed for definition of REENTRANT

// Longest main message MS_SetMessage keeps (longer ones are truncated)
#define MS_MAX_MSG_LEN 56 // longest today: the 50-char "no treat" result

// Public Function Prototypes

bool InitMessageService(uint8_t Priority);
bool PostMessageService(ES_Event_t ThisEvent);
ES_Event_t RunMessageService(ES_Event_t ThisEvent);

// Replace the scrolling main message (copied; clears the display if the
// text changed and no heat override is showing). See MessageService.c.
void MS_SetMessage(const char *pNewMsg);

// Show a heat warning in place of the main message for a while
// (OVERRIDE_TIMER). A repeat request restarts the timer.
void MS_RequestHeatOverride(const char *pHeatMsg);

// End the heat warning now and show the latest main message. No-op if no
// override is showing.
void MS_ClearHeatOverride(void);

// Show a non-heat warning (e.g. "WRONG INGREDIENT") over everything for a
// while (GAME_OVERRIDE_TIMER). The Heat Service cannot end it; a heat
// warning requested meanwhile is held and shown afterwards. A repeat
// request restarts the timer.
void MS_RequestGameOverride(const char *pGameMsg);

// End the game warning now (held heat warning, else the main message).
// No-op if no game override is showing.
void MS_ClearGameOverride(void);

#endif /* MessageService_H */

