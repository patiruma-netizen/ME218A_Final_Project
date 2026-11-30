/****************************************************************************

  Header file for HardwareInit module
  Collects all one-time hardware configuration (SPI, PWM, digital pins)
  into a single call made from main() before the framework starts.

 ****************************************************************************/

#ifndef HardwareInit_H
#define HardwareInit_H

#include <stdint.h>
#include <stdbool.h>

/*---------------------------- Build options ------------------------------*/
// RB6/RB7 are shared between the UART and two LEDs:
//   1 = UART debug mode: RB6 = U1RX, RB7 = U1TX (115200 baud, set up by
//       Terminal_HWInit). UNPLUG the Patty LED (RB6) and Cheese LED (RB7)
//       first; SetLED() calls for them have no effect on the pins.
//   0 = LED mode: RB6 = Patty LED, RB7 = Cheese LED. The UART stays on
//       internally so printf/DB_printf never stall, but U1TX is unmapped
//       from RB7 and the receiver is off, so nothing reaches the terminal.
#define UART_DEBUG_MODE 0

/*------------------------- PWM channel assignments -----------------------*/
// Channel number = OCx number. Shared by HardwareInit.c (setup) and the
// services that drive each output (e.g. the buzzer in GeneralGameService).
#define NUM_PWM_CHANNELS          5 // OC1-OC5 all used
#define TIMER_SERVO_CHANNEL       1 // OC1 -> RB15 -> M1 Timer_Servo
#define TEMP_SERVO_CHANNEL        2 // OC2 -> RB11 -> M2 Temperature_Servo
#define TEMP_ZONE_SERVO_CHANNEL   3 // OC3 -> RB10 -> M3 Temperature_Zone_Servo
#define DISPENSE_SERVO_CHANNEL    4 // OC4 -> RA2  -> M4 Dispense_Servo
#define BUZZER_CHANNEL            5 // OC5 -> RB13 -> U1 -> BZ1 active piezo buzzer

/*--------------------------- Digital input reads -------------------------*/
// Raw pin levels (0/1) for the event checkers. Pins are configured as
// inputs in InitDigitalPins() (HardwareInit.c); the pin map there is the
// source of truth. Use these only in files that include <xc.h>.
#define START_BUTTON_PIN      (PORTAbits.RA3) // pin 10, active LOW, external pull-up
#define SEASONING_SWITCH_PIN  (PORTBbits.RB5) // pin 14, SW2, R27 pull-up + C7
#define PATTY_SENSOR_PIN      (PORTBbits.RB4) // pin 11, IR_Patty
#define CHEESE_SENSOR_PIN     (PORTBbits.RB3) // pin 7,  IR_Cheese
#define VEGGIES_SENSOR_PIN    (PORTBbits.RB2) // pin 6,  IR_Veggies
#define BUN_SENSOR_PIN        (PORTAbits.RA4) // pin 12, IR_Bun

// Public Function Prototypes

// Call once from main(), after _HW_PIC32Init() and before any code that
// uses the configured hardware (e.g. DM_TakeInitDisplayStep()).
void HW_InitAll(void);

#endif /* HardwareInit_H */
