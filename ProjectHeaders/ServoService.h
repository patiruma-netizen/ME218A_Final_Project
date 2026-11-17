/****************************************************************************

  Header file for the Servo Service
  (owns the four positional servos on OC1-OC4)
  based on the Gen 2 Events and Services Framework

  Other services move a servo by posting one of these events, with
  EventParam = target angle in degrees (0-180, clamped):
    ES_SERVO_TIMER_SET        -> Timer_Servo            (game clock)
    ES_SERVO_SETPOINT_SET     -> Temperature_Zone_Servo (heat setpoint)
    ES_SERVO_CURRENT_TEMP_SET -> Temperature_Servo      (knob reading)
  and ES_DISPENSE_TREAT (no param) runs one dispense sweep.

 ****************************************************************************/

#ifndef ServoService_H
#define ServoService_H

#include <stdint.h>
#include <stdbool.h>

#include "ES_Events.h"
#include "ES_Port.h"                // needed for definition of REENTRANT

#define SERVO_MAX_ANGLE 180 // degrees

// Public Function Prototypes

bool InitServoService(uint8_t Priority);
bool PostServoService(ES_Event_t ThisEvent);
ES_Event_t RunServoService(ES_Event_t ThisEvent);

#endif /* ServoService_H */
