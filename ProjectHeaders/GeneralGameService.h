/****************************************************************************

  Header file for the General Game Service
  (top-level Krabby Patty game flow)
  based on the Gen 2 Events and Services Framework

 ****************************************************************************/

#ifndef GeneralGameService_H
#define GeneralGameService_H

#include <stdint.h>
#include <stdbool.h>

#include "ES_Events.h"
#include "ES_Port.h"                // needed for definition of REENTRANT
// Public Function Prototypes

bool InitGameService(uint8_t Priority);
bool PostGameService(ES_Event_t ThisEvent);
ES_Event_t RunGameService(ES_Event_t ThisEvent);

#endif /* GeneralGameService_H */
