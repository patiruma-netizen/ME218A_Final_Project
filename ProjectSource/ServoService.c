/****************************************************************************
 Module
   ServoService.c

 Description
   Only module that drives the four servo PWM channels (Timer2, 50 Hz,
   set up in HardwareInit.c). Other services post a target angle; this
   service converts it to a pulse width using each servo's calibration.
   Keeping one owner means each servo's calibration lives in one place.

     Servo                    Channel                   Event / source
     ------------------------ ------------------------- ------------------
     M1 Timer_Servo           TIMER_SERVO_CHANNEL (RB15) ES_SERVO_TIMER_SET
                                                         (game clock)
     M2 Temperature_Servo     TEMP_SERVO_CHANNEL (RB11)  ES_SERVO_CURRENT_TEMP_SET
                                                         (heat knob)
     M3 Temperature_Zone_Servo TEMP_ZONE_SERVO_CHANNEL   ES_SERVO_SETPOINT_SET
                               (RB10)                    (heat setpoint)
     M4 Dispense_Servo        DISPENSE_SERVO_CHANNEL(RA2) ES_DISPENSE_TREAT
                                                         (game, Result)

   Angles are in degrees (EventParam), 0-180; larger values are clamped.
   All servos go to 0 deg at init (positional servos hold their position
   while pulses continue, so no timers are needed except for dispensing).

 Dispense (claw pushes one gummy from the chute onto the slide)
   ES_DISPENSE_TREAT: move to DISPENSE_OPEN_ANGLE, start
   DISPENSE_SERVO_ACTUATION_TIMER, and return to DISPENSE_REST_ANGLE when
   it expires. A new request during a sweep restarts the hold.

 TODO
   - Calibrate SERVO_PW_0DEG / SERVO_PW_180DEG for each servo (the values
     below are a generic 0.5-2.5 ms guess). Swap a servo's two values if
     it sweeps the wrong way.
   - Confirm all four are positional (not continuous-rotation) servos.
   - Re-check DISPENSE_OPEN_ANGLE if the claw or chute is rebuilt.
****************************************************************************/
/*----------------------------- Include Files -----------------------------*/
// This module
#include "ServoService.h"

// Event & Services Framework
#include "ES_Configure.h"
#include "ES_Framework.h"
#include "dbprintf.h"
#include "DebugLog.h"

// PWM channel assignments
#include "HardwareInit.h"

// PWM library. Not on the include path, so use a relative path
// (same as HardwareInit.c)
#include "../PIC32_PWM_Lib/PWM_PIC32.h"

/*----------------------------- Module Defines ----------------------------*/
// Pulse widths are in PWM timer ticks. The PWM library runs Timer2 at
// PBClk/8 = 2.5 MHz, so 2500 ticks = 1 ms (servo frame = 50000 ticks).
// 0 deg: Timer_Servo hit its end stop (buzzing) below ~1350 ticks, so
// 1450 (0.58 ms) leaves a margin. The other servos use the same value
// until each is calibrated.
// TODO: calibrate each servo's 180 deg value (6250 = 2.5 ms is a guess).
#define TIMER_SERVO_PW_0DEG        1450 // 0.58 ms
#define TIMER_SERVO_PW_180DEG      6250 // 2.5 ms
#define TEMP_SERVO_PW_0DEG         1450
#define TEMP_SERVO_PW_180DEG       6250
#define TEMP_ZONE_SERVO_PW_0DEG    1450
#define TEMP_ZONE_SERVO_PW_180DEG  6250
#define DISPENSE_SERVO_PW_0DEG     1450
#define DISPENSE_SERVO_PW_180DEG   6250

// Dispenser claw: rest angle, push angle, and how long to hold the push
#define DISPENSE_REST_ANGLE           0
#define DISPENSE_OPEN_ANGLE          90
#define DISPENSE_HOLD_MS           1000

/*---------------------------- Module Functions ---------------------------*/
static void SetServoAngle(uint8_t Channel, uint16_t Angle);

/*---------------------------- Module Variables ---------------------------*/
// with the introduction of Gen2, we need a module level Priority variable
static uint8_t MyPriority;
static bool Dispensing = false;

/*------------------------------ Module Code ------------------------------*/
/****************************************************************************
 Function
     InitServoService

 Description
     Saves away the priority, puts every servo at its rest position (0 deg),
     and posts the initial ES_INIT event.
 Notes
     HW_InitAll() has already configured the PWM channels (at 0 duty, so
     the servos are limp until this runs).
****************************************************************************/
bool InitServoService(uint8_t Priority)
{
  ES_Event_t ThisEvent;

  MyPriority = Priority;
  Dispensing = false;

  SetServoAngle(TIMER_SERVO_CHANNEL, 0);
  SetServoAngle(TEMP_SERVO_CHANNEL, 0);
  SetServoAngle(TEMP_ZONE_SERVO_CHANNEL, 0);
  SetServoAngle(DISPENSE_SERVO_CHANNEL, DISPENSE_REST_ANGLE);

  ThisEvent.EventType = ES_INIT;
  return PostServoService(ThisEvent);
}

/****************************************************************************
 Function
     PostServoService
****************************************************************************/
bool PostServoService(ES_Event_t ThisEvent)
{
  return ES_PostToService(MyPriority, ThisEvent);
}

/****************************************************************************
 Function
    RunServoService

 Description
   Moves a servo for each ES_SERVO_*_SET event, and runs the dispense
   sweep (ES_DISPENSE_TREAT, then DISPENSE_SERVO_ACTUATION_TIMER).
****************************************************************************/
ES_Event_t RunServoService(ES_Event_t ThisEvent)
{
  ES_Event_t ReturnEvent;
  ReturnEvent.EventType = ES_NO_EVENT; // assume no errors

  switch (ThisEvent.EventType)
  {
    case ES_SERVO_TIMER_SET:
      SetServoAngle(TIMER_SERVO_CHANNEL, ThisEvent.EventParam);
      break;

    case ES_SERVO_CURRENT_TEMP_SET:
      SetServoAngle(TEMP_SERVO_CHANNEL, ThisEvent.EventParam);
      break;

    case ES_SERVO_SETPOINT_SET:
      SetServoAngle(TEMP_ZONE_SERVO_CHANNEL, ThisEvent.EventParam);
      break;

    case ES_DISPENSE_TREAT:
      // Claw pushes a gummy out, holds, then returns (on the timeout)
      SetServoAngle(DISPENSE_SERVO_CHANNEL, DISPENSE_OPEN_ANGLE);
      ES_Timer_InitTimer(DISPENSE_SERVO_ACTUATION_TIMER, DISPENSE_HOLD_MS);
      Dispensing = true;
      break;

    case ES_TIMEOUT:
      // No stale-timeout guard here: the only restart is a second
      // ES_DISPENSE_TREAT inside the 1 s hold, which the game cannot send
      // (Result lasts 20 s). Worst case the hold ends early.
      if ((ThisEvent.EventParam == DISPENSE_SERVO_ACTUATION_TIMER) && Dispensing)
      {
        SetServoAngle(DISPENSE_SERVO_CHANNEL, DISPENSE_REST_ANGLE);
        Dispensing = false;
      }
      break;

    default:
      break;
  }

  return ReturnEvent;
}

/***************************************************************************
 private functions
 ***************************************************************************/

// Angle (degrees, clamped to 0-180) -> pulse width on one servo channel,
// linear between that servo's 0 and 180 deg calibration points
static void SetServoAngle(uint8_t Channel, uint16_t Angle)
{
  int32_t PW0;
  int32_t PW180;

  switch (Channel)
  {
    case TIMER_SERVO_CHANNEL:
      PW0 = TIMER_SERVO_PW_0DEG;     PW180 = TIMER_SERVO_PW_180DEG;     break;
    case TEMP_SERVO_CHANNEL:
      PW0 = TEMP_SERVO_PW_0DEG;      PW180 = TEMP_SERVO_PW_180DEG;      break;
    case TEMP_ZONE_SERVO_CHANNEL:
      PW0 = TEMP_ZONE_SERVO_PW_0DEG; PW180 = TEMP_ZONE_SERVO_PW_180DEG; break;
    case DISPENSE_SERVO_CHANNEL:
      PW0 = DISPENSE_SERVO_PW_0DEG;  PW180 = DISPENSE_SERVO_PW_180DEG;  break;
    default:
      DB_printf("SetServoAngle: not a servo channel (%d)\r\n", Channel);
      return;
  }

  if (Angle > SERVO_MAX_ANGLE)
  {
    Angle = SERVO_MAX_ANGLE;
  }
  // SV<n> = OCn: 1 timer, 2 current temp, 3 setpoint, 4 dispense
  LOG("SV%d %u\r\n", Channel, Angle);

  // Signed, so a servo calibrated in reverse (PW180 < PW0) also works
  int32_t PulseWidth = PW0 + ((PW180 - PW0) * (int32_t)Angle) / SERVO_MAX_ANGLE;

  if (!PWMOperate_SetPulseWidthOnChannel((uint16_t)PulseWidth, Channel))
  {
    DB_printf("SetServoAngle: illegal pulse width on channel %d\r\n", Channel);
  }
}

/*------------------------------ End of file ------------------------------*/
