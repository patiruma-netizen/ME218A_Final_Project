/****************************************************************************

  Header file for the Heat Service
  (heat-knob monitoring while the patty is cooking)
  based on the Gen 2 Events and Services Framework

 ****************************************************************************/

#ifndef HeatService_H
#define HeatService_H

#include <stdint.h>
#include <stdbool.h>

#include "ES_Events.h"
#include "ES_Port.h"                // needed for definition of REENTRANT
// Public Function Prototypes

bool InitHeatService(uint8_t Priority);
bool PostHeatService(ES_Event_t ThisEvent);
ES_Event_t RunHeatService(ES_Event_t ThisEvent);

#endif /* HeatService_H */
