/****************************************************************************
 Module
   EventCheckers.c

 Revision
   2.0.0

 Description
   Event checkers for the game inputs. Each one reads one pin, debounces
   it, and posts one event to the General Game Service on the edge that
   means "it happened":

     Checker                 Pin        Event                  Edge
     ----------------------- ---------- ---------------------- -------------
     Check4StartButton       RA3 (10)   ES_START_PRESS         press
     Check4PattyToken        RB4 (11)   ES_PATTY_DETECTED      token arrives
     Check4SeasoningSwitch   RB5 (14)   ES_SEASONING_DETECTED  flip (see below)
     Check4CheeseToken       RB3 (7)    ES_CHEESE_DETECTED     token arrives
     Check4VeggiesToken      RB2 (6)    ES_VEGGIES_DETECTED    token arrives
     Check4BunToken          RA4 (12)   ES_BUN_DETECTED        token arrives
     Check4Keystroke         UART RX    any of the above       key press
                                        (keyboard test mode)

   Events are posted in every state; the game service ignores the ones
   that do not apply to its current state (any of them still counts as
   user interaction for the inactivity timer).

 Debouncing (non-blocking)
   DebounceInput() accepts a new pin level only after it has stayed the
   same for the input's stable time, measured with ES_Timer_GetTime()
   (1 ms ticks). Nothing waits: each call just compares times. The first
   call only records the current level, so nothing is posted at power-up
   for a pin that already starts active (e.g. a token left in a slot).

 Notes
   - The framework only runs event checkers when every service queue is
     empty, and stops at the first checker that reports an event, so keep
     these fast. The list order is set in EVENT_CHECK_LIST (ES_Configure.h).
   - Pin read macros (START_BUTTON_PIN, ...) are in HardwareInit.h, next
     to the pin map they come from.
   - Inputs that are not connected yet are switched off with the
     *_WIRED flags in EventCheckers.h (a floating pin posts random events).
   - Every posted input is traced to the UART as "IN <name>" (DebugLog.h).
   - The heat knob needs no event checker: the Heat Service samples it on
     its own timer.

 TODO (needs hardware information, see the defines below)
   - Flying Fish sensors: confirm the output is active LOW and how long a
     token blocks the beam (TOKEN_STABLE_MS).

 History
 When           Who       What/Why
 -------------- ---       --------
 08/06/13 13:36 jec       initial version
 11/13/26       patiruma  game input checkers + keyboard test mode
****************************************************************************/

// this will pull in the symbolic definitions for events, which we will want
// to post in response to detecting events
#include "ES_Configure.h"
// This gets us the prototype for ES_PostAll
#include "ES_Framework.h"
// this will get us the structure definition for events, which we will need
// in order to post events in response to detecting events
#include "ES_Events.h"
// This include will pull in all of the headers from the service modules
// providing the prototypes for all of the post functions
#include "ES_ServiceHeaders.h"
// this test harness for the framework references the serial routines that
// are defined in ES_Port.c
#include "ES_Port.h"
// IsNewKeyReady() / GetNewKey() for the keyboard test mode
#include "terminal.h"
// include our own prototypes to insure consistency between header &
// actual functionsdefinition
#include "EventCheckers.h"

#include <xc.h>
#include "HardwareInit.h" // pin read macros
#include "dbprintf.h"
#include "DebugLog.h"

/*----------------------------- Module Defines ----------------------------*/
// Pin level that means "active"
#define START_ACTIVE_LEVEL      0 // active LOW (pull-up, button to GND)
#define SEASONING_ACTIVE_LEVEL  0 // active LOW (R27 pull-up, switch to GND)
// TODO: confirm. Flying Fish IR obstacle modules (LM393 comparator) pull
// their output LOW when something is in front of them.
#define TOKEN_ACTIVE_LEVEL      0

// How long a new level must hold before it is accepted (ms)
#define BUTTON_STABLE_MS       20 // mechanical bounce is usually < 10 ms
#define SWITCH_STABLE_MS       20 // C7 already filters; this is extra margin
// TODO: must be shorter than the time a token actually blocks the beam.
// Fine for a token that is placed and stays; if tokens are dropped
// through a slot, measure the pulse and lower this if needed.
#define TOKEN_STABLE_MS        10

// Seasoning "switch flipped":
// 1 = toggle switch: every change of position counts as a flip
// 0 = push button / momentary: only the press (move to active) counts
// SW2 is a toggle switch (confirmed), so 1.
#define SEASONING_ANY_FLIP      0

/*------------------------------ Module Types -----------------------------*/
typedef struct
{
  bool     Initialized;
  uint8_t  StableLevel;    // last accepted (debounced) level
  uint8_t  LastRawLevel;   // level on the previous call
  uint16_t LastChangeTime; // ES_Timer_GetTime() when LastRawLevel changed
} DebouncedInput_t;

/*---------------------------- Module Functions ---------------------------*/
static bool DebounceInput(DebouncedInput_t *pInput, uint8_t RawLevel,
                          uint16_t StableMs);
static bool CheckActiveEdge(DebouncedInput_t *pInput, uint8_t RawLevel,
                            uint8_t ActiveLevel, uint16_t StableMs,
                            ES_EventType_t EventToPost);
static bool PostGameEvent(ES_EventType_t EventType);
static const char *InputName(ES_EventType_t EventType);

/*---------------------------- Module Variables ---------------------------*/
static DebouncedInput_t StartButton;
static DebouncedInput_t SeasoningSwitch;
static DebouncedInput_t PattySensor;
static DebouncedInput_t CheeseSensor;
static DebouncedInput_t VeggiesSensor;
static DebouncedInput_t BunSensor;

/*------------------------------ Module Code ------------------------------*/

/****************************************************************************
 Function
   Check4StartButton
 Returns
   bool: true if ES_START_PRESS was posted
 Description
   Start button (RA3, active LOW): posts once per press, on the debounced
   press edge. Release posts nothing.
****************************************************************************/
bool Check4StartButton(void)
{
  if (!START_BUTTON_WIRED) { return false; }
  return CheckActiveEdge(&StartButton, (uint8_t)START_BUTTON_PIN,
                         START_ACTIVE_LEVEL, BUTTON_STABLE_MS, ES_START_PRESS);
}

/****************************************************************************
 Function
   Check4PattyToken / Check4CheeseToken / Check4VeggiesToken / Check4BunToken
 Returns
   bool: true if the matching *_DETECTED event was posted
 Description
   Flying Fish IR sensor for each token: posts once when a token arrives
   (debounced edge to TOKEN_ACTIVE_LEVEL). The token must leave the beam
   before the same sensor can post again.
****************************************************************************/
bool Check4PattyToken(void)
{
  if (!PATTY_SENSOR_WIRED) { return false; }
  return CheckActiveEdge(&PattySensor, (uint8_t)PATTY_SENSOR_PIN,
                         TOKEN_ACTIVE_LEVEL, TOKEN_STABLE_MS, ES_PATTY_DETECTED);
}

bool Check4CheeseToken(void)
{
  if (!CHEESE_SENSOR_WIRED) { return false; }
  return CheckActiveEdge(&CheeseSensor, (uint8_t)CHEESE_SENSOR_PIN,
                         TOKEN_ACTIVE_LEVEL, TOKEN_STABLE_MS, ES_CHEESE_DETECTED);
}

bool Check4VeggiesToken(void)
{
  if (!VEGGIES_SENSOR_WIRED) { return false; }
  return CheckActiveEdge(&VeggiesSensor, (uint8_t)VEGGIES_SENSOR_PIN,
                         TOKEN_ACTIVE_LEVEL, TOKEN_STABLE_MS, ES_VEGGIES_DETECTED);
}

bool Check4BunToken(void)
{
  if (!BUN_SENSOR_WIRED) { return false; }
  return CheckActiveEdge(&BunSensor, (uint8_t)BUN_SENSOR_PIN,
                         TOKEN_ACTIVE_LEVEL, TOKEN_STABLE_MS, ES_BUN_DETECTED);
}

/****************************************************************************
 Function
   Check4SeasoningSwitch
 Returns
   bool: true if ES_SEASONING_DETECTED was posted
 Description
   Seasoning switch SW2 (RB5). With SEASONING_ANY_FLIP 1 (toggle switch)
   every debounced change of position is a flip; with 0 only the move to
   SEASONING_ACTIVE_LEVEL counts (push button).
****************************************************************************/
bool Check4SeasoningSwitch(void)
{
  if (!SEASONING_SWITCH_WIRED) { return false; }
#if SEASONING_ANY_FLIP
  if (DebounceInput(&SeasoningSwitch, (uint8_t)SEASONING_SWITCH_PIN,
                    SWITCH_STABLE_MS))
  {
    return PostGameEvent(ES_SEASONING_DETECTED);
  }
  return false;
#else
  return CheckActiveEdge(&SeasoningSwitch, (uint8_t)SEASONING_SWITCH_PIN,
                         SEASONING_ACTIVE_LEVEL, SWITCH_STABLE_MS,
                         ES_SEASONING_DETECTED);
#endif
}

/****************************************************************************
 Function
   Check4Keystroke
 Returns
   bool: true if a key was mapped to a game event and posted
 Description
   Keyboard test mode (ENABLE_KEYSTROKE_CHECKER 1, needs UART_DEBUG_MODE 1):
   lets the game be played from the terminal by posting the same events
   the sensors would. Keys are read (and so cleared) even when unmapped.
     s = ES_START_PRESS        p = ES_PATTY_DETECTED
     e = ES_SEASONING_DETECTED c = ES_CHEESE_DETECTED
     v = ES_VEGGIES_DETECTED   b = ES_BUN_DETECTED
   With KEYS_ONLY_FOR_UNWIRED 1, a key is ignored when its input's
   *_WIRED flag is 1 (EventCheckers.h).
****************************************************************************/
bool Check4Keystroke(void)
{
#if (0 == ENABLE_KEYSTROKE_CHECKER)
  // Keystroke checker disabled (see ENABLE_KEYSTROKE_CHECKER in
  // EventCheckers.h). It stays in EVENT_CHECK_LIST because the framework
  // needs at least one event checker; it just never reports an event.
  return false;
#else
  if (!IsNewKeyReady())
  {
    return false;
  }

  uint8_t Key = GetNewKey();
  ES_EventType_t EventType;
  bool InputWired;

  switch (Key)
  {
    case 's': case 'S': EventType = ES_START_PRESS;        InputWired = START_BUTTON_WIRED;     break;
    case 'p': case 'P': EventType = ES_PATTY_DETECTED;     InputWired = PATTY_SENSOR_WIRED;     break;
    case 'e': case 'E': EventType = ES_SEASONING_DETECTED; InputWired = SEASONING_SWITCH_WIRED; break;
    case 'c': case 'C': EventType = ES_CHEESE_DETECTED;    InputWired = CHEESE_SENSOR_WIRED;    break;
    case 'v': case 'V': EventType = ES_VEGGIES_DETECTED;   InputWired = VEGGIES_SENSOR_WIRED;   break;
    case 'b': case 'B': EventType = ES_BUN_DETECTED;       InputWired = BUN_SENSOR_WIRED;       break;
    default:
      return false; // unmapped key: consumed, nothing posted
  }

  if (KEYS_ONLY_FOR_UNWIRED && InputWired)
  {
    return false; // real hardware owns this input: key consumed, ignored
  }

  LOG("KEY %c\r\n", Key);
  return PostGameEvent(EventType);
#endif /* ENABLE_KEYSTROKE_CHECKER */
}

/***************************************************************************
 private functions
 ***************************************************************************/

// Non-blocking debounce. Returns true when the accepted (stable) level
// changes; the new level is then in pInput->StableLevel. A raw level must
// stay unchanged for StableMs before it is accepted.
static bool DebounceInput(DebouncedInput_t *pInput, uint8_t RawLevel,
                          uint16_t StableMs)
{
  uint16_t Now = ES_Timer_GetTime();

  if (!pInput->Initialized)
  {
    // First call: take the current level as-is, report nothing
    pInput->Initialized = true;
    pInput->StableLevel = RawLevel;
    pInput->LastRawLevel = RawLevel;
    pInput->LastChangeTime = Now;
    return false;
  }

  if (RawLevel != pInput->LastRawLevel)
  {
    // Still bouncing (or a new change): restart the stable-time window
    pInput->LastRawLevel = RawLevel;
    pInput->LastChangeTime = Now;
    return false;
  }

  if ((RawLevel != pInput->StableLevel) &&
      ((uint16_t)(Now - pInput->LastChangeTime) >= StableMs))
  {
    pInput->StableLevel = RawLevel;
    return true;
  }
  return false;
}

// Debounce the pin and post EventToPost when it becomes ActiveLevel.
// Returns true only if an event was posted.
static bool CheckActiveEdge(DebouncedInput_t *pInput, uint8_t RawLevel,
                            uint8_t ActiveLevel, uint16_t StableMs,
                            ES_EventType_t EventToPost)
{
  if (DebounceInput(pInput, RawLevel, StableMs) &&
      (pInput->StableLevel == ActiveLevel))
  {
    return PostGameEvent(EventToPost);
  }
  return false;
}

// All game inputs go to the General Game Service only
static bool PostGameEvent(ES_EventType_t EventType)
{
  LOG("IN %s\r\n", InputName(EventType));
  ES_Event_t ThisEvent;
  ThisEvent.EventType = EventType;
  ThisEvent.EventParam = 0;
  if (!PostGameService(ThisEvent))
  {
    DB_printf("EventCheckers: failed to post event %d\r\n", EventType);
  }
  // Report the event either way: something was detected, so the
  // framework should run the services before checking again
  return true;
}

// Short names for the UART trace
static const char *InputName(ES_EventType_t EventType)
{
  switch (EventType)
  {
    case ES_START_PRESS:        return "start";
    case ES_PATTY_DETECTED:     return "patty";
    case ES_SEASONING_DETECTED: return "season";
    case ES_CHEESE_DETECTED:    return "cheese";
    case ES_VEGGIES_DETECTED:   return "veggies";
    case ES_BUN_DETECTED:       return "bun";
    default:                    return "?";
  }
}

/*------------------------------ End of file ------------------------------*/
