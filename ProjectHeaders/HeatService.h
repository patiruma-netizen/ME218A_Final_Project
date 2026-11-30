/****************************************************************************

  Header file for the Heat Service
  (heat-knob sampling, heat rules during a game, cooking challenge)
  based on the Gen 2 Events and Services Framework

 ****************************************************************************/

#ifndef HeatService_H
#define HeatService_H

#include <stdint.h>
#include <stdbool.h>

#include "ES_Events.h"
#include "ES_Port.h"                // needed for definition of REENTRANT

// Per-stage cooking setpoints, in knob counts (0-1023 -> 0-180 deg on the
// Setpoint dial). The game sends one with ES_HEAT_DETECTION_ENABLE
// (EventParam) at each stage change; ES_HEAT_DETECTION_DISABLE = 0 (off).
#define HEAT_SETPOINT_COOKING   739 // Cooking + Awaiting Seasoning, 130 deg
#define HEAT_SETPOINT_CHEESE    512 // Awaiting Cheese,                90 deg
#define HEAT_SETPOINT_VEGGIES   284 // Awaiting Veggies,               50 deg

// Public Function Prototypes

bool InitHeatService(uint8_t Priority);
bool PostHeatService(ES_Event_t ThisEvent);
ES_Event_t RunHeatService(ES_Event_t ThisEvent);

// True if the knob has read "off" (<= HEAT_OFF_BAND) for the last
// HEAT_OFF_CONFIRM_SAMPLES samples. Works with or without a game running
// (the game checks it when start is pressed).
bool HS_IsHeatOff(void);

// True if the knob is in the OK zone for the current setpoint (the heat
// state the strike logic uses). Later changes: ES_HEAT_ZONE_CHANGED.
bool HS_IsInZone(void);

#endif /* HeatService_H */
