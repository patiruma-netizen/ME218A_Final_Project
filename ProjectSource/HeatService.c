/****************************************************************************
 Module
   HeatService.c

 Description
   Samples the heat knob (RV1 potentiometer on AN12) all the time and,
   while a game runs, applies the heat rules. Follows
   Documentation/state_diagrams_v2.html, Heat tab (transitions H00-H16;
   the "// Hxx" tags in the code match it):

     H00        init -> Idle (sampling starts and never stops)
     H02        Idle -> Goldilocks on ES_HEAT_GAME_START (setpoint 0)
     H03 / H06  Goldilocks -> Too low / Too high (LH / HH timer starts)
     H05 / H08  Too low / Too high -> Goldilocks (timer stops, warning off)
     H09 / H10  Too low <-> Too high directly (skips Goldilocks)
     H04 / H07  LH / HH timer expires: strike + warning, timer restarts
     H11        cook phase "hit": 3 samples in the zone -> free play
     H12        free play: new random target every 40 samples (2 s)
     H13        next ENABLE / DISABLE ends free play -> Goldilocks
     H14        any game state -> Idle on ES_HEAT_GAME_END
     H15        new setpoint (ENABLE / DISABLE / COOK_START)
     H16 / H01  knob sample every HEAT_SAMPLE_PERIOD_MS (game / Idle)
   Free play is the CookPhase variable (COOK_FOLLOW), not a HeatState_t
   value; the diagram draws it as its own "Cooking free play" state.

   The general game service runs the checks for the whole game:
     ES_HEAT_GAME_START (game G02)          Idle -> Goldilocks, setpoint 0
     ES_HEAT_COOK_START (game G04)          cooking setpoint + challenge
     ES_HEAT_DETECTION_ENABLE (G06/G09/G13) setpoint -> that stage's setpoint
     ES_HEAT_DETECTION_DISABLE (game G17)   setpoint -> 0
     ES_HEAT_GAME_END (G20 / G23 / G24)     any state -> Idle
   Cooking challenge: like ENABLE with the cooking setpoint, normal rules
   ("hit" phase) until the knob is in the zone for COOK_HIT_SAMPLES samples.
   Then "follow" (free play): ES_HEAT_COOK_HIT to the game, and the target
   jumps to a random value every 2 s (Setpoint dial shows it) with no
   zones, timers, strikes or warnings. The next ENABLE / DISABLE (game G06)
   ends it and the normal rules continue.
   With setpoint 0 the heat must be off: knob above HEAT_OFF_BAND is
   "too high", and HH_TIME_MS there gives a strike + "TURN OFF HEAT!".
   The knob is sampled all the time, so the Current Temp dial follows it
   even in Idle (no zones / strikes there).

 How temperature changes are detected
   There are no separate "temperature crossed a threshold" events. While
   enabled, the service reads the knob every HEAT_SAMPLE_PERIOD_MS (on
   HEAT_POTENTIOMETER_TIMER), sorts the reading into a zone (low /
   Goldilocks / high), and compares it with the current state. Handling one
   sample at a time gives the crossing policy from the diagram (page 3)
   directly:
     - transitions are decided from the state before the sample
     - Too low + sample above high  -> H09 only (not H05 then H06)
     - Too high + sample below low  -> H10 only (not H08 then H03)

 Timers
   HEAT_POTENTIOMETER_TIMER - knob sampling period
   LOW_HEAT_TIMER  (LH)     - time allowed in "too low" before a strike
   HIGH_HEAT_TIMER (HH)     - time allowed in "too high" before a strike
   Timers go through StartHeatTimer / IsTimeoutFor (same stale-timeout
   guard as GeneralGameService.c), because LH/HH are stopped and restarted
   on threshold crossings and a timeout may already be queued.

 Strikes and buzzer
   The diagram's "Increment strike count" + "Buzzer sounds for 0.5 s" are
   ONE action here: post ES_INCREMENT_STRIKE to the game service. The game
   service's AddStrike() counts the strike and sounds the buzzer, so the
   buzzer keeps a single owner. Do not drive the buzzer from this service.

 ---------------------------------------------------------------------------
 STILL TO DO (this module)
 ---------------------------------------------------------------------------
   - ReadHeatLevel(): check knob direction on hardware (HEAT_KNOB_REVERSED)
   - HEAT_ZONE_HALF_WIDTH (100) and HEAT_HYSTERESIS (12, cooking
     setpoints only, see ClassifyHeat): tune on hardware
   - Temperature labels for the dials (count -> angle is fixed linear)

 Dials (ServoService.c)
   Every sample updates the Setpoint (Temperature_Zone) dial when the
   desired setpoint changes, and the Current Temp dial when the knob has
   moved CURRENT_TEMP_TOLERANCE counts. The Current Temp dial is forced
   at ES_INIT; the Setpoint dial at game start and at game end (0 deg).
 ---------------------------------------------------------------------------
****************************************************************************/
/*----------------------------- Include Files -----------------------------*/
// This module
#include "HeatService.h"

// Hardware
#include <xc.h>

// Event & Services Framework
#include "ES_Configure.h"
#include "ES_Framework.h"
#include "dbprintf.h"
#include "DebugLog.h"

// Strikes are counted (and the buzzer sounded) by the game service
#include "GeneralGameService.h"

// Heat warnings are shown by the display controller
#include "MessageService.h"

// Setpoint and Current Temp dials
#include "ServoService.h"

// ADC library (heat knob). Not on the include path, so use a relative path
// (same as HardwareInit.c)
#include "../PIC32_AD_Lib/PIC32_AD_Lib.h"

/*----------------------------- Module Defines ----------------------------*/
// Framework timer tick is 1 ms (ES_Timer_RATE_1mS in main.c)
#define LH_TIME_MS            5000 // diagram page 3
#define HH_TIME_MS            5000 // diagram page 3
#define HEAT_SAMPLE_PERIOD_MS   50 // TODO: tune; how often the knob is read

// Heat knob ADC (AN12 / RB12, scanned by HardwareInit.c)
#define ADC_MAX_COUNT         1023 // 10-bit converter
#define ADC_MAX_SCAN_CHANNELS    8 // PIC32_AD_Lib limit (2 x 8-word buffers)
#define HEAT_POT_RESULT_INDEX    0 // AN12 is the lowest (only) scanned ANx
// 1 = knob reads backwards (turning toward "hot" lowers the reading)
#define HEAT_KNOB_REVERSED       0
// 0 = RV1 not connected yet: a floating AN12 reads random values, which
// would give random heat strikes while cooking. ReadHeatLevel() then
// returns the setpoint (always Goldilocks: no strikes, no warnings).
#define HEAT_KNOB_WIRED          1

// The knob is sampled all the time so the Current Temp dial always follows
// it. Zones, strikes, warnings and knob-interaction events only happen
// while a game is running (ES_HEAT_GAME_START .. ES_HEAT_GAME_END).

// Turning the knob counts as user interaction (ES_HEAT_KNOB_MOVED to the
// game, which restarts its inactivity timer) once it moves this many
// counts from where it was at enable / the last post. 20 counts ~ 2% of
// full scale, well above ADC noise, so an untouched knob never counts.
#define KNOB_INTERACTION_DELTA  20

// Knob trace for testing: 1 = print "POT <counts> <zone>" when heat
// detection is enabled and whenever the knob then moves at least
// POT_TRACE_DELTA counts. 0 = no trace.
#define HEAT_KNOB_TRACE          1
#define POT_TRACE_DELTA          8 // ~0.8% of full scale; filters ADC noise

// Heat scale: everything (knob, setpoint, zone) is in knob counts 0-1023.
// One scale maps onto the dials: count -> angle is linear, 0 -> 0 deg,
// ADC_MAX_COUNT -> 180 deg (HeatLevelToAngle). A temperature label for
// the dial faces can be chosen later without changing the code.
//
// Setpoint profile: 0 (off) -> per-stage cooking setpoints
// (HEAT_SETPOINT_COOKING / _CHEESE / _VEGGIES in HeatService.h, sent by
// the game) -> 0 (off). GetDesiredSetpoint() is read on every sample.
// Setpoint outside the cooking window (game start .. patty, and after
// veggies): heat must be off. With this setpoint the zones are
// Goldilocks = knob <= HEAT_OFF_BAND, Too high = anything above
// (Too low cannot happen).
#define HEAT_SETPOINT_OFF        0
// Knob counts that still count as "off" (30 ~ 3% / ~5 deg), so ADC noise
// at the end stop never reads as "on"
#define HEAT_OFF_BAND           30
// Consecutive samples at or below HEAT_OFF_BAND before the knob counts as
// confirmed off (HS_IsHeatOff, ES_HEAT_OFF_CONFIRMED). 3 x 50 ms = 150 ms,
// so a knob just swinging past 0 does not count.
#define HEAT_OFF_CONFIRM_SAMPLES 3

// Cooking challenge (ES_HEAT_COOK_START). Phase "hit": the knob must be in
// the zone for this many samples in a row (3 x 50 ms = 150 ms).
#define COOK_HIT_SAMPLES         3
// Phase "follow" (free play): a new random target every this many samples
// (40 x 50 ms = 2 s), anywhere in COOK_TARGET_MIN..MAX, at least
// COOK_MIN_JUMP away from the previous one (150 counts ~ 26 deg on the
// Setpoint dial). MIN keeps the target's OK band clear of "off" (0-30).
#define COOK_JUMP_SAMPLES       40
#define COOK_TARGET_MIN        140
#define COOK_TARGET_MAX        920
#define COOK_MIN_JUMP          150
// Goldilocks zone = setpoint +/- this. 100 keeps the stages' OK bands
// apart, so the knob must be turned at every stage change:
//   Cooking 739: 639-839   Cheese 512: 412-612   Veggies 284: 184-384
//   (gaps 27 and 28 counts; "off" is 0-30)
// Must stay below half the setpoint spacing (227/2) minus HEAT_HYSTERESIS,
// or neighbouring bands overlap again.
#define HEAT_ZONE_HALF_WIDTH   100

// Current Temp servo: only send a new angle when the knob has moved at
// least this many counts since the last one sent (10 counts ~ 1.8 deg),
// so ADC noise does not jitter the servo or flood ServoService's queue.
#define CURRENT_TEMP_TOLERANCE  10

// Hysteresis (cooking setpoints only, see ClassifyHeat): to LEAVE the zone
// the heat state is in, the reading must go this many counts past that
// zone's edge. Stops ADC noise / a knob parked on an edge from flipping
// the zone back and forth (which restarted the LH/HH timer each time and
// could hide a penalty). 12 counts ~ 1.2% of full scale, ~2 deg on the
// dial. Must stay below half the gap between neighbouring stages' OK
// bands, or a stage change could leave the knob "OK" for the old setpoint.
// 0 = no hysteresis (exactly the diagram).
#define HEAT_HYSTERESIS        12

// Stale-timeout guard, same idea as GeneralGameService.c. Must stay well
// below the shortest timer here (HEAT_SAMPLE_PERIOD_MS).
#define MIN_TIMEOUT_AGE_MS      10

#define NUM_ES_TIMERS           16 // framework timers 0-15

/*------------------------------ Module Types -----------------------------*/
typedef enum
{
  HeatInitPState,
  HeatIdle,
  TempTooLow,
  Goldilocks,
  TempTooHigh
} HeatState_t;

// Zone that a single knob reading falls in
typedef enum
{
  ZONE_LOW,
  ZONE_GOLDILOCKS,
  ZONE_HIGH
} HeatZone_t;

/*---------------------------- Module Functions ---------------------------*/
static void SetHeatState(HeatState_t NewState);
static uint16_t LevelChange(uint16_t A, uint16_t B);
static void CheckKnobInteraction(uint16_t Level);
static void TraceHeatLevel(uint16_t Level, bool Force);
static void StopAllHeatTimers(void);
static void AddHeatStrike(void);
static void StartHeatTimer(uint8_t Num, uint16_t Duration);
static bool IsTimeoutFor(ES_Event_t ThisEvent, uint8_t Num);
static void CheckHeatOffConfirmed(void);
static void EnterCookFollow(void);
static uint16_t NextCookTarget(uint16_t Previous);
static void SeedRandom(void);
static uint32_t NextRandom(void);

// Knob reading, zones, heat warnings
static uint16_t ReadHeatLevel(void);
static HeatZone_t ClassifyHeat(uint16_t Reading);
static void RequestHeatOverride(const char *pMessage);
static void ClearHeatOverride(void);

// Setpoint / Current Temp dials (ServoService)
static uint16_t GetDesiredSetpoint(void);
static void UpdateSetpoint(bool Force);
static void UpdateCurrentTemp(uint16_t Level, bool Force);
static uint16_t HeatLevelToAngle(uint16_t Level);
static void PostServoAngle(ES_EventType_t ServoEvent, uint16_t Angle);

/*---------------------------- Module Variables ---------------------------*/
// with the introduction of Gen2, we need a module level Priority variable
static uint8_t MyPriority;
static HeatState_t CurrentState = HeatInitPState;
// ES_Timer_GetTime() value when each timer was last started
static uint16_t TimerStartTime[NUM_ES_TIMERS];
// Setpoint in use (knob counts); the zone is centred on it
static uint16_t DesiredSetpoint = HEAT_SETPOINT_OFF;
// Inside the cooking window (ES_HEAT_DETECTION_ENABLE .. _DISABLE)
// Setpoint for the current cooking stage (from ES_HEAT_DETECTION_ENABLE),
// HEAT_SETPOINT_OFF outside the cooking window
static uint16_t CookingSetpoint = HEAT_SETPOINT_OFF;
// Knob reading last sent to the Current Temp servo
static uint16_t LastReportedLevel = 0;
// Knob reading at the last ES_HEAT_KNOB_MOVED (or at enable)
static uint16_t LastInteractionLevel = 0;
// Consecutive samples with the knob off (capped at HEAT_OFF_CONFIRM_SAMPLES)
static uint8_t OffSampleCount = 0;
// ES_HEAT_OFF_CONFIRMED already posted for this heat-off phase. Reset on
// game start and on every setpoint change. Until it is set, "too high"
// strikes with setpoint 0 come without the "TURN OFF HEAT!" warning (the
// game shows "TURN OFF HEAT" as its main message in that case).
static bool HeatOffConfirmed = false;

// Cooking challenge (ES_HEAT_COOK_START .. next ENABLE / DISABLE / end)
typedef enum
{
  COOK_OFF,    // not cooking: normal rules (setpoint from the game)
  COOK_HIT,    // cooking, knob not yet in the zone: normal rules
  COOK_FOLLOW  // free play: random target, no strikes or warnings
} CookPhase_t;
static CookPhase_t CookPhase = COOK_OFF;
static uint8_t CookHitCount = 0;        // samples in a row in the zone
static uint16_t FollowSetpoint = 0;     // current random target
static uint8_t FollowSampleCount = 0;   // samples since the last jump
static uint32_t RandState = 0x2545F491; // xorshift32 state, never 0

/*------------------------------ Module Code ------------------------------*/
/****************************************************************************
 Function
     InitHeatService

 Description
     Saves away the priority, and posts the initial ES_INIT event
****************************************************************************/
bool InitHeatService(uint8_t Priority)
{
  ES_Event_t ThisEvent;

  MyPriority = Priority;
  CurrentState = HeatInitPState;

  ThisEvent.EventType = ES_INIT;
  if (PostHeatService(ThisEvent) == true)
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
     PostHeatService
****************************************************************************/
bool PostHeatService(ES_Event_t ThisEvent)
{
  return ES_PostToService(MyPriority, ThisEvent);
}

/****************************************************************************
 Function
    RunHeatService

 Description
   Implements the heat state machine (H00-H16).
****************************************************************************/
ES_Event_t RunHeatService(ES_Event_t ThisEvent)
{
  ES_Event_t ReturnEvent;
  ReturnEvent.EventType = ES_NO_EVENT; // assume no errors

  // Drop stale timeouts (left in the queue from before a restart)
  if ((ThisEvent.EventType == ES_TIMEOUT) &&
      !IsTimeoutFor(ThisEvent, (uint8_t)ThisEvent.EventParam))
  {
    return ReturnEvent;
  }

  bool GameActive = (CurrentState != HeatInitPState) &&
                    (CurrentState != HeatIdle);

  // Setpoint stage change, H15 (game G06 / G09 / G13: ENABLE with the stage's
  // setpoint in EventParam; G17: DISABLE = off). The knob is re-read right
  // away (below) so the zone states follow the new setpoint before any
  // LH/HH timeout can act on the old one, and a LH/HH timer that is still
  // running restarts, so every stage gives a full LH/HH time to adjust.
  // Accepted in Idle too, so the stored setpoint is always right.
  // ES_HEAT_COOK_START (game G04) is the same as ENABLE, but starts the
  // cooking challenge: phase "hit" (normal rules until the knob is in the
  // zone for COOK_HIT_SAMPLES samples), then phase "follow" (random target,
  // no strikes; see EnterCookFollow). Any ENABLE / DISABLE ends it (H13).
  uint16_t OldDesired = GetDesiredSetpoint();
  if ((ThisEvent.EventType == ES_HEAT_DETECTION_ENABLE) ||
      (ThisEvent.EventType == ES_HEAT_DETECTION_DISABLE) ||
      (ThisEvent.EventType == ES_HEAT_COOK_START))
  {
    uint16_t NewSetpoint = (ThisEvent.EventType == ES_HEAT_DETECTION_DISABLE)
                               ? HEAT_SETPOINT_OFF : ThisEvent.EventParam;
    if (NewSetpoint > ADC_MAX_COUNT)
    {
      NewSetpoint = ADC_MAX_COUNT;
    }
    CookingSetpoint = NewSetpoint;
    if (ThisEvent.EventType == ES_HEAT_COOK_START)
    {
      CookPhase = COOK_HIT;
      CookHitCount = 0;
      LOG("H cook hit\r\n");
    }
    else
    {
      CookPhase = COOK_OFF; // leaving free play goes back to normal rules
    }
  }
  // Compared on the setpoint actually in use, so leaving free play (random
  // target -> fixed setpoint) counts as a change even if CookingSetpoint
  // itself did not change
  bool SetpointChanged = (GetDesiredSetpoint() != OldDesired);
  if (SetpointChanged)
  {
    LOG("H sp %u\r\n", GetDesiredSetpoint());
    HeatOffConfirmed = false; // new phase: report "off" again if it applies
  }

  // Game over (Result or reset), H14: the same in every game state, so handle
  // them once for every active state. The knob keeps being sampled, so the
  // Current Temp dial keeps following it.
  if ((ThisEvent.EventType == ES_HEAT_GAME_END) && GameActive)
  {
    ES_Timer_StopTimer(LOW_HEAT_TIMER);   // stop + reset LH and HH
    ES_Timer_StopTimer(HIGH_HEAT_TIMER);
    ClearHeatOverride();                  // Message diagram M06
    CookingSetpoint = HEAT_SETPOINT_OFF;
    CookPhase = COOK_OFF;
    UpdateSetpoint(true);                 // Setpoint dial back to 0 deg
    SetHeatState(HeatIdle);
    return ReturnEvent;
  }

  // The knob is sampled all the time (from ES_INIT; H16, H01 in Idle). Each sample:
  //   1. moves the Current Temp dial if the knob moved past the tolerance
  //      (always, even with no game running)
  //   2. refreshes the setpoint (moves the Setpoint dial if it changed)
  // and, only while a game is running:
  //   3. tells the game if the player turned the knob (inactivity timer)
  //   4. traces it to the UART (HEAT_KNOB_TRACE)
  //   5. classifies against the (new) setpoint; the zone drives the
  //      threshold transitions (H03, H05, H06, H08, H09, H10) below
  bool SampleTimeout = IsTimeoutFor(ThisEvent, HEAT_POTENTIOMETER_TIMER) &&
                       (CurrentState != HeatInitPState);
  bool NewSample = (SampleTimeout || SetpointChanged) && GameActive;
  HeatZone_t Zone = ZONE_GOLDILOCKS;
  if (SampleTimeout)
  {
    StartHeatTimer(HEAT_POTENTIOMETER_TIMER, HEAT_SAMPLE_PERIOD_MS); // next sample
  }
  // Free play (H12): a new random target every COOK_JUMP_SAMPLES samples. Done
  // before the sample is handled, so UpdateSetpoint() below moves the
  // Setpoint dial on this same sample.
  if (SampleTimeout && GameActive && (CookPhase == COOK_FOLLOW) &&
      (++FollowSampleCount >= COOK_JUMP_SAMPLES))
  {
    FollowSampleCount = 0;
    FollowSetpoint = NextCookTarget(FollowSetpoint);
    LOG("H tgt %u\r\n", FollowSetpoint);
  }
  if (SampleTimeout || SetpointChanged)
  {
    uint16_t Level = ReadHeatLevel();
    UpdateCurrentTemp(Level, false);
    UpdateSetpoint(false);
    // "Off" filter: only real periodic samples count toward the
    // HEAT_OFF_CONFIRM_SAMPLES in a row (a setpoint-change re-read does not)
    if (SampleTimeout)
    {
      if (Level > HEAT_OFF_BAND)
      {
        OffSampleCount = 0;
      }
      else if (OffSampleCount < HEAT_OFF_CONFIRM_SAMPLES)
      {
        OffSampleCount++;
      }
    }
    if (GameActive)
    {
      CheckKnobInteraction(Level);
      TraceHeatLevel(Level, SetpointChanged);
      Zone = ClassifyHeat(Level);
      CheckHeatOffConfirmed();
    }
  }

  // Cooking challenge, phase "hit" (H11): the knob must be in the zone for
  // COOK_HIT_SAMPLES periodic samples in a row (normal strikes and warnings
  // until then). Then free play starts.
  if ((CookPhase == COOK_HIT) && SampleTimeout && GameActive)
  {
    CookHitCount = (Zone == ZONE_GOLDILOCKS) ? (uint8_t)(CookHitCount + 1) : 0;
    if (CookHitCount >= COOK_HIT_SAMPLES)
    {
      EnterCookFollow();
    }
  }
  // Free play: no zones, no LH/HH timers, no strikes, no warnings. The
  // state stays Goldilocks; the next ENABLE / DISABLE ends free play and
  // the normal rules pick up from there on the next sample.
  if (CookPhase == COOK_FOLLOW)
  {
    return ReturnEvent;
  }

  // Stage change: restart a LH/HH timer that is running, so the player
  // gets the full time for the new setpoint. If the new zone moves the
  // state (below), that transition stops / starts the timers as usual.
  if (SetpointChanged && GameActive)
  {
    if (CurrentState == TempTooLow)
    {
      StartHeatTimer(LOW_HEAT_TIMER, LH_TIME_MS);
    }
    else if (CurrentState == TempTooHigh)
    {
      StartHeatTimer(HIGH_HEAT_TIMER, HH_TIME_MS);
    }
  }

  switch (CurrentState)
  {
    case HeatInitPState:
    {
      if (ThisEvent.EventType == ES_INIT)   // H00
      {
        StopAllHeatTimers();
        CookingSetpoint = HEAT_SETPOINT_OFF;
        // Start sampling for good: the Current Temp dial always follows
        // the knob, game or not. The Setpoint dial stays at 0 deg
        // (ServoService parks every servo at init).
        StartHeatTimer(HEAT_POTENTIOMETER_TIMER, HEAT_SAMPLE_PERIOD_MS);
        UpdateCurrentTemp(ReadHeatLevel(), true);
        SetHeatState(HeatIdle);
      }
    }
    break;

    case HeatIdle:
    {
      if (ThisEvent.EventType == ES_HEAT_GAME_START)   // H02
      {
        // Setpoint is 0 until the cooking window (ES_HEAT_DETECTION_ENABLE).
        // Start in Goldilocks with no timer running; the next sample
        // (<= HEAT_SAMPLE_PERIOD_MS away) moves to Too high (H06, HH
        // timer starts) if the knob is not off.
        UpdateSetpoint(true);
        HeatOffConfirmed = false; // first heat-off phase of this game
        CookPhase = COOK_OFF;
        SeedRandom();             // new random targets every game
        uint16_t Level = ReadHeatLevel();
        // Knob position at game start is the reference for "the player
        // turned it" (no interaction event for where it already was), and
        // the first POT line of this game
        LastInteractionLevel = Level;
        TraceHeatLevel(Level, true);
        SetHeatState(Goldilocks);
      }
    }
    break;

    case TempTooLow:
    {
      if (IsTimeoutFor(ThisEvent, LOW_HEAT_TIMER))   // H04
      {
        AddHeatStrike();
        StartHeatTimer(LOW_HEAT_TIMER, LH_TIME_MS); // reset + start
        RequestHeatOverride("Increase heat!");
      }
      else if (NewSample && (Zone == ZONE_HIGH))   // H09 (wins over H05)
      {
        ES_Timer_StopTimer(LOW_HEAT_TIMER);
        StartHeatTimer(HIGH_HEAT_TIMER, HH_TIME_MS);
        ClearHeatOverride();
        SetHeatState(TempTooHigh);
      }
      else if (NewSample && (Zone == ZONE_GOLDILOCKS))   // H05
      {
        ES_Timer_StopTimer(LOW_HEAT_TIMER);
        ClearHeatOverride();
        SetHeatState(Goldilocks);
      }
    }
    break;

    case Goldilocks:
    {
      if (NewSample && (Zone == ZONE_LOW))   // H03
      {
        StartHeatTimer(LOW_HEAT_TIMER, LH_TIME_MS);
        SetHeatState(TempTooLow);
      }
      else if (NewSample && (Zone == ZONE_HIGH))   // H06
      {
        StartHeatTimer(HIGH_HEAT_TIMER, HH_TIME_MS);
        SetHeatState(TempTooHigh);
      }
    }
    break;

    case TempTooHigh:
    {
      if (IsTimeoutFor(ThisEvent, HIGH_HEAT_TIMER))   // H07
      {
        AddHeatStrike();
        StartHeatTimer(HIGH_HEAT_TIMER, HH_TIME_MS); // reset + start
        if (DesiredSetpoint != HEAT_SETPOINT_OFF)
        {
          RequestHeatOverride("Lower heat!");
        }
        else if (HeatOffConfirmed)
        {
          // Setpoint 0, and the knob was already off this phase (game
          // start, or Awaiting Buns) but was turned back up
          RequestHeatOverride("TURN OFF HEAT!");
        }
        // else setpoint 0 not yet reached (Awaiting Heat Off): strike only,
        // the game's main message already says "TURN OFF HEAT"
      }
      else if (NewSample && (Zone == ZONE_LOW))   // H10 (wins over H08)
      {
        ES_Timer_StopTimer(HIGH_HEAT_TIMER);
        StartHeatTimer(LOW_HEAT_TIMER, LH_TIME_MS);
        ClearHeatOverride();
        SetHeatState(TempTooLow);
      }
      else if (NewSample && (Zone == ZONE_GOLDILOCKS))   // H08
      {
        ES_Timer_StopTimer(HIGH_HEAT_TIMER);
        ClearHeatOverride();
        SetHeatState(Goldilocks);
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
static void SetHeatState(HeatState_t NewState)
{
  // Same order as HeatState_t
  static const char *const StateName[] = {"init", "idle", "low", "ok", "high"};
  if (NewState != CurrentState)
  {
    LOG("H %s\r\n", StateName[NewState]);
  }
  // Tell the game when the knob moves into or out of the OK zone during a
  // game (it keeps the cheese / veggies "NICE! ..." message up to date).
  // Not on game end (-> Idle). Hysteresis already filters edge noise.
  bool WasInZone = (CurrentState == Goldilocks);
  bool NowInZone = (NewState == Goldilocks);
  bool InGameState = (NewState == TempTooLow) || (NewState == Goldilocks) ||
                     (NewState == TempTooHigh);
  CurrentState = NewState;
  if ((WasInZone != NowInZone) && InGameState)
  {
    ES_Event_t ZoneEvent;
    ZoneEvent.EventType = ES_HEAT_ZONE_CHANGED;
    ZoneEvent.EventParam = NowInZone ? 1 : 0;
    if (!PostGameService(ZoneEvent))
    {
      DB_printf("HeatService: failed to post ES_HEAT_ZONE_CHANGED\r\n");
    }
  }
}

// Absolute difference of two knob readings
static uint16_t LevelChange(uint16_t A, uint16_t B)
{
  return (A > B) ? (A - B) : (B - A);
}

// Player turned the knob: post ES_HEAT_KNOB_MOVED to the game (counts as
// user interaction, restarts its inactivity timer) once the knob has moved
// KNOB_INTERACTION_DELTA counts since the last post. Only called while
// heat detection is enabled.
static void CheckKnobInteraction(uint16_t Level)
{
  if (LevelChange(Level, LastInteractionLevel) >= KNOB_INTERACTION_DELTA)
  {
    LastInteractionLevel = Level;
    LOG("IN knob\r\n");
    ES_Event_t KnobEvent;
    KnobEvent.EventType = ES_HEAT_KNOB_MOVED;
    KnobEvent.EventParam = Level;
    if (!PostGameService(KnobEvent))
    {
      DB_printf("HeatService: failed to post ES_HEAT_KNOB_MOVED\r\n");
    }
  }
}

// HEAT_KNOB_TRACE: "POT <counts> <zone>" when the knob moves at least
// POT_TRACE_DELTA counts since the last line, or always if Force (start of
// a cooking phase). Only called while heat detection is enabled. The zone
// is vs the current setpoint, so turning the knob slowly shows where the
// low/ok/high band edges are.
static void TraceHeatLevel(uint16_t Level, bool Force)
{
#if HEAT_KNOB_TRACE
  static uint16_t LastTracedLevel = 0;
  if (Force || (LevelChange(Level, LastTracedLevel) >= POT_TRACE_DELTA))
  {
    static const char *const ZoneName[] = {"low", "ok", "high"};
    LastTracedLevel = Level;
    LOG("POT %u %s\r\n", Level, ZoneName[ClassifyHeat(Level)]);
  }
#else
  (void)Level;
  (void)Force;
#endif
}

// Stop the LH, HH and sample timers (H00, at init). Stopping is
// also the reset: the next start loads the full duration again.
static void StopAllHeatTimers(void)
{
  ES_Timer_StopTimer(LOW_HEAT_TIMER);
  ES_Timer_StopTimer(HIGH_HEAT_TIMER);
  ES_Timer_StopTimer(HEAT_POTENTIOMETER_TIMER);
}

// H04 / H07 "Increment strike count" + "Buzzer sounds for 0.5 s".
// The game service does both (AddStrike), and only while a game is running.
static void AddHeatStrike(void)
{
  ES_Event_t StrikeEvent;
  StrikeEvent.EventType = ES_INCREMENT_STRIKE;
  StrikeEvent.EventParam = 0;
  if (!PostGameService(StrikeEvent))
  {
    DB_printf("HeatService: failed to post ES_INCREMENT_STRIKE\r\n");
  }
}

// Setpoint 0 and the knob confirmed off: tell the game, once per heat-off
// phase (the game uses it to leave Awaiting Heat Off, and ignores it in
// every other state). Called on each sample while a game is running.
static void CheckHeatOffConfirmed(void)
{
  if ((DesiredSetpoint == HEAT_SETPOINT_OFF) && !HeatOffConfirmed &&
      HS_IsHeatOff())
  {
    HeatOffConfirmed = true;
    LOG("H off ok\r\n");
    ES_Event_t OffEvent;
    OffEvent.EventType = ES_HEAT_OFF_CONFIRMED;
    OffEvent.EventParam = 0;
    if (!PostGameService(OffEvent))
    {
      DB_printf("HeatService: failed to post ES_HEAT_OFF_CONFIRMED\r\n");
    }
  }
}

/****************************************************************************
 Function
     HS_IsHeatOff

 Description
     True if the last HEAT_OFF_CONFIRM_SAMPLES knob samples were all at or
     below HEAT_OFF_BAND. Samples run all the time (from ES_INIT), so this
     is valid in Welcome too. Direct call (reads a module variable), safe
     because the framework runs one service at a time to completion.
****************************************************************************/
bool HS_IsHeatOff(void)
{
  return (OffSampleCount >= HEAT_OFF_CONFIRM_SAMPLES);
}

/****************************************************************************
 Function
     HS_IsInZone

 Description
     True if the heat state is the OK (Goldilocks) zone for the current
     setpoint, with hysteresis, i.e. exactly what the strike logic uses.
     False with no game running. Later changes are reported with
     ES_HEAT_ZONE_CHANGED.
****************************************************************************/
bool HS_IsInZone(void)
{
  return (CurrentState == Goldilocks);
}

// Start (or restart) a timer and remember when (see IsTimeoutFor)
static void StartHeatTimer(uint8_t Num, uint16_t Duration)
{
  if (ES_Timer_InitTimer(Num, Duration) != ES_Timer_OK)
  {
    DB_printf("StartHeatTimer: timer %d failed to start\r\n", Num);
  }
  if (Num < NUM_ES_TIMERS)
  {
    TimerStartTime[Num] = ES_Timer_GetTime();
  }
}

// True only for a real expiry of timer Num: an ES_TIMEOUT from that timer
// that arrives at least MIN_TIMEOUT_AGE_MS after it was last started.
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

/*------------------------ Knob reading and zones ------------------------*/

// Current heat-knob reading, 0-1023 (10-bit ADC on AN12 / RB12).
// HardwareInit.c runs the ADC in continuous auto-scan, so this just copies
// the latest finished conversion; it never waits on the converter.
static uint16_t ReadHeatLevel(void)
{
  // ADC_MultiRead writes one result per channel in the scan mask. Size the
  // array for the library maximum (8) so adding channels to ADC_SCAN_MASK
  // in HardwareInit.c can never overrun it.
  uint32_t Results[ADC_MAX_SCAN_CHANNELS];
  uint16_t Level;

#if (0 == HEAT_KNOB_WIRED)
  return DesiredSetpoint; // knob not connected: pretend it is spot on
#endif

  ADC_MultiRead(Results);

  // Results are ordered by ANx number, lowest first. AN12 is the only
  // channel scanned today, so it is Results[0]. If a channel below AN12
  // (AN0-AN11) is added to the scan, update HEAT_POT_RESULT_INDEX.
  Level = (uint16_t)Results[HEAT_POT_RESULT_INDEX];

  // 10-bit converter; clamp in case of a bad read so thresholds stay valid
  if (Level > ADC_MAX_COUNT)
  {
    Level = ADC_MAX_COUNT;
  }

#if HEAT_KNOB_REVERSED
  Level = ADC_MAX_COUNT - Level;
#endif

  return Level;
}

// Which zone a reading falls in: Goldilocks is DesiredSetpoint +/-
// HEAT_ZONE_HALF_WIDTH, so the zone moves with a setpoint profile.
//
// Hysteresis (cooking setpoints): the zone the heat state is currently in
// is "sticky". The reading has to get HEAT_HYSTERESIS counts past that
// zone's own edge before it can leave; once it does, the plain thresholds
// decide which zone it is now in:
//   Too low    stays low     until Reading >= Low  + H
//   Goldilocks stays OK      while Low - H <= Reading <= High + H
//   Too high   stays high    until Reading <= High - H
// Setpoint 0 ("heat off") uses the plain <= HEAT_OFF_BAND test with no
// hysteresis, so this zone always agrees with HS_IsHeatOff() (which has
// its own 3-sample filter); otherwise the gate could open on a knob that
// the zone logic still calls "too high".
static HeatZone_t ClassifyHeat(uint16_t Reading)
{
  if (DesiredSetpoint == HEAT_SETPOINT_OFF)
  {
    // Heat must be off: a narrow band at the bottom, not +/- half width
    return (Reading <= HEAT_OFF_BAND) ? ZONE_GOLDILOCKS : ZONE_HIGH;
  }

  int32_t R = (int32_t)Reading;
  int32_t LowThreshold = (int32_t)DesiredSetpoint - HEAT_ZONE_HALF_WIDTH;
  int32_t HighThreshold = (int32_t)DesiredSetpoint + HEAT_ZONE_HALF_WIDTH;

  // Stay in the current zone unless the reading cleared its edge by H
  switch (CurrentState)
  {
    case TempTooLow:
      if (R < LowThreshold + HEAT_HYSTERESIS) { return ZONE_LOW; }
      break;
    case Goldilocks:
      if ((R >= LowThreshold - HEAT_HYSTERESIS) &&
          (R <= HighThreshold + HEAT_HYSTERESIS)) { return ZONE_GOLDILOCKS; }
      break;
    case TempTooHigh:
      if (R > HighThreshold - HEAT_HYSTERESIS) { return ZONE_HIGH; }
      break;
    default:
      break; // Idle / init: no current zone, plain thresholds
  }

  // Left the current zone (or none): plain thresholds
  if (R < LowThreshold)
  {
    return ZONE_LOW;
  }
  else if (R > HighThreshold)
  {
    return ZONE_HIGH;
  }
  else
  {
    return ZONE_GOLDILOCKS;
  }
}

// H04 / H07 "Request heat override(...)"
// The warning replaces the main message until MessageService's override
// timer expires or it is cleared (Message diagram M02 / M03)
static void RequestHeatOverride(const char *pMessage)
{
  MS_RequestHeatOverride(pMessage);
}

// H05 / H08 / H09 / H10 / H11 "Clear heat override", and H14 on game end
// (Message diagram M06): latest main message comes back
static void ClearHeatOverride(void)
{
  MS_ClearHeatOverride();
}

/*------------------------- Setpoint / Current Temp -----------------------*/

// Setpoint the player should hold, in knob counts. Read on every sample.
// Profile: 0 before the cooking window, the current stage's setpoint
// (sent by the game) during it, 0 after.
static uint16_t GetDesiredSetpoint(void)
{
  // Free play: the random target (moves every COOK_JUMP_SAMPLES samples)
  return (CookPhase == COOK_FOLLOW) ? FollowSetpoint : CookingSetpoint;
}

/*--------------------------- Cooking challenge ---------------------------*/

// Phase "hit" done: the knob held the cooking zone. Free play starts at
// the current setpoint (first jump COOK_JUMP_SAMPLES later): no strikes,
// no warnings for the rest of cooking. Tells the game so it can change
// its message.
static void EnterCookFollow(void)
{
  CookPhase = COOK_FOLLOW;
  FollowSetpoint = CookingSetpoint;
  FollowSampleCount = 0;
  ES_Timer_StopTimer(LOW_HEAT_TIMER);
  ES_Timer_StopTimer(HIGH_HEAT_TIMER);
  ClearHeatOverride();
  SetHeatState(Goldilocks);
  LOG("H cook follow\r\n");

  ES_Event_t HitEvent;
  HitEvent.EventType = ES_HEAT_COOK_HIT;
  HitEvent.EventParam = 0;
  if (!PostGameService(HitEvent))
  {
    DB_printf("HeatService: failed to post ES_HEAT_COOK_HIT\r\n");
  }
}

// Next free-play target: uniform over COOK_TARGET_MIN..MAX, excluding
// everything closer than COOK_MIN_JUMP to Previous. The allowed values
// form (up to) two runs, below and above Previous; one random number
// picks a position across both, so no retry loop is needed.
static uint16_t NextCookTarget(uint16_t Previous)
{
  int32_t Prev = (int32_t)Previous;
  int32_t BelowHi = Prev - COOK_MIN_JUMP;   // highest allowed value below
  int32_t AboveLo = Prev + COOK_MIN_JUMP;   // lowest allowed value above
  int32_t BelowCount = (BelowHi >= COOK_TARGET_MIN)
                           ? (BelowHi - COOK_TARGET_MIN + 1) : 0;
  int32_t AboveCount = (AboveLo <= COOK_TARGET_MAX)
                           ? (COOK_TARGET_MAX - AboveLo + 1) : 0;
  int32_t Total = BelowCount + AboveCount;
  if (Total <= 0)
  {
    // Cannot happen with the current range (780 wide vs a 300-wide hole),
    // but never leave the target stuck
    return (Previous > (COOK_TARGET_MIN + COOK_TARGET_MAX) / 2)
               ? COOK_TARGET_MIN : COOK_TARGET_MAX;
  }
  int32_t Pick = (int32_t)(NextRandom() % (uint32_t)Total);
  return (uint16_t)((Pick < BelowCount) ? (COOK_TARGET_MIN + Pick)
                                        : (AboveLo + (Pick - BelowCount)));
}

// Mix the time the game started (when start was pressed: human timing,
// effectively random to the ms) and the knob reading into the generator.
// The state carries over between games, so it never repeats a sequence.
static void SeedRandom(void)
{
  RandState ^= ((uint32_t)ES_Timer_GetTime() << 16) ^
               ((uint32_t)ReadHeatLevel() << 3) ^ 0x9E3779B9u;
  if (RandState == 0)
  {
    RandState = 0x2545F491u; // xorshift must never be 0
  }
  (void)NextRandom(); // stir
}

// xorshift32 (Marsaglia): fast, small, good enough for a game
static uint32_t NextRandom(void)
{
  uint32_t x = RandState;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  RandState = x;
  return x;
}

// Store the desired setpoint; if it changed (or Force), move the Setpoint
// (Temperature_Zone) dial to match
static void UpdateSetpoint(bool Force)
{
  uint16_t NewSetpoint = GetDesiredSetpoint();
  if (Force || (NewSetpoint != DesiredSetpoint))
  {
    DesiredSetpoint = NewSetpoint;
    PostServoAngle(ES_SERVO_SETPOINT_SET, HeatLevelToAngle(DesiredSetpoint));
  }
}

// Move the Current Temp dial if the knob moved at least
// CURRENT_TEMP_TOLERANCE counts since the last angle sent (or Force)
static void UpdateCurrentTemp(uint16_t Level, bool Force)
{
  uint16_t Change = (Level > LastReportedLevel) ? (Level - LastReportedLevel)
                                                : (LastReportedLevel - Level);
  if (Force || (Change >= CURRENT_TEMP_TOLERANCE))
  {
    LastReportedLevel = Level;
    PostServoAngle(ES_SERVO_CURRENT_TEMP_SET, HeatLevelToAngle(Level));
  }
}

// Knob counts (0-ADC_MAX_COUNT) -> dial angle (0-180 deg), rounded.
// 512 (default setpoint) -> 90 deg.
static uint16_t HeatLevelToAngle(uint16_t Level)
{
  if (Level > ADC_MAX_COUNT)
  {
    Level = ADC_MAX_COUNT;
  }
  return (uint16_t)((((uint32_t)Level * SERVO_MAX_ANGLE) + (ADC_MAX_COUNT / 2)) /
                    ADC_MAX_COUNT);
}

static void PostServoAngle(ES_EventType_t ServoEvent, uint16_t Angle)
{
  ES_Event_t NewEvent;
  NewEvent.EventType = ServoEvent;
  NewEvent.EventParam = Angle;
  if (!PostServoService(NewEvent))
  {
    DB_printf("HeatService: failed to post servo angle\r\n");
  }
}

/*------------------------------ End of file ------------------------------*/
