/****************************************************************************
 Module
   MessageService.c

 Revision
   1.2.0

 Description
   Display controller for the scrolling message (display_state_diagram_v1).
   It is the only module that decides what text is on the display.

   On each MSG_TIMER timeout it posts the next character of the text being
   shown to the LED Service (LEDService.c) as an ES_CHAR_ARRIVED event.
   After the last character it sends LOOP_GAP_CHARS blanks, then wraps
   back to the start, so repeats are visibly separated.

   Two states:
     Main message   shows mainMessage, 1 character per second
     Heat override  shows heatMessage, HEAT_SCROLL_MS per character, for
                    at least one full pass (see OverrideDurationMs). The
                    main message is still updated meanwhile, but not shown.

   Public calls (direct function calls, not events):
     MS_SetMessage(text)          D01 / D03
     MS_RequestHeatOverride(text) D02 / D04
     MS_ClearHeatOverride()       D06, and D07 (the Heat Service calls this
                                  when heat detection is disabled)
   OVERRIDE_TIMER expiring is D05.

   Every change of the text shown clears the display (ES_CLEAR_DISPLAY to
   the LED Service) and starts that text from its first character.
   Ending an override always shows the LATEST main message, from its start.

 Notes
   The terminating '\0' of a message is never sent.
   An empty message sends nothing (the display stays blank).
   The MS_ calls are safe as direct calls because the framework runs one
   service at a time to completion, so the buffers are never read
   half-copied.
   Stale timeouts: a stop or restart does not remove a timeout that is
   already queued, so MSG_TIMER and OVERRIDE_TIMER timeouts younger than
   MIN_TIMEOUT_AGE_MS are ignored (same guard as GeneralGameService.c).
   Pending heat requests on disable (diagram policy): the Heat Service
   requests overrides with direct calls, so none can be queued here; the
   only leftover is a stale OVERRIDE_TIMER timeout, which the guard drops.

 History
 When           Who       What/Why
 -------------- ---       --------
 10/31/26       patiruma  created from TestHarnessService0.c for Lab 3 Part 3.5
 10/31/26       patiruma  repurposed as the Lab 3 Part 4.3 Message Service; renamed
                          from TestHarnessService1 to MessageService
 11/12/26       patiruma  heat overrides (display_state_diagram_v1)
****************************************************************************/
/*----------------------------- Include Files -----------------------------*/
// This module
#include "MessageService.h"

// Event & Services Framework
#include "ES_Configure.h"
#include "ES_Framework.h"
#include "dbprintf.h"
#include "DebugLog.h"

#include <string.h>

// The LED Service that we post characters to
#include "LEDService.h"

/*----------------------------- Module Defines ----------------------------*/
// Framework timer tick is 1 ms (ES_Timer_RATE_1mS in main.c)
#define MAIN_SCROLL_MS      300 // main message: ms per character (smaller = faster)
#define HEAT_SCROLL_MS      150 // heat warning: faster so it can be read
                                // within the override
#define LOOP_GAP_CHARS        2 // blanks sent after the last character,
                                // before repeating

// Override lasts at least this long (diagram: 2 s, tentative) and at least
// one full pass of the warning plus its gap (see OverrideDurationMs)
#define MIN_OVERRIDE_MS    2000

// Stale-timeout guard. Must stay well below the shortest timer started
// here (HEAT_SCROLL_MS).
#define MIN_TIMEOUT_AGE_MS   10
#define NUM_ES_TIMERS        16 // framework has timers 0-15

/*---------------------------- Module Types -------------------------------*/
typedef enum
{
  MS_MainMessage,
  MS_HeatOverride
} MessageState_t;

/*---------------------------- Module Functions ---------------------------*/
static bool CopyMessage(char *pDest, size_t *pLen, const char *pSrc);
static void ShowActiveMessage(void);
static void EndHeatOverride(void);
static uint16_t ActiveScrollPeriod(void);
static uint16_t OverrideDurationMs(void);
static void StartMsgTimer(uint8_t Num, uint16_t Duration);
static bool IsTimeoutFor(ES_Event_t ThisEvent, uint8_t Num);

/*---------------------------- Module Variables ---------------------------*/
// with the introduction of Gen2, we need a module level Priority variable
static uint8_t MyPriority;

static MessageState_t CurrentState = MS_MainMessage;

// Both always '\0' terminated
static char mainMsg[MS_MAX_MSG_LEN + 1] = "";
static size_t mainLen = 0;
static char heatMsg[MS_MAX_MSG_LEN + 1] = "";
static size_t heatLen = 0;

// Scroll position in the text being shown (main or heat, by state)
static size_t currStringIndex = 0; // index of the next character to send

// When each timer was last started (ES_Timer_GetTime), for the stale guard
static uint16_t TimerStartTime[NUM_ES_TIMERS];
/*------------------------------ Module Code ------------------------------*/
/****************************************************************************
 Function
     InitMessageService

 Parameters
     uint8_t : the priorty of this service

 Returns
     bool, false if error in initialization, true otherwise

 Description
     D00: empty main message, no heat message, override timer stopped,
     then posts ES_INIT to this service.
 Notes
     Runs inside ES_Initialize, before any service's Run function, so it
     cannot overwrite a message the game service sets on its own ES_INIT.
     The display itself is cleared by the LED Service / display init.
****************************************************************************/
bool InitMessageService(uint8_t Priority)
{
  ES_Event_t ThisEvent;

  MyPriority = Priority;

  // D00 Initialize
  CurrentState = MS_MainMessage;
  mainMsg[0] = '\0';
  mainLen = 0;
  heatMsg[0] = '\0';
  heatLen = 0;
  currStringIndex = 0;
  ES_Timer_StopTimer(OVERRIDE_TIMER);

  // When doing testing, it is useful to announce just which program
  // is running.

  // post the initial transition event
  ThisEvent.EventType = ES_INIT;
  if (PostMessageService(ThisEvent) == true)
  {
    return true;
  }
  else
  {
    return false;
  }
}

/****************************************************************************
 Function
     PostMessageService

 Parameters
     ES_Event ThisEvent ,the event to post to the queue

 Returns
     bool false if the Enqueue operation failed, true otherwise

 Description
     Posts an event to this service's queue
 Notes

****************************************************************************/
bool PostMessageService(ES_Event_t ThisEvent)
{
  return ES_PostToService(MyPriority, ThisEvent);
}

/****************************************************************************
 Function
     MS_SetMessage

 Parameters
     const char * : the new main message ('\0' terminated). NULL is treated
                    as an empty message.

 Returns
     nothing

 Description
     Replaces the main message (copied, truncated to MS_MAX_MSG_LEN).
     D01 (Main message): if the text changed, the display is cleared and
         the new text starts from its first character. Same text: nothing
         happens, it keeps scrolling where it was.
     D03 (Heat override): the text is stored, but the heat warning stays
         on the display. The latest main message is shown when the
         override ends.
 Notes
     The first character appears one scroll period after the clear.
****************************************************************************/
void MS_SetMessage(const char *pNewMsg)
{
  if (!CopyMessage(mainMsg, &mainLen, pNewMsg))
  {
    return; // same message, keep scrolling
  }

  if (CurrentState == MS_MainMessage)
  {
    ShowActiveMessage(); // D01
  }
  // else D03: keep heatMessage displayed
}

/****************************************************************************
 Function
     MS_RequestHeatOverride

 Parameters
     const char * : the heat warning ('\0' terminated). NULL or "" is
                    treated as MS_ClearHeatOverride().

 Returns
     nothing

 Description
     D02 (Main message): shows the warning instead of the main message and
         starts OVERRIDE_TIMER.
     D04 (Heat override): a new warning replaces the old one and restarts
         from its first character. The same warning keeps scrolling where
         it was. Either way OVERRIDE_TIMER restarts.
 Notes
     The warning scrolls at HEAT_SCROLL_MS per character and stays up for
     OverrideDurationMs() (at least one full pass).
****************************************************************************/
void MS_RequestHeatOverride(const char *pHeatMsg)
{
  if ((pHeatMsg == NULL) || (pHeatMsg[0] == '\0'))
  {
    // An empty warning would just blank the display; treat as a cancel
    MS_ClearHeatOverride();
    return;
  }

  bool Changed = CopyMessage(heatMsg, &heatLen, pHeatMsg);

  if (CurrentState == MS_MainMessage)
  {
    // D02
    LOG("OVR %s\r\n", heatMsg);
    CurrentState = MS_HeatOverride;
    ShowActiveMessage();
  }
  else if (Changed)
  {
    LOG("OVR %s\r\n", heatMsg);
    // D04, different warning: show it from the start
    ShowActiveMessage();
  }
  // else D04, same warning: keep scrolling where it was

  // D02 start / D04 restart the override timer
  StartMsgTimer(OVERRIDE_TIMER, OverrideDurationMs());
}

/****************************************************************************
 Function
     MS_ClearHeatOverride

 Parameters
     nothing

 Returns
     nothing

 Description
     D06 / D07: ends the heat override and shows the latest main message
     from its start. In Main message this is a harmless no-op.
 Notes
     The Heat Service calls this both for "Clear heat override" and when
     heat detection is disabled (D07); the actions are identical.
****************************************************************************/
void MS_ClearHeatOverride(void)
{
  if (CurrentState == MS_HeatOverride)
  {
    EndHeatOverride();
  }
}

/****************************************************************************
 Function
    RunMessageService

 Parameters
   ES_Event : the event to process

 Returns
   ES_Event, ES_NO_EVENT if no error ES_ERROR otherwise

 Description
   ES_INIT: starts the scroll timer.
   MSG_TIMER timeout: restarts the timer at the current state's scroll
     rate and posts the next character of the text being shown to the LED
     Service as an ES_CHAR_ARRIVED event. After the last character it
     sends LOOP_GAP_CHARS spaces, then wraps to the start.
   OVERRIDE_TIMER timeout (D05): ends the heat override.
   All other events are ignored.
 Notes
   Does not touch the message on ES_INIT: the game service (higher
   priority) may already have set one with MS_SetMessage.
****************************************************************************/
ES_Event_t RunMessageService(ES_Event_t ThisEvent)
{
  ES_Event_t ReturnEvent;
  ReturnEvent.EventType = ES_NO_EVENT; // assume no errors

  // Drop timeouts left over from a timer that was since stopped/restarted
  if ((ThisEvent.EventType == ES_TIMEOUT) &&
      !IsTimeoutFor(ThisEvent, (uint8_t)ThisEvent.EventParam))
  {
    return ReturnEvent;
  }

  switch (ThisEvent.EventType)
  {
    case ES_INIT:
    {
      StartMsgTimer(MSG_TIMER, ActiveScrollPeriod()); // start the character timer
    }
    break;

    case ES_TIMEOUT:
    {
      if (ThisEvent.EventParam == OVERRIDE_TIMER)
      {
        // D05 Override timer expires
        if (CurrentState == MS_HeatOverride)
        {
          EndHeatOverride();
        }
        break;
      }

      if (ThisEvent.EventParam != MSG_TIMER)
      {
        break; // not one of ours
      }

      StartMsgTimer(MSG_TIMER, ActiveScrollPeriod()); // restart the timer

      const char *pText = (CurrentState == MS_HeatOverride) ? heatMsg : mainMsg;
      size_t TextLen = (CurrentState == MS_HeatOverride) ? heatLen : mainLen;

      if (TextLen == 0)
      {
        break; // empty message: nothing to scroll
      }
      if (currStringIndex >= (TextLen + LOOP_GAP_CHARS))
      {
        // sent the message and the gap after it, start over
        currStringIndex = 0;
      }

      ES_Event_t NewEvent;
      NewEvent.EventType = ES_CHAR_ARRIVED;
      if (currStringIndex < TextLen)
      {
        NewEvent.EventParam = (uint8_t)pText[currStringIndex]; // current character
      }
      else
      {
        NewEvent.EventParam = (uint8_t)' '; // gap between repeats
      }
      currStringIndex++; // move to the next character for the next timeout

      // post the character to the LED Service
      if (!PostLEDService(NewEvent)){
        DB_printf("MessageService: failed to post ES_CHAR_ARRIVED\r\n");
      }
    }
    break;

    default:
    {}
     break;
  }
  return ReturnEvent;
}

/***************************************************************************
 private functions
 ***************************************************************************/

// Copies pSrc into a message buffer (truncated to MS_MAX_MSG_LEN, NULL
// treated as ""). Returns false, without copying, if the text is the same
// as what the buffer already holds.
static bool CopyMessage(char *pDest, size_t *pLen, const char *pSrc)
{
  if (pSrc == NULL)
  {
    pSrc = "";
  }

  // Compare against what the buffer would hold after truncation, so a
  // too-long message does not look "changed" on every call
  if (strncmp(pDest, pSrc, MS_MAX_MSG_LEN) == 0)
  {
    return false;
  }

  strncpy(pDest, pSrc, MS_MAX_MSG_LEN);
  pDest[MS_MAX_MSG_LEN] = '\0'; // strncpy does not terminate on truncation
  *pLen = strlen(pDest);

  if (strlen(pSrc) > MS_MAX_MSG_LEN)
  {
    DB_printf("MessageService: message truncated to %d chars\r\n", MS_MAX_MSG_LEN);
  }
  return true;
}

// Clears the display and starts the current state's text from its first
// character, at that state's scroll rate.
static void ShowActiveMessage(void)
{
  currStringIndex = 0;

  // Blank the display so the text starts on an empty screen
  ES_Event_t ClearEvent;
  ClearEvent.EventType = ES_CLEAR_DISPLAY;
  ClearEvent.EventParam = 0;
  if (!PostLEDService(ClearEvent))
  {
    DB_printf("MessageService: failed to post ES_CLEAR_DISPLAY\r\n");
  }

  // Restart the character timer so the first character comes a full
  // scroll period after the clear
  StartMsgTimer(MSG_TIMER, ActiveScrollPeriod());
}

// D05 / D06 / D07: stop the override timer, clear heatMessage, show the
// latest main message
static void EndHeatOverride(void)
{
  LOG("OVR off\r\n");
  ES_Timer_StopTimer(OVERRIDE_TIMER);
  heatMsg[0] = '\0';
  heatLen = 0;
  CurrentState = MS_MainMessage;
  ShowActiveMessage();
}

static uint16_t ActiveScrollPeriod(void)
{
  // return HEAT_SCROLL_MS for the override, MAIN_SCROLL_MS otherwise
  return (CurrentState == MS_HeatOverride) ? HEAT_SCROLL_MS : MAIN_SCROLL_MS;
}

// Long enough to scroll the whole warning plus its gap once (the last
// character is sent at the end of the pass), and never under
// MIN_OVERRIDE_MS. "Increase heat!" -> (14 + 2) * 150 = 2400 ms.
static uint16_t OverrideDurationMs(void)
{
  uint32_t PassMs = (uint32_t)(heatLen + LOOP_GAP_CHARS) * HEAT_SCROLL_MS;
  if (PassMs < MIN_OVERRIDE_MS)
  {
    PassMs = MIN_OVERRIDE_MS;
  }
  return (uint16_t)PassMs; // max (48 + 2) * 150 = 7500, fits
}

// Start (or restart) a timer and record when, for the stale guard
static void StartMsgTimer(uint8_t Num, uint16_t Duration)
{
  TimerStartTime[Num] = ES_Timer_GetTime();
  ES_Timer_InitTimer(Num, Duration);
}

// True only for a timeout from timer Num that was not left over from
// before its last restart
static bool IsTimeoutFor(ES_Event_t ThisEvent, uint8_t Num)
{
  if ((ThisEvent.EventType != ES_TIMEOUT) || (ThisEvent.EventParam != Num) ||
      (Num >= NUM_ES_TIMERS))
  {
    return false;
  }
  uint16_t Elapsed = (uint16_t)(ES_Timer_GetTime() - TimerStartTime[Num]);
  return (Elapsed >= MIN_TIMEOUT_AGE_MS);
}

/*------------------------------- Footnotes -------------------------------*/
/*------------------------------ End of file ------------------------------*/
