/****************************************************************************
 Module
     EventCheckers.h
 Description
     header file for the event checking functions
 Notes

 History
 When           Who     What/Why
 -------------- ---     --------
 10/18/15 11:50 jec      added #include for stdint & stdbool
 08/06/13 14:37 jec      started coding
 11/13/26       patiruma game input checkers (start, tokens, seasoning)
*****************************************************************************/

#ifndef EventCheckers_H
#define EventCheckers_H

// the common headers for C99 types
#include <stdint.h>
#include <stdbool.h>

// Keyboard test mode
// 1 = Check4Keystroke reads the UART and maps keys to game events, so the
//     game can be played from the terminal without the sensors:
//       s = start   p = patty   e = seasoning   c = cheese
//       v = veggies b = bun
//     Other keys are ignored (nothing is drawn on the display).
// 0 = Check4Keystroke always returns false.
// Only receives keys with UART_DEBUG_MODE 1 (HardwareInit.h); in LED mode
// the UART receiver is off, so it simply never sees a key.
#define ENABLE_KEYSTROKE_CHECKER 0

// 1 = a key only works for an input whose *_WIRED flag is 0 (the keyboard
//     stands in for missing hardware; wired inputs come from the real pin).
// 0 = every key works, even for wired inputs (handy for bench testing).
#define KEYS_ONLY_FOR_UNWIRED    1

// Which inputs are physically connected. An unconnected input floats and
// would post random events, so its checker is turned off (0) until it is
// wired. The keyboard test mode can stand in for any input that is off.
#define START_BUTTON_WIRED      1
#define SEASONING_SWITCH_WIRED  1
#define PATTY_SENSOR_WIRED      1
#define CHEESE_SENSOR_WIRED     1
#define VEGGIES_SENSOR_WIRED    1
#define BUN_SENSOR_WIRED        1

// prototypes for event checkers (listed in EVENT_CHECK_LIST, ES_Configure.h)

bool Check4StartButton(void);      // -> ES_START_PRESS
bool Check4PattyToken(void);       // -> ES_PATTY_DETECTED
bool Check4SeasoningSwitch(void);  // -> ES_SEASONING_DETECTED
bool Check4CheeseToken(void);      // -> ES_CHEESE_DETECTED
bool Check4VeggiesToken(void);     // -> ES_VEGGIES_DETECTED
bool Check4BunToken(void);         // -> ES_BUN_DETECTED
bool Check4Keystroke(void);        // keyboard test mode (see above)

#endif /* EventCheckers_H */
