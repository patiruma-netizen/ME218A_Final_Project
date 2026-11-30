/****************************************************************************
 Module
     ES_Configure.h
 Description
     This file contains macro definitions that are edited by the user to
     adapt the Events and Services framework to a particular application.
 Notes

 History
 When           Who     What/Why
 -------------- ---     --------
 12/19/16 20:19  jec     removed EVENT_CHECK_HEADER definition. This goes with
                         the V2.3 move to a single wrapper for event checking
                         headers
  10/11/15 18:00 jec     added new event type ES_SHORT_TIMEOUT
  10/21/13 20:54 jec     lots of added entries to bring the number of timers
                         and services up to 16 each
 08/06/13 14:10 jec      removed PostKeyFunc stuff since we are moving that
                         functionality out of the framework and putting it
                         explicitly into the event checking functions
 01/15/12 10:03 jec      started coding
*****************************************************************************/

#ifndef ES_CONFIGURE_H
#define ES_CONFIGURE_H

/****************************************************************************/
// The maximum number of services sets an upper bound on the number of
// services that the framework will handle. Reasonable values are 8 and 16
// corresponding to an 8-bit(uint8_t) and 16-bit(uint16_t) Ready variable size
#define MAX_NUM_SERVICES 16

/****************************************************************************/
// This macro determines that nuber of services that are *actually* used in
// a particular application. It will vary in value from 1 to MAX_NUM_SERVICES
#define NUM_SERVICES 5

/****************************************************************************/
// These are the definitions for Service 0, the lowest priority service.
// Every Events and Services application must have a Service 0. Further
// services are added in numeric sequence (1,2,3,...) with increasing
// priorities
// the header file with the public function prototypes
#define SERV_0_HEADER "LEDService.h"
// the name of the Init function
#define SERV_0_INIT InitLEDService
// the name of the run function
#define SERV_0_RUN RunLEDService
// How big should this services Queue be?
#define SERV_0_QUEUE_SIZE 5

/****************************************************************************/
// The following sections are used to define the parameters for each of the
// services. You only need to fill out as many as the number of services
// defined by NUM_SERVICES
/****************************************************************************/
// These are the definitions for Service 1
#if NUM_SERVICES > 1
// the header file with the public function prototypes
#define SERV_1_HEADER "MessageService.h"
// the name of the Init function
#define SERV_1_INIT InitMessageService
// the name of the run function
#define SERV_1_RUN RunMessageService
// How big should this services Queue be?
#define SERV_1_QUEUE_SIZE 5 // MSG_TIMER, OVERRIDE_TIMER, GAME_OVERRIDE_TIMER can land together
#endif

/****************************************************************************/
// These are the definitions for Service 2
#if NUM_SERVICES > 2
// the header file with the public function prototypes
#define SERV_2_HEADER "GeneralGameService.h"
// the name of the Init function
#define SERV_2_INIT InitGameService
// the name of the run function
#define SERV_2_RUN RunGameService
// How big should this services Queue be?
// (sensor events + up to 3 timer timeouts can stack up)
#define SERV_2_QUEUE_SIZE 5
#endif

/****************************************************************************/
// These are the definitions for Service 3
#if NUM_SERVICES > 3
// the header file with the public function prototypes
#define SERV_3_HEADER "HeatService.h"
// the name of the Init function
#define SERV_3_INIT InitHeatService
// the name of the run function
#define SERV_3_RUN RunHeatService
// How big should this services Queue be?
#define SERV_3_QUEUE_SIZE 5
#endif

/****************************************************************************/
// These are the definitions for Service 4
#if NUM_SERVICES > 4
// the header file with the public function prototypes
#define SERV_4_HEADER "ServoService.h"
// the name of the Init function
#define SERV_4_INIT InitServoService
// the name of the run function
#define SERV_4_RUN RunServoService
// How big should this services Queue be?
#define SERV_4_QUEUE_SIZE 5
#endif

/****************************************************************************/
// These are the definitions for Service 5
#if NUM_SERVICES > 5
// the header file with the public function prototypes
#define SERV_5_HEADER "TestHarnessService5.h"
// the name of the Init function
#define SERV_5_INIT InitTestHarnessService5
// the name of the run function
#define SERV_5_RUN RunTestHarnessService5
// How big should this services Queue be?
#define SERV_5_QUEUE_SIZE 3
#endif

/****************************************************************************/
// These are the definitions for Service 6
#if NUM_SERVICES > 6
// the header file with the public function prototypes
#define SERV_6_HEADER "TestHarnessService6.h"
// the name of the Init function
#define SERV_6_INIT InitTestHarnessService6
// the name of the run function
#define SERV_6_RUN RunTestHarnessService6
// How big should this services Queue be?
#define SERV_6_QUEUE_SIZE 3
#endif

/****************************************************************************/
// These are the definitions for Service 7
#if NUM_SERVICES > 7
// the header file with the public function prototypes
#define SERV_7_HEADER "TestHarnessService7.h"
// the name of the Init function
#define SERV_7_INIT InitTestHarnessService7
// the name of the run function
#define SERV_7_RUN RunTestHarnessService7
// How big should this services Queue be?
#define SERV_7_QUEUE_SIZE 3
#endif

/****************************************************************************/
// These are the definitions for Service 8
#if NUM_SERVICES > 8
// the header file with the public function prototypes
#define SERV_8_HEADER "TestHarnessService8.h"
// the name of the Init function
#define SERV_8_INIT InitTestHarnessService8
// the name of the run function
#define SERV_8_RUN RunTestHarnessService8
// How big should this services Queue be?
#define SERV_8_QUEUE_SIZE 3
#endif

/****************************************************************************/
// These are the definitions for Service 9
#if NUM_SERVICES > 9
// the header file with the public function prototypes
#define SERV_9_HEADER "TestHarnessService9.h"
// the name of the Init function
#define SERV_9_INIT InitTestHarnessService9
// the name of the run function
#define SERV_9_RUN RunTestHarnessService9
// How big should this services Queue be?
#define SERV_9_QUEUE_SIZE 3
#endif

/****************************************************************************/
// These are the definitions for Service 10
#if NUM_SERVICES > 10
// the header file with the public function prototypes
#define SERV_10_HEADER "TestHarnessService10.h"
// the name of the Init function
#define SERV_10_INIT InitTestHarnessService10
// the name of the run function
#define SERV_10_RUN RunTestHarnessService10
// How big should this services Queue be?
#define SERV_10_QUEUE_SIZE 3
#endif

/****************************************************************************/
// These are the definitions for Service 11
#if NUM_SERVICES > 11
// the header file with the public function prototypes
#define SERV_11_HEADER "TestHarnessService11.h"
// the name of the Init function
#define SERV_11_INIT InitTestHarnessService11
// the name of the run function
#define SERV_11_RUN RunTestHarnessService11
// How big should this services Queue be?
#define SERV_11_QUEUE_SIZE 3
#endif

/****************************************************************************/
// These are the definitions for Service 12
#if NUM_SERVICES > 12
// the header file with the public function prototypes
#define SERV_12_HEADER "TestHarnessService12.h"
// the name of the Init function
#define SERV_12_INIT InitTestHarnessService12
// the name of the run function
#define SERV_12_RUN RunTestHarnessService12
// How big should this services Queue be?
#define SERV_12_QUEUE_SIZE 3
#endif

/****************************************************************************/
// These are the definitions for Service 13
#if NUM_SERVICES > 13
// the header file with the public function prototypes
#define SERV_13_HEADER "TestHarnessService13.h"
// the name of the Init function
#define SERV_13_INIT InitTestHarnessService13
// the name of the run function
#define SERV_13_RUN RunTestHarnessService13
// How big should this services Queue be?
#define SERV_13_QUEUE_SIZE 3
#endif

/****************************************************************************/
// These are the definitions for Service 14
#if NUM_SERVICES > 14
// the header file with the public function prototypes
#define SERV_14_HEADER "TestHarnessService14.h"
// the name of the Init function
#define SERV_14_INIT InitTestHarnessService14
// the name of the run function
#define SERV_14_RUN RunTestHarnessService14
// How big should this services Queue be?
#define SERV_14_QUEUE_SIZE 3
#endif

/****************************************************************************/
// These are the definitions for Service 15
#if NUM_SERVICES > 15
// the header file with the public function prototypes
#define SERV_15_HEADER "TestHarnessService15.h"
// the name of the Init function
#define SERV_15_INIT InitTestHarnessService15
// the name of the run function
#define SERV_15_RUN RunTestHarnessService15
// How big should this services Queue be?
#define SERV_15_QUEUE_SIZE 3
#endif

/****************************************************************************/
// Name/define the events of interest
// Universal events occupy the lowest entries, followed by user-defined events
typedef enum
{
  ES_NO_EVENT = 0,
  ES_ERROR,                 /* used to indicate an error from the service */
  ES_INIT,                  /* used to transition from initial pseudo-state */
  ES_TIMEOUT,               /* signals that the timer has expired
                               (EventParam = timer number) */
  /* User-defined events start here */

  /* Display (LEDService / MessageService) */
  ES_CHAR_ARRIVED,          /* EventParam = character to add to the display */
  ES_COLUMN_ARRIVED,        /* smooth scroll: EventParam = character (low byte)
                               | column 0-5 of it (high byte) */
  ES_DISPLAY_CHAR,          /* LEDService self-event: send the next row */
  ES_DISPLAY_DONE,          /* LEDService self-event: display update finished */
  ES_CLEAR_DISPLAY,         /* MessageService -> LEDService: blank the display */

  /* User interaction -> GeneralGameService (from event checkers) */
  ES_START_PRESS,           /* start button pressed */
  ES_PATTY_DETECTED,        /* patty break beam tripped */
  ES_SEASONING_DETECTED,    /* seasoning switch flipped */
  ES_CHEESE_DETECTED,       /* cheese sensor tripped */
  ES_VEGGIES_DETECTED,      /* veggies sensor tripped */
  ES_BUN_DETECTED,          /* bun sensor tripped */

  /* Game <-> heat service */
  ES_INCREMENT_STRIKE,      /* heat service -> game: add a strike */
  ES_HEAT_GAME_START,       /* game -> heat: game started (T01), heat checks
                               run with setpoint 0 ("heat must be off") */
  ES_HEAT_GAME_END,         /* game -> heat: Result or reset, heat checks stop
                               (heat service clears the display override) */
  ES_HEAT_DETECTION_ENABLE, /* game -> heat: cooking window starts (T03),
                               setpoint becomes the cooking setpoint */
  ES_HEAT_DETECTION_DISABLE, /* game -> heat: cooking window ends (T10),
                               setpoint back to 0 */
  ES_HEAT_KNOB_MOVED,       /* heat -> game: player turned the knob (user
                               interaction; EventParam = knob counts) */
  ES_HEAT_COOK_START,       /* game -> heat: cooking starts (T03); like
                               ENABLE (EventParam = setpoint) but runs the
                               cooking challenge: hit the zone, then free
                               play with a random target, no strikes */
  ES_HEAT_COOK_HIT,         /* heat -> game: knob reached the cooking zone,
                               free play started */
  ES_HEAT_ZONE_CHANGED,     /* heat -> game: knob moved into (EventParam 1)
                               or out of (0) the OK zone during a game */
  ES_HEAT_OFF_CONFIRMED,    /* heat -> game: setpoint is 0 and the knob has
                               read off for HEAT_OFF_CONFIRM_SAMPLES samples
                               (posted once per heat-off phase) */

  /* -> ServoService (EventParam = angle in degrees, 0-180) */
  ES_SERVO_TIMER_SET,       /* game clock -> Timer_Servo */
  ES_SERVO_SETPOINT_SET,    /* heat setpoint -> Temperature_Zone_Servo */
  ES_SERVO_CURRENT_TEMP_SET,/* heat knob -> Temperature_Servo */
  ES_DISPENSE_TREAT         /* game (Result) -> Dispense_Servo sweep, no param */
}ES_EventType_t;

/****************************************************************************/
// These are the definitions for the Distribution lists. Each definition
// should be a comma separated list of post functions to indicate which
// services are on that distribution list.
#define NUM_DIST_LISTS 0
#if NUM_DIST_LISTS > 0
#define DIST_LIST0 PostLEDService, PostLEDService
#endif
#if NUM_DIST_LISTS > 1
#define DIST_LIST1 PostMessageService, PostMessageService
#endif
#if NUM_DIST_LISTS > 2
#define DIST_LIST2 PostTemplateFSM
#endif
#if NUM_DIST_LISTS > 3
#define DIST_LIST3 PostTemplateFSM
#endif
#if NUM_DIST_LISTS > 4
#define DIST_LIST4 PostTemplateFSM
#endif
#if NUM_DIST_LISTS > 5
#define DIST_LIST5 PostTemplateFSM
#endif
#if NUM_DIST_LISTS > 6
#define DIST_LIST6 PostTemplateFSM
#endif
#if NUM_DIST_LISTS > 7
#define DIST_LIST7 PostTemplateFSM
#endif

/****************************************************************************/
// This is the list of event checking functions
// TODO: add Check4StartButton, Check4Patty, Check4Seasoning, Check4Cheese,
// Check4Veggies, Check4Bun here once they are written in EventCheckers.c
// Order matters only when two inputs change on the same pass: the first
// checker that reports an event ends the pass, the rest run on the next.
#define EVENT_CHECK_LIST Check4StartButton, Check4PattyToken, \
                         Check4SeasoningSwitch, Check4CheeseToken, \
                         Check4VeggiesToken, Check4BunToken, \
                         Check4Keystroke

/****************************************************************************/
// These are the definitions for the post functions to be executed when the
// corresponding timer expires. All 16 must be defined. If you are not using
// a timer, then you should use TIMER_UNUSED
// Unlike services, any combination of timers may be used and there is no
// priority in servicing them
#define TIMER_UNUSED ((pPostFunc)0)
// NOTE: ES_Timer_InitTimer() refuses (returns ES_Timer_ERR) to start a timer
// whose response function is TIMER_UNUSED, so set these before using a timer.
#define TIMER0_RESP_FUNC PostGameService   // INACTIVITY_TIMER
#define TIMER1_RESP_FUNC PostGameService   // GENERAL_TIMER
#define TIMER2_RESP_FUNC PostHeatService   // HEAT_POTENTIOMETER_TIMER
#define TIMER3_RESP_FUNC PostHeatService   // LOW_HEAT_TIMER
#define TIMER4_RESP_FUNC PostHeatService   // HIGH_HEAT_TIMER
#define TIMER5_RESP_FUNC PostMessageService // OVERRIDE_TIMER
#define TIMER6_RESP_FUNC PostGameService   // OVERALL_GAME_TIMER
#define TIMER7_RESP_FUNC PostGameService   // DISPENSE_DELAY_TIMER
#define TIMER8_RESP_FUNC PostMessageService // GAME_OVERRIDE_TIMER
#define TIMER9_RESP_FUNC TIMER_UNUSED
#define TIMER10_RESP_FUNC TIMER_UNUSED
#define TIMER11_RESP_FUNC TIMER_UNUSED
#define TIMER12_RESP_FUNC TIMER_UNUSED
#define TIMER13_RESP_FUNC PostServoService  // DISPENSE_SERVO_ACTUATION_TIMER
#define TIMER14_RESP_FUNC PostGameService  // BUZZER_ACTUATION_TIMER
#define TIMER15_RESP_FUNC PostMessageService // MSG_TIMER

/****************************************************************************/
// Give the timer numbers symbolc names to make it easier to move them
// to different timers if the need arises. Keep these definitions close to the
// definitions for the response functions to make it easier to check that
// the timer number matches where the timer event will be routed
// These symbolic names should be changed to be relevant to your application

#define INACTIVITY_TIMER 0 // 20 s with no user interaction -> game resets
#define GENERAL_TIMER 1 // for general game progression — patty, cooking, seasoning, cheese, veggies, buns, end-game timers 
#define HEAT_POTENTIOMETER_TIMER 2
#define LOW_HEAT_TIMER 3
#define HIGH_HEAT_TIMER 4
#define OVERRIDE_TIMER 5 // heat warning shown in place of the main message
#define OVERALL_GAME_TIMER 6 // 1 s tick counting overall game time (servo + 90 s limit)
// DEFINE ADDITIONAL TIMER SYMBOLIC NAMES HERE
#define DISPENSE_DELAY_TIMER 7 // Result: wait before dispensing the treat
#define GAME_OVERRIDE_TIMER 8 // non-heat warning (e.g. WRONG INGREDIENT) shown over everything
// Timers 8-12 are free. Positional servos hold their angle while the PWM
// keeps running, so only the dispense sweep needs a servo timer.
#define DISPENSE_SERVO_ACTUATION_TIMER 13
#define BUZZER_ACTUATION_TIMER 14
#define MSG_TIMER 15


#endif /* ES_CONFIGURE_H */
