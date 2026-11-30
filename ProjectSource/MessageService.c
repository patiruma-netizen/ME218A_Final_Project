/****************************************************************************
 Module
   MessageService.c

 Revision
   1.3.0

 Description
   Display controller for the scrolling message. Follows
   Documentation/state_diagrams_v2.html, Message tab (transitions M00-M15;
   the "Mxx" tags in the comments match it).
   It is the only module that decides what text is on the display.

   On each MSG_TIMER timeout (M15) it posts the next step of the text
   being shown to the LED Service (LEDService.c): one column as an
   ES_COLUMN_ARRIVED event (SMOOTH_SCROLL 1, current), or one character
   as an ES_CHAR_ARRIVED event (SMOOTH_SCROLL 0).
   After the last character it sends LOOP_GAP_CHARS blanks, then wraps
   back to the start, so repeats are visibly separated.

   Three states, highest priority first:
     Game override  shows gameMessage (non-heat warnings from the game
                    service, e.g. "WRONG INGREDIENT", "TOO SLOW!") at
                    OVERRIDE_SCROLL_MS per character, for at least one full
                    pass (GAME_OVERRIDE_TIMER). The Heat Service cannot end
                    it. A heat warning requested meanwhile is held (its
                    timer does not run) and shown when the game override
                    ends, unless the Heat Service clears it first.
     Heat override  shows heatMessage at OVERRIDE_SCROLL_MS per character,
                    for at least one full pass (OVERRIDE_TIMER).
     Main message   shows mainMessage at MAIN_SCROLL_MS per character.
   The main message is always updated, but only shown in Main message.

   Public calls (direct function calls, not events):
     MS_SetMessage(text)          M01 / M04 / M12
     MS_RequestHeatOverride(text) M02 / M03, M10 (held in Game override)
     MS_ClearHeatOverride()       M06, M11 (drops a held warning)
     MS_RequestGameOverride(text) M07 / M08 start, M09 restart
     MS_ClearGameOverride()       M13 / M14: end the game override now
   OVERRIDE_TIMER expiring is M05; GAME_OVERRIDE_TIMER expiring ends the
   game override (M13 -> held heat warning if any, M14 -> main message).

   Every change of the text shown clears the display (ES_CLEAR_DISPLAY to
   the LED Service) and starts that text from its first character.
   Ending an override shows the next text down (held heat warning, then
   the LATEST main message), from its start.

 Notes
   The terminating '\0' of a message is never sent.
   An empty message sends nothing (the display stays blank).
   The MS_ calls are safe as direct calls because the framework runs one
   service at a time to completion, so the buffers are never read
   half-copied.
   Stale timeouts: a stop or restart does not remove a timeout that is
   already queued, so timeouts younger than MIN_TIMEOUT_AGE_MS are ignored
   (same guard as GeneralGameService.c).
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
 11/21/26       patiruma  protected game override; shared override speed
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

// FONT_CHAR_WIDTH (columns per character, for smooth scrolling)
#include "FontStuff.h"

/*----------------------------- Module Defines ----------------------------*/
// Framework timer tick is 1 ms (ES_Timer_RATE_1mS in main.c)
#define MAIN_SCROLL_MS      150 // main message: ms per character (smaller = faster)
#define OVERRIDE_SCROLL_MS  120 // heat and game warnings: faster so they
                                // can be read within the override
#define LOOP_GAP_CHARS        2 // blanks sent after the last character,
                                // before repeating

// Smooth scrolling: 1 = move the text 1 column per step (FONT_CHAR_WIDTH
// steps per character, each 1/FONT_CHAR_WIDTH of the per-character time,
// so the reading speed is the same). 0 = jump 1 whole character per step
// (the original behaviour). The speeds above stay in ms per CHARACTER
// either way, so override durations do not change.
#define SMOOTH_SCROLL         1

#if SMOOTH_SCROLL
#define STEPS_PER_CHAR       FONT_CHAR_WIDTH // 6 columns per character
// Each step must be a whole number of 1 ms timer ticks
#if ((MAIN_SCROLL_MS % FONT_CHAR_WIDTH) != 0) || \
    ((OVERRIDE_SCROLL_MS % FONT_CHAR_WIDTH) != 0)
#error "SMOOTH_SCROLL: MAIN_SCROLL_MS and OVERRIDE_SCROLL_MS must be multiples of FONT_CHAR_WIDTH (6)"
#endif
// About 5 ms per full redraw (8 rows x 64 bits at 100 kHz SPI); faster
// steps than ~10 ms back up the LED Service and drop columns
#if ((OVERRIDE_SCROLL_MS / FONT_CHAR_WIDTH) < 10) || \
    ((MAIN_SCROLL_MS / FONT_CHAR_WIDTH) < 10)
#error "SMOOTH_SCROLL: scroll speed faster than 10 ms per column"
#endif
#else
#define STEPS_PER_CHAR       1
#endif

// Override lasts at least this long (diagram: 2 s, tentative) and at least
// one full pass of the warning plus its gap (see OverrideDurationMs)
#define MIN_OVERRIDE_MS    2000

// Stale-timeout guard. Must stay below the shortest timer started here
// (one scroll step: OVERRIDE_SCROLL_MS / STEPS_PER_CHAR = 20 ms smooth).
// A stale timeout is already queued at the restart, so it arrives within a
// few ms; a real one never sooner than one step.
#define MIN_TIMEOUT_AGE_MS   10
#define NUM_ES_TIMERS        16 // framework has timers 0-15

/*---------------------------- Module Types -------------------------------*/
typedef enum
{
  MS_MainMessage,
  MS_HeatOverride,
  MS_GameOverride
} MessageState_t;

/*---------------------------- Module Functions ---------------------------*/
static bool CopyMessage(char *pDest, size_t *pLen, const char *pSrc);
static void ShowActiveMessage(void);
static void EndHeatOverride(void);
static void EndGameOverride(void);
static void ShowHeatOverride(void);
static uint16_t ActiveScrollPeriod(void);
static uint16_t OverrideDurationMs(size_t TextLen);
static void StartMsgTimer(uint8_t Num, uint16_t Duration);
static bool IsTimeoutFor(ES_Event_t ThisEvent, uint8_t Num);

/*---------------------------- Module Variables ---------------------------*/
// with the introduction of Gen2, we need a module level Priority variable
static uint8_t MyPriority;

static MessageState_t CurrentState = MS_MainMessage;

// All always '\0' terminated. heatMsg non-empty while in Game override
// means a heat warning is held, to be shown when the game override ends.
static char mainMsg[MS_MAX_MSG_LEN + 1] = "";
static size_t mainLen = 0;
static char heatMsg[MS_MAX_MSG_LEN + 1] = "";
static size_t heatLen = 0;
static char gameMsg[MS_MAX_MSG_LEN + 1] = "";
static size_t gameLen = 0;

// Scroll position in the text being shown (by state)
static size_t currStringIndex = 0; // index of the next character to send
// Smooth scrolling: next column (0 .. STEPS_PER_CHAR-1) of that character
static uint8_t currColIndex = 0;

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
     M00: empty main message, no heat or game message, override timers
     stopped, then posts ES_INIT to this service.
 Notes
     Runs inside ES_Initialize, before any service's Run function, so it
     cannot overwrite a message the game service sets on its own ES_INIT.
     The display itself is cleared by the LED Service / display init.
****************************************************************************/
bool InitMessageService(uint8_t Priority)
{
  ES_Event_t ThisEvent;

  MyPriority = Priority;

  // M00 Initialize
  CurrentState = MS_MainMessage;
  mainMsg[0] = '\0';
  mainLen = 0;
  heatMsg[0] = '\0';
  heatLen = 0;
  gameMsg[0] = '\0';
  gameLen = 0;
  currStringIndex = 0;
  ES_Timer_StopTimer(OVERRIDE_TIMER);
  ES_Timer_StopTimer(GAME_OVERRIDE_TIMER);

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

 Description
     Replaces the main message (copied, truncated to MS_MAX_MSG_LEN).
     M01 (Main message): if the text changed, the display is cleared and
         the new text starts from its first character. Same text: nothing
         happens, it keeps scrolling where it was.
     M04 / M12 (Heat / Game override): the text is stored, but the override
         stays on the display. The latest main message is shown when the
         override(s) end.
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
    ShowActiveMessage(); // M01
  }
  // else M04 / M12: keep the override displayed
}

/****************************************************************************
 Function
     MS_RequestHeatOverride

 Parameters
     const char * : the heat warning ('\0' terminated). NULL or "" is
                    treated as MS_ClearHeatOverride().

 Description
     M02 (Main message): shows the warning instead of the main message and
         starts OVERRIDE_TIMER.
     M03 (Heat override): a new warning replaces the old one and restarts
         from its first character. The same warning keeps scrolling where
         it was. Either way OVERRIDE_TIMER restarts.
     M10 (Game override): the warning is stored (held), not shown, and its
         timer does not run. It is shown, for its full duration, when the
         game override ends.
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

  if (CurrentState == MS_GameOverride)
  {
    if (Changed)
    {
      LOG("OVR held %s\r\n", heatMsg);
    }
    return; // M10: shown when the game override ends
  }

  if (CurrentState == MS_MainMessage)
  {
    // M02
    LOG("OVR %s\r\n", heatMsg);
    CurrentState = MS_HeatOverride;
    ShowActiveMessage();
  }
  else if (Changed)
  {
    LOG("OVR %s\r\n", heatMsg);
    // M03, different warning: show it from the start
    ShowActiveMessage();
  }
  // else M03, same warning: keep scrolling where it was

  // M02 start / M03 restart the override timer
  StartMsgTimer(OVERRIDE_TIMER, OverrideDurationMs(heatLen));
}

/****************************************************************************
 Function
     MS_ClearHeatOverride

 Description
     M06: ends the heat override and shows the latest main message
     from its start. In Game override (M11) it only drops a held heat warning
     (the display does not change). In Main message it is a no-op.
****************************************************************************/
void MS_ClearHeatOverride(void)
{
  if (CurrentState == MS_HeatOverride)
  {
    EndHeatOverride();
  }
  else if ((CurrentState == MS_GameOverride) && (heatLen > 0))
  {
    LOG("OVR held off\r\n");
    heatMsg[0] = '\0';
    heatLen = 0;
  }
}

/****************************************************************************
 Function
     MS_RequestGameOverride

 Parameters
     const char * : the game warning ('\0' terminated). NULL or "" is
                    treated as MS_ClearGameOverride().

 Description
     M07 / M08 (from Main message / Heat override): shows the warning, starts
     GAME_OVERRIDE_TIMER. A heat warning that was showing is held (its
     timer stops) and comes back when the game override ends.
     M09 (Game override): a new warning replaces the old one from its first
     character; the same warning keeps scrolling where it was. Either way
     GAME_OVERRIDE_TIMER restarts.
****************************************************************************/
void MS_RequestGameOverride(const char *pGameMsg)
{
  if ((pGameMsg == NULL) || (pGameMsg[0] == '\0'))
  {
    MS_ClearGameOverride();
    return;
  }

  bool Changed = CopyMessage(gameMsg, &gameLen, pGameMsg);

  if (CurrentState != MS_GameOverride)
  {
    if (CurrentState == MS_HeatOverride)
    {
      // Hold the heat warning: it gets a full override after this one
      ES_Timer_StopTimer(OVERRIDE_TIMER);
    }
    LOG("GOV %s\r\n", gameMsg);
    CurrentState = MS_GameOverride;
    ShowActiveMessage();
  }
  else if (Changed)
  {
    LOG("GOV %s\r\n", gameMsg);
    ShowActiveMessage();
  }
  // else same warning: keep scrolling where it was

  StartMsgTimer(GAME_OVERRIDE_TIMER, OverrideDurationMs(gameLen));
}

/****************************************************************************
 Function
     MS_ClearGameOverride

 Description
     M13 / M14: ends the game override now (same as its timer expiring).
     No-op if no game override is showing.
****************************************************************************/
void MS_ClearGameOverride(void)
{
  if (CurrentState == MS_GameOverride)
  {
    EndGameOverride();
  }
}

/****************************************************************************
 Function
    RunMessageService

 Description
   ES_INIT: starts the scroll timer.
   MSG_TIMER timeout (M15): restarts the timer at the current state's scroll
     rate and posts the next column (ES_COLUMN_ARRIVED, SMOOTH_SCROLL 1)
     or character (ES_CHAR_ARRIVED, SMOOTH_SCROLL 0) to the LED Service.
     After the last character it sends LOOP_GAP_CHARS spaces, then wraps.
   OVERRIDE_TIMER timeout (M05): ends the heat override.
   GAME_OVERRIDE_TIMER timeout (M13 / M14): ends the game override.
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
        // M05 Override timer expires (only runs while the heat warning shows)
        if (CurrentState == MS_HeatOverride)
        {
          EndHeatOverride();
        }
        break;
      }

      if (ThisEvent.EventParam == GAME_OVERRIDE_TIMER)   // M13 / M14
      {
        if (CurrentState == MS_GameOverride)
        {
          EndGameOverride();
        }
        break;
      }

      if (ThisEvent.EventParam != MSG_TIMER)
      {
        break; // not one of ours
      }

      StartMsgTimer(MSG_TIMER, ActiveScrollPeriod()); // M15: restart the timer

      const char *pText;
      size_t TextLen;
      switch (CurrentState)
      {
        case MS_GameOverride: pText = gameMsg; TextLen = gameLen; break;
        case MS_HeatOverride: pText = heatMsg; TextLen = heatLen; break;
        default:              pText = mainMsg; TextLen = mainLen; break;
      }

      if (TextLen == 0)
      {
        break; // empty message: nothing to scroll
      }
      if (currStringIndex >= (TextLen + LOOP_GAP_CHARS))
      {
        // sent the message and the gap after it, start over
        currStringIndex = 0;
        currColIndex = 0;
      }

      uint8_t ThisChar = (currStringIndex < TextLen)
                             ? (uint8_t)pText[currStringIndex] // current character
                             : (uint8_t)' ';                   // gap between repeats

      ES_Event_t NewEvent;
#if SMOOTH_SCROLL
      // One column per step; after the character's last column (its gap)
      // move on to the next character
      NewEvent.EventType = ES_COLUMN_ARRIVED;
      NewEvent.EventParam = (uint16_t)(ThisChar | ((uint16_t)currColIndex << 8));
      currColIndex++;
      if (currColIndex >= STEPS_PER_CHAR)
      {
        currColIndex = 0;
        currStringIndex++;
      }
#else
      NewEvent.EventType = ES_CHAR_ARRIVED;
      NewEvent.EventParam = ThisChar;
      currStringIndex++; // move to the next character for the next timeout
#endif

      // post the character / column to the LED Service
      if (!PostLEDService(NewEvent)){
        DB_printf("MessageService: failed to post to LED Service\r\n");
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
  currColIndex = 0;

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

// M05 / M06: stop the override timer, clear heatMessage, show the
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

// Game override over: M13 shows the held heat warning (full duration)
// if there is one, otherwise M14 shows the latest main message
static void EndGameOverride(void)
{
  LOG("GOV off\r\n");
  ES_Timer_StopTimer(GAME_OVERRIDE_TIMER);
  gameMsg[0] = '\0';
  gameLen = 0;
  if (heatLen > 0)
  {
    ShowHeatOverride();
  }
  else
  {
    CurrentState = MS_MainMessage;
    ShowActiveMessage();
  }
}

// Show the stored heat warning from its start, with a fresh override timer
static void ShowHeatOverride(void)
{
  LOG("OVR %s\r\n", heatMsg);
  CurrentState = MS_HeatOverride;
  ShowActiveMessage();
  StartMsgTimer(OVERRIDE_TIMER, OverrideDurationMs(heatLen));
}

static uint16_t ActiveScrollPeriod(void)
{
  // Time per scroll step: both overrides scroll at OVERRIDE_SCROLL_MS per
  // character, the main message slower; with SMOOTH_SCROLL each character
  // is STEPS_PER_CHAR steps (exact: checked by #error above)
  return (uint16_t)(((CurrentState == MS_MainMessage) ? MAIN_SCROLL_MS
                                                       : OVERRIDE_SCROLL_MS) /
                    STEPS_PER_CHAR);
}

// Long enough to scroll the whole warning plus its gap once (the last
// character is sent at the end of the pass), and never under
// MIN_OVERRIDE_MS. OVERRIDE_SCROLL_MS is per CHARACTER in both scroll
// modes (smooth: 6 steps x 1/6 of it each), so the same formula holds.
// "WRONG INGREDIENT" -> (16 + 2) * 120 = 2160 ms;
// "TOO SLOW!" -> (9 + 2) * 120 = 1320 -> 2000 ms.
static uint16_t OverrideDurationMs(size_t TextLen)
{
  uint32_t PassMs = (uint32_t)(TextLen + LOOP_GAP_CHARS) * OVERRIDE_SCROLL_MS;
  if (PassMs < MIN_OVERRIDE_MS)
  {
    PassMs = MIN_OVERRIDE_MS;
  }
  return (uint16_t)PassMs; // max (56 + 2) * 120 = 6960, fits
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
