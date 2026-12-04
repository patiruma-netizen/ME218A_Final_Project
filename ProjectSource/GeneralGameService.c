/****************************************************************************
 Module
   GeneralGameService.c

 Description
   Top-level game flow for the Krabby Patty game, implemented as a flat state
   machine that follows Documentation/state_diagrams_v2.html, Game tab
   (transitions G00-G29; the "// Gxx" tags in the code match it):

     Welcome -> Waiting for Patty -> Cooking -> Awaiting Seasoning
             -> Seasoning Result -> Awaiting Cheese -> Awaiting Veggies
             -> Awaiting Heat Off -> Awaiting Buns -> Result -> Welcome

   Each ingredient step runs a timer. If the timer runs out before the
   ingredient is detected, the player gets a strike, the buzzer pulses,
   "TOO SLOW!" is shown as a game override, and the timer restarts
   (self-transition).

   Seasoning is a fixed 10 s window: press the button exactly N times
   (random 2-5, "SEASON N TIMES"). At the end: "NICE!", or a strike and
   "OVERSEASONED" / "UNDERSEASONED", shown for 2.5 s, then cheese.

   Wrong ingredient: in any active step, an IR token the step is not
   waiting for is a strike + "WRONG INGREDIENT" game override
   (self-transition). The sensor whose token was just accepted is exempt
   for TOKEN_GRACE_MS. The seasoning switch is not checked this way.

 Timer usage
   All framework timers post ES_TIMEOUT with EventParam = the timer number
   (see ES_Timer_Tick_Resp in ES_Timers.c), so each ES_TIMEOUT is matched
   on EventParam to tell the timers apart.
   GENERAL_TIMER          - shared by every step (patty, cooking, seasoning,
                            cheese, veggies, buns, end game). Only one step is
                            active at a time, so the current state tells us
                            which step timed out.
   BUZZER_ACTUATION_TIMER - turns the buzzer off after each strike pulse.
   DISPENSE_DELAY_TIMER   - started on Result entry; dispenses the treat
                            DISPENSE_DELAY_MS (10 s) into the 20 s Result.
   INACTIVITY_TIMER       - restarted by every user-interaction event while a
                            game is in progress. If it expires (20 s with no
                            interaction), the game resets to Welcome.
   OVERALL_GAME_TIMER     - overall game clock. A single framework timer
                            tops out at 65.5 s (16-bit count), so this is a
                            repeating OVERALL_TICK_MS tick that adds up
                            GameElapsedMs. Starts on G02, keeps running
                            through Result, and is stopped and zeroed every
                            time the game enters Welcome (inactive there).
                            - GAME_TIME_LIMIT_MS (90 s): a game still in
                              progress is forced into Result.
                            - OVERALL_GAME_MAX_MS (90 s): full scale of the
                              Timer_Servo (0 deg at start, 180 deg here);
                              the tick stops at this point.
                            Both are 90 s, so the servo is a "time left"
                            dial: it reaches 180 deg when play time runs
                            out and holds there through Result.

 Stale timeouts
   Stopping or restarting a timer does not remove an ES_TIMEOUT that is
   already waiting in this service's queue. If a sensor event and a timer
   expiry land together, the timer gets restarted for the next step, and
   then the old timeout would be taken as the new step's timeout. To catch
   this, every timer is started through StartGameTimer(), which records the
   start time (ES_Timer_GetTime(), 1 ms ticks). IsTimeoutFor() only accepts
   a timeout if the timer has been running for at least MIN_TIMEOUT_AGE_MS.
   A stale timeout arrives within a few ms of the restart; a real one never
   arrives sooner than the shortest timer (0.5 s), so the two cannot be
   confused. No extra timers are needed.

 ---------------------------------------------------------------------------
 RELATED MODULES
 ---------------------------------------------------------------------------
   EventCheckers.c - posts the player inputs to this service (listed in
   EVENT_CHECK_LIST in ES_Configure.h):
     - Check4StartButton     -> ES_START_PRESS
     - Check4PattyToken      -> ES_PATTY_DETECTED     (IR sensor)
     - Check4SeasoningSwitch -> ES_SEASONING_DETECTED (push button press)
     - Check4CheeseToken     -> ES_CHEESE_DETECTED    (IR sensor)
     - Check4VeggiesToken    -> ES_VEGGIES_DETECTED   (IR sensor)
     - Check4BunToken        -> ES_BUN_DETECTED       (IR sensor)

   Servos - this service posts the Timer_Servo angle (game clock) and
     ES_DISPENSE_TREAT (Result) to ServoService.c, which owns all servos.

   Board - LEDs: Patty (RB6), Cheese (RB7), Veggies (RB9), Bun (RB8).
     There are no Seasoning or heat-knob LEDs, so the diagram's actions for
     those are omitted. Patty/Cheese LEDs only work with UART_DEBUG_MODE 0
     (HardwareInit.h). Buzzer is OC5 on RB13 (Timer3).
 ---------------------------------------------------------------------------
****************************************************************************/
/*----------------------------- Include Files -----------------------------*/
// This module
#include "GeneralGameService.h"

// Hardware
#include <xc.h>
#include <stdio.h>

// Event & Services Framework
#include "ES_Configure.h"
#include "ES_Framework.h"
#include "ES_DeferRecall.h"
#include "terminal.h"
#include "dbprintf.h"
#include "DebugLog.h"

// Display HAL
#include "DM_Display.h"

// Pin/PWM assignments (BUZZER_CHANNEL, UART_DEBUG_MODE)
#include "HardwareInit.h"

// Main message (MS_SetMessage)
#include "MessageService.h"

// Other services this one posts to
#include "HeatService.h"   // heat detection enable/disable
#include "ServoService.h"  // Timer_Servo, dispense

// PWM library (buzzer). Not on the include path, so use a relative path
// (same as HardwareInit.c)
#include "../PIC32_PWM_Lib/PWM_PIC32.h"

/*----------------------------- Module Defines ----------------------------*/
// Framework timer tick is 1 ms (ES_Timer_RATE_1mS in main.c)
// All durations are tentative (diagram page 3).
#define PATTY_TIME_MS       10000 // 10 seconds
#define COOKING_TIME_MS    20000 // 20 seconds: hit the zone, then free play
#define SEASONING_TIME_MS   10000 // 10 s seasoning window (always full length)
#define SEASON_RESULT_MS     2500 // result message, then cheese ("UNDERSEASONED"
                                  // needs ~2.25 s to scroll through once)
#define SEASON_MIN_PRESSES      2 // required presses: random in MIN..MAX
#define SEASON_MAX_PRESSES      5
#define CHEESE_TIME_MS      12000 // 12 seconds
#define VEGGIES_TIME_MS     12000 // 12 seconds
#define BUNS_TIME_MS        10000 // 10 seconds
#define END_GAME_TIME_MS   20000 // 20 seconds
#define DISPENSE_DELAY_MS  10000 // Result entry -> dispense (inside the 20 s)
#define BUZZER_PULSE_MS      500 // 0.5 s beep per strike (matches the diagram)
#define INACTIVITY_TIME_MS 20000

// Overall game clock (OVERALL_GAME_TIMER). Both values may change; keep
// them multiples of OVERALL_TICK_MS. uint32_t because they exceed 65535.
#define OVERALL_GAME_MAX_MS   90000UL // Timer_Servo full scale (180 deg)
#define GAME_TIME_LIMIT_MS    90000UL // force Result if still playing
#define OVERALL_TICK_MS        1000   // servo update / counting step
// Timer_Servo calibration (pulse widths) lives in ServoService.c
// A timeout that arrives sooner than this after its timer was (re)started
// is a stale leftover and is ignored. Must stay well below the shortest
// timer duration (BUZZER_PULSE_MS).
#define MIN_TIMEOUT_AGE_MS   100

#define NUM_ES_TIMERS         16 // framework timers 0-15

// After an expected token is accepted, more detections from that SAME
// sensor are ignored for this long (no wrong-ingredient strike), so a
// token wobbling in the beam after the stage change is not punished.
#define TOKEN_GRACE_MS      1000

// Game warnings (MessageService game override, shown over everything)
#define MSG_WRONG_INGREDIENT "WRONG INGREDIENT"
#define MSG_TOO_SLOW         "TOO SLOW!"
// Seasoning window result (shown for SEASON_RESULT_MS before cheese)
#define MSG_SEASON_NICE      "NICE!"
#define MSG_OVERSEASONED     "OVERSEASONED"
#define MSG_UNDERSEASONED    "UNDERSEASONED"
// Cheese / veggies token in early: depends on the heat zone (kept live)
#define MSG_LET_IT_COOK      "NICE! LET IT COOK!"
#define MSG_CHECK_HEAT       "NICE! CHECK HEAT!"
#define MSG_HEAT_OFF_FIRST   "HEAT OFF FIRST!" // bun during Awaiting Heat Off
#define MSG_TURN_OFF_HEAT    "TURN OFF HEAT!"  // start pressed, knob not off
// Cooking: before / after the knob reaches the zone
#define MSG_COOK_PATTY       "COOK PATTY"
#define MSG_FOLLOW_DIAL      "FOLLOW THE DIAL"
// Main message while waiting for the knob to be turned off
#define MSG_TURN_OFF_HEAT_MAIN "TURN OFF HEAT"

// Buzzer PWM duty while sounding. The channel (BUZZER_CHANNEL) comes from
// HardwareInit.h so it always matches the hardware setup.
#define BUZZER_DUTY_ON     50 // 50 percent

// "#allowed strikes" in the result formula. TODO: final value not decided.
#define ALLOWED_STRIKES 5

// Room for the longest message the Message Service keeps (+ '\0')
#define RESULT_MSG_LEN (MS_MAX_MSG_LEN + 1)

/*------------------------------ Module Types -----------------------------*/
typedef enum
{
  InitPState,
  WelcomeState,
  WaitingForPatty,
  Cooking,
  AwaitingSeasoning,
  SeasoningResult,
  AwaitingCheese,
  AwaitingVeggies,
  AwaitingHeatOff,
  AwaitingBuns,
  Result
} GameState_t;

typedef enum
{
  PATTY_LED,
  CHEESE_LED,
  VEGGIES_LED,
  BUNS_LED,
  NUM_LEDS
  // No Seasoning or heat-knob LED on the board
} GameLED_t;

// Ingredients with a scrambled-name prompt (no prompt for seasoning)
typedef enum
{
  ING_PATTY,
  ING_CHEESE,
  ING_VEGGIES,
  ING_BUNS,
  NUM_INGREDIENTS
} Ingredient_t;

/*---------------------------- Module Functions ---------------------------*/
static void EnterWelcomeState(void);
static void EnterResultState(void);
static void AddStrike(void);
static void StartOverallGameTimer(void);
static void StopOverallGameTimer(void);
static void HandleOverallGameTick(void);
static void SetGameProgressServo(uint32_t ElapsedMs);
static void DispenseTreat(void);
static void ClearAllTimers(void);
static void ResetGame(void);
static bool IsGameInProgress(void);
static bool IsUserInteraction(ES_EventType_t EventType);
static void StartGameTimer(uint8_t Num, uint16_t Duration);
static bool IsTimeoutFor(ES_Event_t ThisEvent, uint8_t Num);
static bool IsTokenEvent(ES_EventType_t EventType);
static ES_EventType_t ExpectedTokenEvent(GameState_t State);
static void StartTokenGrace(ES_EventType_t TokenEvent);
static bool IsInTokenGrace(ES_EventType_t TokenEvent);
static void ClearTokenGrace(void);
static void ExpireTokenGrace(void);
static void ShowGameWarning(const char *pMessage);

// Hardware / other-service helpers
static void SetGameState(GameState_t NewState);
static void SetLED(GameLED_t WhichLED, bool On);
static void SetAllLEDsOff(void);
static void BuzzerOn(void);
static void BuzzerOff(void);
static void SetMainMessage(const char *pMessage);
static void ShowIngredientPrompt(Ingredient_t Which);
static void EnterSeasoningWindow(void);
static void EnterCheeseStage(void);
static void ShowEarlyIngredientMessage(void);
static void SeedGameRandom(void);
static uint32_t NextGameRandom(void);
static void EnterVeggiesStage(void);
static void EnterHeatOffStage(void);
static void EnterBunsStage(void);
static void LatchEarlyIngredient(GameLED_t WhichLED);
static void PostHeatSetpoint(uint16_t Setpoint);
static void PostHeatGame(bool Start);
static void PostHeatEvent(ES_EventType_t EventType, uint16_t Param);

/*---------------------------- Module Variables ---------------------------*/
// with the introduction of Gen2, we need a module level Priority variable
static uint8_t MyPriority;
static GameState_t CurrentState = InitPState;
static uint8_t StrikeCount = 0;
static char ResultMsg[RESULT_MSG_LEN];

// Scrambled ingredient names, shown in order (one per stage entry, cycling
// across games; index 0 is the plain reversed word). Each prompt is
// "INSERT: <scramble>".
#define NUM_SCRAMBLES 5
static const char *const Scrambles[NUM_INGREDIENTS][NUM_SCRAMBLES] = {
  {"YTTAP",   "TAPTY",   "ATTYP",   "PYTTA",   "TYPAT"},   // ING_PATTY
  {"ESEEHC",  "HECESE",  "SEECHE",  "EECHSE",  "CEHESE"},  // ING_CHEESE
  {"SEIGGEV", "GEVIGES", "VIGGEES", "EGGVIES", "SEGGIVE"}, // ING_VEGGIES
  {"SNUB",    "NUBS",    "UBNS",    "SUBN",    "NSBU"}     // ING_BUNS
};
// Next scramble to show for each ingredient (starts at 0 on power-up)
static uint8_t NextScramble[NUM_INGREDIENTS];
static char PromptMsg[MS_MAX_MSG_LEN + 1];

// Minimum stage time for Cheese / Veggies (reset on entering either):
// StageTimerDone  - the step timer has run out at least once this stage
// StageIngredientIn - the ingredient was detected before that (latched)
static bool StageTimerDone = false;
static bool StageIngredientIn = false;
// Seasoning window: presses required (random each game) and counted
static uint8_t SeasonTarget = SEASON_MIN_PRESSES;
static uint8_t SeasonCount = 0;
// xorshift32 state for game randomness (seeded at every start press)
static uint32_t GameRandState = 0x6C8E9CF5u;
// ES_Timer_GetTime() value when each timer was last started (see
// StartGameTimer / IsTimeoutFor)
static uint16_t TimerStartTime[NUM_ES_TIMERS];
// Overall game clock: time since G02, and whether the tick is running.
// The flag (not just the stale-timeout check) is needed because a tick
// started up to a second ago can still be queued when the clock stops.
static uint32_t GameElapsedMs = 0;
static bool OverallTimerActive = false;
// Token grace period: the sensor whose token was last accepted
// (ES_NO_EVENT = none) and when (ES_Timer_GetTime()).
static ES_EventType_t GraceToken = ES_NO_EVENT;
static uint16_t GraceStartTime = 0;

/*------------------------------ Module Code ------------------------------*/
/****************************************************************************
 Function
     InitGameService

 Description
     Saves away the priority, and posts the initial ES_INIT event
****************************************************************************/
bool InitGameService(uint8_t Priority)
{
  ES_Event_t ThisEvent;

  MyPriority = Priority;
  CurrentState = InitPState;

  ThisEvent.EventType = ES_INIT;
  if (PostGameService(ThisEvent) == true)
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
     PostGameService
****************************************************************************/
bool PostGameService(ES_Event_t ThisEvent)
{
  return ES_PostToService(MyPriority, ThisEvent);
}

/****************************************************************************
 Function
    RunGameService

 Description
   Implements the general game state machine (G00-G29).
****************************************************************************/
ES_Event_t RunGameService(ES_Event_t ThisEvent)
{
  ES_Event_t ReturnEvent;
  ReturnEvent.EventType = ES_NO_EVENT; // assume no errors

  // Drop stale timeouts (left in the queue from before a restart) here, so
  // nothing below can act on them. See "Stale timeouts" in the header.
  if ((ThisEvent.EventType == ES_TIMEOUT) &&
      !IsTimeoutFor(ThisEvent, (uint8_t)ThisEvent.EventParam))
  {
    DB_printf("Ignored stale timeout on timer %d\r\n", ThisEvent.EventParam);
    return ReturnEvent;
  }

  // The buzzer pulse ends the same way in every state, so handle it first
  if (IsTimeoutFor(ThisEvent, BUZZER_ACTUATION_TIMER))   // G28
  {
    BuzzerOff();
    return ReturnEvent;
  }

  // 20 s with no user interaction during a game -> reset to Welcome
  if (IsTimeoutFor(ThisEvent, INACTIVITY_TIMER))   // G24
  {
    if (IsGameInProgress())
    {
      DB_printf("Inactivity timeout, resetting game\r\n");
      ResetGame();
    }
    return ReturnEvent;
  }

  // Overall game clock tick (servo, 90 s limit), the same in every state
  if (IsTimeoutFor(ThisEvent, OVERALL_GAME_TIMER))   // G29
  {
    HandleOverallGameTick();
    return ReturnEvent;
  }

  // Any user interaction during a game restarts the inactivity window,
  // even if it is not the ingredient the current state is waiting for.
  // The event still falls through to the state machine below.
  if (IsGameInProgress() && IsUserInteraction(ThisEvent.EventType))   // G27
  {
    StartGameTimer(INACTIVITY_TIMER, INACTIVITY_TIME_MS);
  }

  // A strike posted by another service (e.g. the heat service) counts
  // during any active step of the game. It is not user interaction, so it
  // does not restart the inactivity timer.
  if ((ThisEvent.EventType == ES_INCREMENT_STRIKE) && IsGameInProgress())   // G25
  {
    AddStrike();
    return ReturnEvent;
  }

  // Wrong ingredient: an IR token event the current step is not waiting
  // for is a strike in any active step (Cooking and Seasoning expect no
  // token at all). Exception: the sensor whose token was just accepted
  // (grace period). The expected token falls through to the state machine
  // (repeats of it are ignored there).
  if (IsGameInProgress() && IsTokenEvent(ThisEvent.EventType))   // G26
  {
    if (ThisEvent.EventType == ExpectedTokenEvent(CurrentState))
    {
      StartTokenGrace(ThisEvent.EventType);
    }
    else
    {
      if (IsInTokenGrace(ThisEvent.EventType))
      {
        LOG("TOK grace\r\n");
      }
      else
      {
        LOG("WRONG %d\r\n", ThisEvent.EventType);
        AddStrike();
        // A bun before the heat is off gets its own hint
        ShowGameWarning(((CurrentState == AwaitingHeatOff) &&
                         (ThisEvent.EventType == ES_BUN_DETECTED))
                            ? MSG_HEAT_OFF_FIRST : MSG_WRONG_INGREDIENT);
      }
      return ReturnEvent;
    }
  }

  // From here on, only GENERAL_TIMER timeouts are meaningful
  bool StepTimeout = IsTimeoutFor(ThisEvent, GENERAL_TIMER);

  switch (CurrentState)
  {
    case InitPState:
    {
      if (ThisEvent.EventType == ES_INIT)   // G00
      {
        // GPIO, SPI, and display init already happen in main()
        // (HW_InitAll + DM_TakeInitDisplayStep) before the framework starts.
        SetAllLEDsOff();
        BuzzerOff();
        ClearAllTimers();
        StrikeCount = 0;
        EnterWelcomeState();
      }
    }
    break;

    case WelcomeState:
    {
      if ((ThisEvent.EventType == ES_START_PRESS) && !HS_IsHeatOff())   // G01
      {
        // Heat must be off before a game can start: warn, stay in Welcome
        // (no strike, no buzzer: no game is running)
        LOG("G start blocked, heat on\r\n");
        ShowGameWarning(MSG_TURN_OFF_HEAT);
      }
      else if (ThisEvent.EventType == ES_START_PRESS)   // G02
      {
        MS_ClearGameOverride(); // drop a "TURN OFF HEAT!" from a blocked start
        SeedGameRandom();       // start-press time: different every game
        SetLED(PATTY_LED, true);
        StartGameTimer(GENERAL_TIMER, PATTY_TIME_MS);
        StartGameTimer(INACTIVITY_TIMER, INACTIVITY_TIME_MS);
        StartOverallGameTimer();
        PostHeatGame(true); // heat must stay off until cooking (setpoint 0)
        ShowIngredientPrompt(ING_PATTY);
        SetGameState(WaitingForPatty);
      }
    }
    break;

    case WaitingForPatty:
    {
      if (StepTimeout)   // G03
      {
        StartGameTimer(GENERAL_TIMER, PATTY_TIME_MS);
        AddStrike(); // Note this also takes care of the buzzer action
        ShowGameWarning(MSG_TOO_SLOW);
      }
      else if (ThisEvent.EventType == ES_PATTY_DETECTED)   // G04
      {
        ES_Timer_StopTimer(GENERAL_TIMER);
        SetLED(PATTY_LED, false);
        // Cooking challenge: hit the cooking zone (normal heat strikes
        // until then), then free play with a random target, no strikes
        PostHeatEvent(ES_HEAT_COOK_START, HEAT_SETPOINT_COOKING);
        StartGameTimer(GENERAL_TIMER, COOKING_TIME_MS);
        SetMainMessage(MSG_COOK_PATTY);
        SetGameState(Cooking);
      }
    }
    break;

    // Always COOKING_TIME_MS long. The heat service runs the challenge and
    // tells us when the knob reached the zone (ES_HEAT_COOK_HIT).
    case Cooking:
    {
      if (StepTimeout)   // G06
      {
        ES_Timer_StopTimer(GENERAL_TIMER);
        // Back to the fixed cooking setpoint with normal heat rules for
        // seasoning (also ends free play in the heat service)
        PostHeatSetpoint(HEAT_SETPOINT_COOKING);
        EnterSeasoningWindow();
      }
      else if (ThisEvent.EventType == ES_HEAT_COOK_HIT)   // G05
      {
        SetMainMessage(MSG_FOLLOW_DIAL);
      }
    }
    break;

    // Seasoning window: always SEASONING_TIME_MS. Press exactly
    // SeasonTarget times (2-5, random); presses are only counted here.
    case AwaitingSeasoning:
    {
      if (StepTimeout)   // G08: window over, judge the count
      {
        const char *pResult;
        if (SeasonCount == SeasonTarget)
        {
          pResult = MSG_SEASON_NICE;
        }
        else
        {
          AddStrike();
          pResult = (SeasonCount > SeasonTarget) ? MSG_OVERSEASONED
                                                 : MSG_UNDERSEASONED;
        }
        LOG("SEA %u/%u\r\n", (unsigned)SeasonCount, (unsigned)SeasonTarget);
        SetMainMessage(pResult);
        StartGameTimer(GENERAL_TIMER, SEASON_RESULT_MS);
        SetGameState(SeasoningResult);
      }
      else if (ThisEvent.EventType == ES_SEASONING_DETECTED)   // G07
      {
        if (SeasonCount < UINT8_MAX)
        {
          SeasonCount++;
        }
      }
    }
    break;

    // Result of the seasoning window shown for SEASON_RESULT_MS, then cheese
    case SeasoningResult:
    {
      if (StepTimeout)   // G09
      {
        EnterCheeseStage();
      }
    }
    break;

    // Cheese and Veggies are cooking stages (heat setpoint), so they last at
    // least one full step timer: an ingredient detected before the first
    // timeout is latched ("NICE! LET IT COOK!") and the stage ends at that
    // timeout, with no strike. Once the timer has run out (strike), a
    // detection ends the stage right away, as before.
    case AwaitingCheese:
    {
      if (StepTimeout)
      {
        if (StageIngredientIn)   // G13: held the full time, move on
        {
          EnterVeggiesStage();
        }
        else   // G10: no cheese yet
        {
          StartGameTimer(GENERAL_TIMER, CHEESE_TIME_MS);
          AddStrike();
          ShowGameWarning(MSG_TOO_SLOW);
          StageTimerDone = true;
        }
      }
      else if (ThisEvent.EventType == ES_CHEESE_DETECTED)
      {
        if (StageTimerDone)   // G13: late, already waited the full time
        {
          EnterVeggiesStage();
        }
        else
        {
          LatchEarlyIngredient(CHEESE_LED); // G11: early, latch it
        }
      }
      else if ((ThisEvent.EventType == ES_HEAT_ZONE_CHANGED) && StageIngredientIn)   // G12
      {
        ShowEarlyIngredientMessage(); // keep "LET IT COOK" / "CHECK HEAT" live
      }
    }
    break;

    case AwaitingVeggies:
    {
      if (StepTimeout)
      {
        if (StageIngredientIn)   // G17: held the full time, move on
        {
          EnterHeatOffStage();
        }
        else   // G14: no veggies yet
        {
          StartGameTimer(GENERAL_TIMER, VEGGIES_TIME_MS);
          AddStrike();
          ShowGameWarning(MSG_TOO_SLOW);
          StageTimerDone = true;
        }
      }
      else if (ThisEvent.EventType == ES_VEGGIES_DETECTED)
      {
        if (StageTimerDone)   // G17: late, already waited the full time
        {
          EnterHeatOffStage();
        }
        else
        {
          LatchEarlyIngredient(VEGGIES_LED); // G15: early, latch it
        }
      }
      else if ((ThisEvent.EventType == ES_HEAT_ZONE_CHANGED) && StageIngredientIn)   // G16
      {
        ShowEarlyIngredientMessage(); // keep "LET IT COOK" / "CHECK HEAT" live
      }
    }
    break;

    // Heat must be off before buns. No step timer: the heat service gives
    // a strike every 5 s while the knob is up. Its ES_HEAT_OFF_CONFIRMED
    // (knob off for 3 samples) opens the buns step; if the knob is already
    // off this happens right away.
    case AwaitingHeatOff:
    {
      if (ThisEvent.EventType == ES_HEAT_OFF_CONFIRMED)   // G18
      {
        EnterBunsStage();
      }
    }
    break;

    case AwaitingBuns:
    {
      if (StepTimeout)   // G19
      {
        StartGameTimer(GENERAL_TIMER, BUNS_TIME_MS);
        AddStrike();
        ShowGameWarning(MSG_TOO_SLOW);
      }
      else if (ThisEvent.EventType == ES_BUN_DETECTED)   // G20
      {
        EnterResultState();
      }
    }
    break;

    case Result:
    {
      if (IsTimeoutFor(ThisEvent, DISPENSE_DELAY_TIMER))   // G21
      {
        // DISPENSE_DELAY_MS into Result: drop the treat. The score message
        // stays up for the rest of Result.
        DispenseTreat();
      }
      else if (StepTimeout)   // G22
      {
        ClearAllTimers();
        StrikeCount = 0;
        SetMainMessage("");
        EnterWelcomeState();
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

// Every state change goes through here so it shows up in the UART trace
static void SetGameState(GameState_t NewState)
{
  // Same order as GameState_t
  static const char *const StateName[] = {
    "init", "welcome", "wait patty", "cooking", "wait season", "season result",
    "wait cheese", "wait veggies", "wait heat off", "wait bun", "result"};
  if (NewState != CurrentState)
  {
    LOG("G %s\r\n", StateName[NewState]);
  }
  CurrentState = NewState;
}

// Welcome state entry action. Every path back to Welcome (G00, G22,
// G24 inactivity reset) comes through here, so the overall game clock is
// stopped and zeroed here.
static void EnterWelcomeState(void)
{
  StopOverallGameTimer();
  SetMainMessage("Press start button to play");
  SetGameState(WelcomeState);
}

// G09: seasoning done, cheese stage starts (heat setpoint for cheese)
static void EnterCheeseStage(void)
{
  ES_Timer_StopTimer(GENERAL_TIMER);
  StageTimerDone = false;
  StageIngredientIn = false;
  SetLED(CHEESE_LED, true);
  PostHeatSetpoint(HEAT_SETPOINT_CHEESE);
  StartGameTimer(GENERAL_TIMER, CHEESE_TIME_MS);
  ShowIngredientPrompt(ING_CHEESE);
  SetGameState(AwaitingCheese);
}

// G13: cheese stage done, veggies stage starts (heat setpoint for veggies)
static void EnterVeggiesStage(void)
{
  ES_Timer_StopTimer(GENERAL_TIMER);
  StageTimerDone = false;
  StageIngredientIn = false;
  SetLED(CHEESE_LED, false);
  SetLED(VEGGIES_LED, true);
  PostHeatSetpoint(HEAT_SETPOINT_VEGGIES);
  StartGameTimer(GENERAL_TIMER, VEGGIES_TIME_MS);
  ShowIngredientPrompt(ING_VEGGIES);
  SetGameState(AwaitingVeggies);
}

// G17: veggies stage done. Setpoint 0 (heat off from here on); the buns
// step waits until the heat service confirms the knob is off.
static void EnterHeatOffStage(void)
{
  ES_Timer_StopTimer(GENERAL_TIMER);
  SetLED(VEGGIES_LED, false);
  PostHeatSetpoint(0);
  SetMainMessage(MSG_TURN_OFF_HEAT_MAIN);
  SetGameState(AwaitingHeatOff);
}

// G18: heat confirmed off, buns stage starts
static void EnterBunsStage(void)
{
  ES_Timer_StopTimer(GENERAL_TIMER); // not running; stop is harmless
  SetLED(BUNS_LED, true);
  StartGameTimer(GENERAL_TIMER, BUNS_TIME_MS);
  ShowIngredientPrompt(ING_BUNS);
  SetGameState(AwaitingBuns);
}

// Cheese / Veggies ingredient detected before the stage's first timeout:
// remember it (repeats are ignored), turn its LED off, and tell the player
// to keep holding the heat. The step timer keeps running; its timeout ends
// the stage.
static void LatchEarlyIngredient(GameLED_t WhichLED)
{
  if (StageIngredientIn)
  {
    return;
  }
  StageIngredientIn = true;
  SetLED(WhichLED, false);
  ShowEarlyIngredientMessage();
}

// Early cheese / veggies message: "LET IT COOK" if the knob is in this
// stage's OK zone, "CHECK HEAT" if not. Called at insertion and again on
// every ES_HEAT_ZONE_CHANGED for the rest of the stage (same text = no
// restart, so repeats are harmless).
static void ShowEarlyIngredientMessage(void)
{
  SetMainMessage(HS_IsInZone() ? MSG_LET_IT_COOK : MSG_CHECK_HEAT);
}

// G06: cooking done, seasoning window starts. The player must press the
// seasoning button exactly SeasonTarget times (random 2-5) in
// SEASONING_TIME_MS; only presses inside the window count.
static void EnterSeasoningWindow(void)
{
  SeasonTarget = (uint8_t)(SEASON_MIN_PRESSES +
                           (NextGameRandom() %
                            (SEASON_MAX_PRESSES - SEASON_MIN_PRESSES + 1)));
  SeasonCount = 0;
  StartGameTimer(GENERAL_TIMER, SEASONING_TIME_MS);
  snprintf(PromptMsg, sizeof(PromptMsg), "SEASON %u TIMES",
           (unsigned)SeasonTarget);
  SetMainMessage(PromptMsg);
  SetGameState(AwaitingSeasoning);
}

// Mix the start-press time (human timing: effectively random to the ms)
// into the generator; the state carries over between games
static void SeedGameRandom(void)
{
  GameRandState ^= ((uint32_t)ES_Timer_GetTime() << 16) ^ 0x9E3779B9u;
  if (GameRandState == 0)
  {
    GameRandState = 0x6C8E9CF5u; // xorshift must never be 0
  }
  (void)NextGameRandom(); // stir
}

// xorshift32 (Marsaglia)
static uint32_t NextGameRandom(void)
{
  uint32_t x = GameRandState;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  GameRandState = x;
  return x;
}

// G20 actions, also used for G23 (90 s game time limit hits mid-game).
// Turning everything off covers the time-limit case, where any step's
// LED (and heat detection, Cooking..Veggies) may still be on; for G20
// those are already off and repeating them is harmless.
// The overall game clock keeps running through Result.
static void EnterResultState(void)
{
  ES_Timer_StopTimer(GENERAL_TIMER);
  SetAllLEDsOff();
  MS_ClearGameOverride(); // no leftover warning over the score
  ClearTokenGrace();
  PostHeatGame(false); // heat checks end (also ends any cooking window)
  ES_Timer_StopTimer(INACTIVITY_TIMER); // game is over, Result has its own timer
  StartGameTimer(GENERAL_TIMER, END_GAME_TIME_MS);

  // Score = max(0, allowed - actual) out of allowed, shown as a fraction
  unsigned int Score = 0;
  if (StrikeCount < ALLOWED_STRIKES)
  {
    Score = (unsigned int)(ALLOWED_STRIKES - StrikeCount);
  }
  snprintf(ResultMsg, sizeof(ResultMsg),
           (Score > 0) ? "DONE! KRABBY PATTY SCORE: %u/%u ENJOY YOUR TREAT!"
                       : "DONE! KRABBY PATTY SCORE: %u/%u NO TREAT, TRY AGAIN!",
           Score, (unsigned int)ALLOWED_STRIKES);
  SetMainMessage(ResultMsg);
  // A Result (finished or time limit) with a score above 0 dispenses, but
  // only after DISPENSE_DELAY_MS (handled in the Result state). At 0 the
  // delay timer never starts, so nothing dispenses; Result still lasts
  // END_GAME_TIME_MS.
  if (Score > 0)
  {
    StartGameTimer(DISPENSE_DELAY_TIMER, DISPENSE_DELAY_MS);
  }
  SetGameState(Result);
}

// G02: start the overall game clock from 0 (servo at 0 deg)
static void StartOverallGameTimer(void)
{
  GameElapsedMs = 0;
  SetGameProgressServo(GameElapsedMs);
  OverallTimerActive = true;
  StartGameTimer(OVERALL_GAME_TIMER, OVERALL_TICK_MS);
}

// Entering Welcome: clock off and zeroed, servo back to 0 deg
static void StopOverallGameTimer(void)
{
  ES_Timer_StopTimer(OVERALL_GAME_TIMER);
  OverallTimerActive = false;
  GameElapsedMs = 0;
  SetGameProgressServo(GameElapsedMs);
}

// One OVERALL_TICK_MS step of the overall game clock
static void HandleOverallGameTick(void)
{
  if (!OverallTimerActive)
  {
    return; // tick queued before the clock was stopped
  }

  ExpireTokenGrace(); // see IsInTokenGrace (16-bit time wrap)

  GameElapsedMs += OVERALL_TICK_MS;
  if (GameElapsedMs >= OVERALL_GAME_MAX_MS)
  {
    // Full scale: hold the servo at 180 deg until the game enters Welcome
    GameElapsedMs = OVERALL_GAME_MAX_MS;
    OverallTimerActive = false;
  }
  else
  {
    // Restarted here, so each tick also includes the few ms it waited in
    // the queue (well under a second of drift over a 90 s game).
    StartGameTimer(OVERALL_GAME_TIMER, OVERALL_TICK_MS);
  }
  SetGameProgressServo(GameElapsedMs);

  // Time limit: end the game wherever it is. Result then runs its usual
  // 20 s (G22). Checked after the full-scale stop above, so it still fires
  // when GAME_TIME_LIMIT_MS == OVERALL_GAME_MAX_MS.
  if ((GameElapsedMs >= GAME_TIME_LIMIT_MS) && IsGameInProgress())   // G23
  {
    DB_printf("Game time limit reached, going to Result\r\n");
    EnterResultState();
  }
}

// Timer_Servo: 0 deg at 0 ms, 180 deg at OVERALL_GAME_MAX_MS, linear in
// between (2 deg per 1 s tick at 90 s, rounded to whole degrees). ServoService
// turns the angle into a pulse width.
static void SetGameProgressServo(uint32_t ElapsedMs)
{
  if (ElapsedMs > OVERALL_GAME_MAX_MS)
  {
    ElapsedMs = OVERALL_GAME_MAX_MS;
  }
  ES_Event_t ServoEvent;
  ServoEvent.EventType = ES_SERVO_TIMER_SET;
  ServoEvent.EventParam = (uint16_t)(((ElapsedMs * SERVO_MAX_ANGLE) +
                                      (OVERALL_GAME_MAX_MS / 2)) /
                                     OVERALL_GAME_MAX_MS);
  if (!PostServoService(ServoEvent))
  {
    DB_printf("SetGameProgressServo: failed to post to ServoService\r\n");
  }
}

// G21, 10 s into Result: ServoService runs the dispenser claw (push, return)
static void DispenseTreat(void)
{
  ES_Event_t DispenseEvent;
  DispenseEvent.EventType = ES_DISPENSE_TREAT;
  DispenseEvent.EventParam = 0;
  if (!PostServoService(DispenseEvent))
  {
    DB_printf("DispenseTreat: failed to post to ServoService\r\n");
  }
}

// Common strike action for G03, G08, G10, G14, G19, G26 and heat strikes (G25)
static void AddStrike(void)
{
  StrikeCount++;
  BuzzerOn();
  StartGameTimer(BUZZER_ACTUATION_TIMER, BUZZER_PULSE_MS);
  LOG("STR %d\r\n", StrikeCount);
}

static void ClearAllTimers(void)
{
  ES_Timer_StopTimer(GENERAL_TIMER);
  ES_Timer_StopTimer(INACTIVITY_TIMER);
  ES_Timer_StopTimer(BUZZER_ACTUATION_TIMER);
  ES_Timer_StopTimer(DISPENSE_DELAY_TIMER); // no late dispense after a reset
  BuzzerOff(); // stopping the buzzer timer early would leave the buzzer on
}

// Inactivity reset: abandon the current game from any active step
static void ResetGame(void)
{
  ClearAllTimers();
  SetAllLEDsOff();
  MS_ClearGameOverride();
  ClearTokenGrace();
  PostHeatGame(false); // heat checks run for the whole game
  StrikeCount = 0;
  EnterWelcomeState();
}

// True from Waiting for Patty through Awaiting Buns
static bool IsGameInProgress(void)
{
  return (CurrentState != InitPState) && (CurrentState != WelcomeState) &&
         (CurrentState != Result);
}

// Events that come from the player (not from timers or other services).
// ES_HEAT_KNOB_MOVED is posted by the heat service, but only when the
// player turns the knob (and only while heat detection is enabled).
static bool IsUserInteraction(ES_EventType_t EventType)
{
  switch (EventType)
  {
    case ES_START_PRESS:
    case ES_PATTY_DETECTED:
    case ES_SEASONING_DETECTED:
    case ES_CHEESE_DETECTED:
    case ES_VEGGIES_DETECTED:
    case ES_BUN_DETECTED:
    case ES_HEAT_KNOB_MOVED:
      return true;
    default:
      return false;
  }
}

// Start (or restart) a framework timer and remember when, so IsTimeoutFor
// can tell a real expiry from a stale one. Use this instead of calling
// ES_Timer_InitTimer directly anywhere in this service.
static void StartGameTimer(uint8_t Num, uint16_t Duration)
{
  if (ES_Timer_InitTimer(Num, Duration) != ES_Timer_OK)
  {
    DB_printf("StartGameTimer: timer %d failed to start\r\n", Num);
  }
  if (Num < NUM_ES_TIMERS)
  {
    TimerStartTime[Num] = ES_Timer_GetTime();
  }
}

// True only for a real expiry of timer Num: an ES_TIMEOUT from that timer
// that arrives at least MIN_TIMEOUT_AGE_MS after it was last started.
// The tick count is 16 bits and wraps every 65.5 s; unsigned subtraction
// still gives the right elapsed time because every timer here is < 65.5 s.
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

/*------------------------- Wrong-ingredient helpers ----------------------*/

// The four IR token sensors (the seasoning switch is not a token)
static bool IsTokenEvent(ES_EventType_t EventType)
{
  return (EventType == ES_PATTY_DETECTED) || (EventType == ES_CHEESE_DETECTED) ||
         (EventType == ES_VEGGIES_DETECTED) || (EventType == ES_BUN_DETECTED);
}

// The one token each step waits for. ES_NO_EVENT for steps that expect no
// token (Cooking, Awaiting Seasoning) and for non-game states.
static ES_EventType_t ExpectedTokenEvent(GameState_t State)
{
  switch (State)
  {
    case WaitingForPatty: return ES_PATTY_DETECTED;
    case AwaitingCheese:  return ES_CHEESE_DETECTED;
    case AwaitingVeggies: return ES_VEGGIES_DETECTED;
    case AwaitingBuns:    return ES_BUN_DETECTED;
    default:              return ES_NO_EVENT;
  }
}

// An expected token was accepted: start its sensor's grace period
static void StartTokenGrace(ES_EventType_t TokenEvent)
{
  GraceToken = TokenEvent;
  GraceStartTime = ES_Timer_GetTime();
}

// True if TokenEvent is from the sensor accepted less than TOKEN_GRACE_MS
// ago. ES_Timer_GetTime() is 16 bits and wraps every 65.5 s, so an old
// grace could look new again; ExpireTokenGrace() on every 1 s game clock
// tick clears it long before that.
static bool IsInTokenGrace(ES_EventType_t TokenEvent)
{
  if ((GraceToken == ES_NO_EVENT) || (TokenEvent != GraceToken))
  {
    return false;
  }
  return ((uint16_t)(ES_Timer_GetTime() - GraceStartTime) < TOKEN_GRACE_MS);
}

static void ClearTokenGrace(void)
{
  GraceToken = ES_NO_EVENT;
}

// Forget a grace period that has run out
static void ExpireTokenGrace(void)
{
  if ((GraceToken != ES_NO_EVENT) && !IsInTokenGrace(GraceToken))
  {
    ClearTokenGrace();
  }
}

// Non-heat warning over everything (MessageService game override). The
// main message underneath is unchanged and comes back afterwards.
// MessageService traces it ("GOV <text>"), so no extra log line here.
static void ShowGameWarning(const char *pMessage)
{
  MS_RequestGameOverride(pMessage);
}

/*----------------------- Hardware / service helpers ----------------------*/

// LEDs are active HIGH (pin -> resistor -> LED -> GND); pins and their
// output direction are set up in InitDigitalPins() in HardwareInit.c
static void SetLED(GameLED_t WhichLED, bool On)
{
  // Trace only real changes (SetAllLEDsOff runs on every reset). Patty and
  // Cheese are traced even in UART_DEBUG_MODE, where their pins are the UART.
  static const char *const LEDName[NUM_LEDS] = {"patty", "cheese", "veggies", "bun"};
  static bool LEDIsOn[NUM_LEDS]; // all start OFF (InitDigitalPins)
  if ((WhichLED < NUM_LEDS) && (LEDIsOn[WhichLED] != On))
  {
    LEDIsOn[WhichLED] = On;
    LOG("LED %s %d\r\n", LEDName[WhichLED], On ? 1 : 0);
  }

  switch (WhichLED)
  {
    case PATTY_LED:
#if (0 == UART_DEBUG_MODE)
      LATBbits.LATB6 = On; // RB6 (pin 15), Patty_LED
#endif // in UART debug mode RB6 is U1RX, so leave it alone
      break;
    case CHEESE_LED:
#if (0 == UART_DEBUG_MODE)
      LATBbits.LATB7 = On; // RB7 (pin 16), Cheese_LED
#endif // in UART debug mode RB7 is U1TX, so leave it alone
      break;
    case VEGGIES_LED:
      LATBbits.LATB9 = On; // RB9 (pin 18), D8 Veggies_LED
      break;
    case BUNS_LED:
      LATBbits.LATB8 = On; // RB8 (pin 17), D9 Bun_LED
      break;
    default:
      break;
  }
}

static void SetAllLEDsOff(void)
{
  for (GameLED_t i = PATTY_LED; i < NUM_LEDS; i++)
  {
    SetLED(i, false);
  }
}

// The buzzer is OC5 -> RB13 -> U1 (74ACT244) -> BZ1, an active piezo buzzer
// (it makes its own tone), on its own timer (Timer3). HW_InitAll() sets the
// PWM frequency (BUZZER_FREQ_HZ) and starts the channel at 0% duty (silent),
// so on/off is just a duty-cycle change.
// Buzzer state, only for the trace (log changes, not every BuzzerOff call)
static bool BuzzerIsOn = false;

static void BuzzerOn(void)
{
  if (!BuzzerIsOn)
  {
    BuzzerIsOn = true;
    LOG("BZ 1\r\n");
  }
  // BZ1 is an active buzzer: the PWM only switches its supply on and off
  // (BUZZER_DUTY_ON of the time); the pitch is set by the buzzer itself.
  // Timer3 only drives the buzzer, so the servos on Timer2 are unaffected.
  if (!PWMOperate_SetDutyOnChannel(BUZZER_DUTY_ON, BUZZER_CHANNEL))
  {
    DB_printf("BuzzerOn: illegal PWM channel or duty\r\n");
  }
}

static void BuzzerOff(void)
{
  if (BuzzerIsOn)
  {
    BuzzerIsOn = false;
    LOG("BZ 0\r\n");
  }
  // 0% duty holds RB13 low, so BZ1 gets no drive (buzzer silent)
  if (!PWMOperate_SetDutyOnChannel(0, BUZZER_CHANNEL))
  {
    DB_printf("BuzzerOff: illegal PWM channel\r\n");
  }
}

static void SetMainMessage(const char *pMessage)
{
  // MessageService copies the string, so pMessage only has to be valid for
  // the duration of this call. A pointer would not fit in the 16-bit
  // EventParam, so this is a direct function call instead of an event.
  LOG("MSG %s\r\n", (pMessage != NULL) ? pMessage : "");
  MS_SetMessage(pMessage);
}

// Stage entry for an ingredient (G02, G09, G13, G18): show the next
// scramble for it as the main message. Called once per stage, so the same
// scramble stays up through that stage's timeouts (strike self-transitions).
static void ShowIngredientPrompt(Ingredient_t Which)
{
  if (Which >= NUM_INGREDIENTS)
  {
    return;
  }
  snprintf(PromptMsg, sizeof(PromptMsg), "INSERT: %s",
           Scrambles[Which][NextScramble[Which]]);
  NextScramble[Which] = (uint8_t)((NextScramble[Which] + 1) % NUM_SCRAMBLES);
  SetMainMessage(PromptMsg);
}

// Heat setpoint for the stage that is starting, in knob counts
// (HEAT_SETPOINT_* in HeatService.h): G06 cooking, G09 cheese, G13
// veggies. 0 at G17 = heat must be off. (G04 uses ES_HEAT_COOK_START.)
static void PostHeatSetpoint(uint16_t Setpoint)
{
  if (Setpoint > 0)
  {
    PostHeatEvent(ES_HEAT_DETECTION_ENABLE, Setpoint);
  }
  else
  {
    PostHeatEvent(ES_HEAT_DETECTION_DISABLE, 0);
  }
}

// Heat checks for the whole game: true at G02, false on Result / reset.
// On end the heat service also clears any heat warning on the display.
static void PostHeatGame(bool Start)
{
  PostHeatEvent(Start ? ES_HEAT_GAME_START : ES_HEAT_GAME_END, 0);
}

static void PostHeatEvent(ES_EventType_t EventType, uint16_t Param)
{
  ES_Event_t NewEvent;
  NewEvent.EventType = EventType;
  NewEvent.EventParam = Param;
  if (!PostHeatService(NewEvent))
  {
    DB_printf("PostHeatEvent: failed to post to HeatService\r\n");
  }
}

/*------------------------------ End of file ------------------------------*/
