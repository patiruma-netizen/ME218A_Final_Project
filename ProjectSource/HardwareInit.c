/****************************************************************************
 Module
   HardwareInit.c

 Description
   One-time hardware configuration for the project: SPI1 (display),
   PWM (Timer2/Timer3 + OC channels), general digital I/O pins, and the
   DM display (MAX7219) init sequence.
   main() calls HW_InitAll() once, after _HW_PIC32Init() and before
   ES_Initialize().

 Pin map  (PIC32MX170F256B, 28-pin; keep up to date to catch conflicts)
 ---------------------------------------------------------------------------
 Pin  Name   Dir  Function / connection                      Configured in
 ---------------------------------------------------------------------------
  1   MCLR   -    SW1 reset button; U2 SNAP programmer       (hardware)
  2   RA0    Out  SPI1 SS1  -> U1 I0/O0 -> screen CS          InitSPI1
  3   RA1    Out  SPI1 SDO1 -> U1 I1/O1 -> screen DIN         InitSPI1
  4   RB0    -    PGED1, U2 SNAP programmer data             config bits (ICESEL)
  5   RB1    -    PGEC1, U2 SNAP programmer clock            config bits (ICESEL)
  6   RB2    In   IR_Veggies sensor output                   InitDigitalPins
  7   RB3    In   IR_Cheese sensor output                    InitDigitalPins
  9   RA2    Out  OC4 -> M4 Dispense_Servo                   InitPWM
 10   RA3    In   Start button, active LOW (external pull-up) InitDigitalPins
 11   RB4    In   IR_Patty sensor output                     InitDigitalPins
 12   RA4    In   IR_Bun sensor output                       InitDigitalPins
 14   RB5    In   SW2 Seasoning_Switch (R27 pull-up, C7),    InitDigitalPins
                  active LOW
 15   RB6    *    UART_DEBUG_MODE 1: U1RX (terminal)          Terminal_HWInit
                  UART_DEBUG_MODE 0: Out, Patty_LED           InitDigitalPins
 16   RB7    *    UART_DEBUG_MODE 1: U1TX (terminal)          Terminal_HWInit
                  UART_DEBUG_MODE 0: Out, Cheese_LED          InitDigitalPins
 17   RB8    Out  D9 Bun_LED via R35                         InitDigitalPins
 18   RB9    Out  D8 Veggies_LED via R34                     InitDigitalPins
 21   RB10   Out  OC3 -> U1 I5/O5 -> M3 Temperature_Zone_Servo InitPWM
 22   RB11   Out  OC2 -> U1 I4/O4 -> M2 Temperature_Servo    InitPWM
 23   RB12   In   AN12, RV1 Heat_Potentiometer wiper (C6)    InitADC
 24   RB13   Out  OC5 -> U1 I6/O6 -> Q5 gate -> BZ1 buzzer   InitPWM
 25   RB14   Out  SPI1 SCK1 -> U1 I2/O2 -> screen CK          InitSPI1
 26   RB15   Out  OC1 -> U1 I3/O3 -> M1 Timer_Servo          InitPWM
 ---------------------------------------------------------------------------
 Pins 8/19 VSS, 13 VDD, 20 VCAP, 27 AVSS, 28 AVDD: power, no configuration.

 Freed by config bits in ES_Port.c (no code needed here):
   RA2/RA3: POSCMOD = OFF, OSCIOFNC = OFF (primary osc / CLKO disabled)
   RB4/RA4: FSOSCEN = OFF (secondary oscillator disabled)
   RB0/RB1: ICESEL = ICS_PGx1 (debugger on PGEC1/PGED1); leave untouched

 Analog-capable pins on this part: RA0-RA1, RB0-RB3, RB12-RB15 (from
 the ANSELA/ANSELB register maps). Only these have ANSEL bits to clear.
****************************************************************************/
/*----------------------------- Include Files -----------------------------*/
#include <xc.h>
#include <stdint.h>
#include <stdbool.h>

#include "HardwareInit.h"
#include "PIC32_SPI_HAL.h"
#include "DM_Display.h"
// PIC32_PWM_Lib and PIC32_AD_Lib are not on the project include path, so
// use relative paths
#include "../PIC32_PWM_Lib/PWM_PIC32.h"
#include "../PIC32_AD_Lib/PIC32_AD_Lib.h"

/*----------------------------- Module Defines ----------------------------*/
#define SPI1_BIT_TIME_NS 10000 // 10,000 ns = 10 us = 100 kHz

// PWM channel assignments (BUZZER_CHANNEL etc.) live in HardwareInit.h so
// the services that drive them share the same numbers.

// ---- PWM timer assignments / frequencies ----
// Servos share Timer2 at the standard 50 Hz (20 ms) servo frame rate.
// The buzzer gets Timer3 so its tone frequency can be set independently.
#define SERVO_TIMER        _Timer2_
#define SERVO_FREQ_HZ      50
#define BUZZER_TIMER       _Timer3_
#define BUZZER_FREQ_HZ     1000 // 1kHz

// ---- ADC scan set ----
// ADC_ConfigAutoScan takes a bit mask: bit n = 1 means convert ANn.
// AN12 = RB12 (pin 23) = RV1 Heat_Potentiometer wiper.
#define HEAT_POT_AN_MASK   (1u << 12)
#define ADC_SCAN_MASK      (HEAT_POT_AN_MASK)

/*---------------------------- Module Functions ---------------------------*/
static void ConfigureUARTPins(void);
static void InitDigitalPins(void);
static void InitSPI1(void);
static void InitPWM(void);
static void InitADC(void);
static void InitDisplay(void);
static void HaltOnSetupError(const char *msg);

/*---------------------------- Module Variables ---------------------------*/
// Holds the most recent setup error message; inspect it in the debugger
// Watch window when the breakpoint in HaltOnSetupError() is hit.
static const char * volatile HWSetupErrorMsg = 0;

/*------------------------------ Module Code ------------------------------*/
/****************************************************************************
 Function
   HW_InitAll

 Description
   Runs every hardware init step in order. Halts (with a breakpoint) on the
   first step that fails.
****************************************************************************/
void HW_InitAll(void)
{
  ConfigureUARTPins(); // before InitDigitalPins, which may reuse RB6/RB7
  InitDigitalPins();
  InitSPI1();
  InitPWM();
  InitADC();
  InitDisplay(); // must come after InitSPI1 (sends its commands over SPI1)
}

/***************************************************************************
 private functions
 ***************************************************************************/

/****************************************************************************
 Function
   ConfigureUARTPins

 Description
   Terminal_HWInit() (called from _HW_PIC32Init) always sets up UART1 at
   115200 baud with U1RX <- RB6 and U1TX -> RB7, TX and RX enabled.
   UART_DEBUG_MODE (HardwareInit.h) decides who owns RB6/RB7 after that:
     1: leave the UART exactly as Terminal_HWInit set it up.
     0: give RB6/RB7 back to the Patty/Cheese LEDs:
        - receiver off, so the LED output on RB6 is not read as serial data
        - U1TX unmapped from RB7 (RPB7R = 0), so RB7 is a plain GPIO
        The UART module itself stays on, so printf output still drains from
        the transmit buffer (it just goes nowhere) and nothing stalls.
   Must run after _HW_PIC32Init() and before InitDigitalPins().
****************************************************************************/
static void ConfigureUARTPins(void)
{
#if (0 == UART_DEBUG_MODE)
  U1STAbits.URXEN = 0;    // receiver off
  U1STAbits.OERR  = 0;    // clear any overrun error so no stale state remains
  RPB7R = 0;              // RB7 no longer driven by U1TX (0 = plain GPIO)
#endif
}

/****************************************************************************
 Function
   InitDigitalPins

 Description
   Configures the general-purpose digital I/O: the indicator LEDs, four IR
   sensor inputs, the seasoning switch, and the start button.
   The Patty (RB6) and Cheese (RB7) LEDs are only set up when
   UART_DEBUG_MODE is 0; otherwise those pins belong to the UART.
   - Outputs: LAT is written to the OFF state BEFORE TRIS is cleared, so the
     pin never briefly drives the wrong level at startup.
   - Inputs: ANSEL is cleared on analog-capable pins (they reset as analog
     inputs and would always read 0 as digital). TRIS = 1 is the reset
     default but is set explicitly for clarity.
   - LEDs are assumed active HIGH (pin -> resistor -> LED -> GND).
   - No internal pull-ups are enabled; see per-pin notes.
****************************************************************************/
static void InitDigitalPins(void)
{
  /*---------------- LED outputs (assumed active HIGH) ----------------*/
#if (0 == UART_DEBUG_MODE)
  // RB6 (pin 15): Patty_LED (not analog-capable)
  // Terminal_HWInit made this the U1RX input; ConfigureUARTPins turned
  // the receiver off, so it is safe to drive it now
  LATBbits.LATB6   = 0;   // start OFF
  TRISBbits.TRISB6 = 0;   // output

  // RB7 (pin 16): Cheese_LED (not analog-capable)
  // ConfigureUARTPins unmapped U1TX, so LAT controls the pin. Terminal_HWInit
  // left LATB7 = 1 (UART idle high), so clear it before anything else.
  LATBbits.LATB7   = 0;   // start OFF
  TRISBbits.TRISB7 = 0;   // output
#endif

  // RB8 (pin 17): D9 Bun_LED through R35 (not analog-capable)
  LATBbits.LATB8   = 0;   // start OFF
  TRISBbits.TRISB8 = 0;   // output

  // RB9 (pin 18): D8 Veggies_LED through R34 (not analog-capable)
  LATBbits.LATB9   = 0;   // start OFF
  TRISBbits.TRISB9 = 0;   // output

  /*---------------- IR sensor inputs ----------------*/
  // NOTE: no pull-ups enabled. If a sensor has an open-collector output
  // with no external pull-up, enable CNPUxbits for that pin.

  // RB2 (pin 6): IR_Veggies sensor output (AN4, so clear analog)
  ANSELBbits.ANSB2 = 0;   // digital
  TRISBbits.TRISB2 = 1;   // input

  // RB3 (pin 7): IR_Cheese sensor output (AN5, so clear analog)
  ANSELBbits.ANSB3 = 0;   // digital
  TRISBbits.TRISB3 = 1;   // input

  // RB4 (pin 11): IR_Patty sensor output
  // Not analog-capable; freed from SOSCI by config bits (FSOSCEN = OFF)
  TRISBbits.TRISB4 = 1;   // input

  // RA4 (pin 12): IR_Bun sensor output
  // Not analog-capable; freed from SOSCO by config bits (FSOSCEN = OFF)
  TRISAbits.TRISA4 = 1;   // input

  /*---------------- Switch input ----------------*/
  // RA3 (pin 10): Start button, active LOW (pressed reads 0)
  // Not analog-capable; freed from OSC2/CLKO by config bits
  // External pull-up on the board holds the pin high when released, so the
  // internal pull-up stays off (reset default).
  // No hardware filtering: debounce in the event checker.
  TRISAbits.TRISA3 = 1;   // input

  // RB5 (pin 14): SW2 Seasoning_Switch, toggle switch to GND (closed reads 0)
  // External R27 pull-up, so no internal pull-up needed. C7 gives hardware
  // filtering; software debouncing belongs in the event checker / service.
  // Not analog-capable.
  TRISBbits.TRISB5 = 1;   // input
}

/****************************************************************************
 Function
   InitSPI1

 Description
   Configures SPI1 as leader for the DM display: 100 kHz, clock idle high,
   data on second edge, 16-bit transfers, enhanced buffer.
   Pins (all through buffer U1 to the screen; the SPI HAL clears TRIS and
   ANSEL for each):
     RA0  (pin 2)  SS1  -> screen CS
     RA1  (pin 3)  SDO1 -> screen DIN
     RB14 (pin 25) SCK1 -> screen CK (fixed pin, set up by SetLeader)
   Disables SPI1 first and enables it last.
****************************************************************************/
static void InitSPI1(void)
{
  if (!SPISetup_DisableSPI(SPI_SPI1))
  {
    HaltOnSetupError("SPISetup_DisableSPI failed");
  }
  if (!SPISetup_BasicConfig(SPI_SPI1))
  {
    HaltOnSetupError("SPISetup_BasicConfig failed");
  }
  if (!SPISetup_SetLeader(SPI_SPI1, SPI_SMP_MID))
  {
    HaltOnSetupError("SPISetup_SetLeader failed");
  }
  if (!SPISetup_SetBitTime(SPI_SPI1, SPI1_BIT_TIME_NS))
  {
    HaltOnSetupError("SPISetup_SetBitTime failed (illegal bit time)");
  }
  if (!SPISetup_MapSSOutput(SPI_SPI1, SPI_RPA0))
  {
    HaltOnSetupError("SPISetup_MapSSOutput failed (illegal SS pin)");
  }
  if (!SPISetup_MapSDOutput(SPI_SPI1, SPI_RPA1))
  {
    HaltOnSetupError("SPISetup_MapSDOutput failed (illegal SDO pin)");
  }
  if (!SPISetup_SetClockIdleState(SPI_SPI1, SPI_CLK_HI))
  {
    HaltOnSetupError("SPISetup_SetClockIdleState failed");
  }
  if (!SPISetup_SetActiveEdge(SPI_SPI1, SPI_SECOND_EDGE))
  {
    HaltOnSetupError("SPISetup_SetActiveEdge failed");
  }
  if (!SPISetup_SetXferWidth(SPI_SPI1, SPI_16BIT))
  {
    HaltOnSetupError("SPISetup_SetXferWidth failed");
  }
  if (!SPISetEnhancedBuffer(SPI_SPI1, true))
  {
    HaltOnSetupError("SPISetEnhancedBuffer failed");
  }
  if (!SPISetup_EnableSPI(SPI_SPI1))
  {
    HaltOnSetupError("SPISetup_EnableSPI failed");
  }
}

/****************************************************************************
 Function
   InitPWM

 Description
   Configures all five OC channels for PWM:
     Timer2 @ 50 Hz  -> OC1-OC4, the four servos (signals pass through U1)
     Timer3 @ BUZZER_FREQ_HZ -> OC5, the buzzer (U1 -> Q5 gate -> BZ1)
   Every channel starts at 0 duty (no pulses): servos are limp/unpowered
   and the buzzer is silent until a service commands them.

   PPS groups (verified against datasheet Table 11-2):
     OC1 -> RB15, OC2 -> RB11, OC3 -> RB10, OC4 -> RA2, OC5 -> RB13

   PWMSetup_MapChannelToOutputPin only writes the RPxnR register; it does
   NOT set TRIS or ANSEL, so each pin is made a digital output here first
   (LAT = 0 first so the pin idles low).
****************************************************************************/
static void InitPWM(void)
{
  /*---------- Pins: make each PWM pin a digital output, idling low --------*/
  // RB15 (pin 26): OC1 -> U1 I3/O3 -> M1 Timer_Servo (AN9, so clear analog)
  LATBbits.LATB15   = 0;
  ANSELBbits.ANSB15 = 0;
  TRISBbits.TRISB15 = 0;

  // RB11 (pin 22): OC2 -> U1 I4/O4 -> M2 Temperature_Servo (not analog)
  LATBbits.LATB11   = 0;
  TRISBbits.TRISB11 = 0;

  // RB10 (pin 21): OC3 -> U1 I5/O5 -> M3 Temperature_Zone_Servo (not analog)
  LATBbits.LATB10   = 0;
  TRISBbits.TRISB10 = 0;

  // RA2 (pin 9): OC4 -> M4 Dispense_Servo
  // Not analog-capable; freed from OSC1/CLKI by config bits (POSCMOD = OFF)
  LATAbits.LATA2    = 0;
  TRISAbits.TRISA2  = 0;

  // RB13 (pin 24): OC5 -> U1 I6/O6 -> Q5 gate -> BZ1 buzzer
  // AN11, so clear analog. Idling low keeps Q5 off (buzzer silent).
  LATBbits.LATB13   = 0;
  ANSELBbits.ANSB13 = 0;
  TRISBbits.TRISB13 = 0;

  /*---------- OC modules + timers ----------*/
  // Enables OC1-OC5 in PWM mode at 0 duty, both timers on PBClk/8
  if (!PWMSetup_BasicConfig(NUM_PWM_CHANNELS))
  {
    HaltOnSetupError("PWMSetup_BasicConfig failed");
  }

  // Timer2: 50 Hz servo frame rate
  if (!PWMSetup_SetFreqOnTimer(SERVO_FREQ_HZ, SERVO_TIMER))
  {
    HaltOnSetupError("PWMSetup_SetFreqOnTimer failed (servo timer)");
  }
  // Timer3: buzzer tone frequency
  if (!PWMSetup_SetFreqOnTimer(BUZZER_FREQ_HZ, BUZZER_TIMER))
  {
    HaltOnSetupError("PWMSetup_SetFreqOnTimer failed (buzzer timer)");
  }

  /*---------- Channel -> timer ----------*/
  if (!PWMSetup_AssignChannelToTimer(TIMER_SERVO_CHANNEL, SERVO_TIMER))
  {
    HaltOnSetupError("PWMSetup_AssignChannelToTimer failed (OC1 Timer_Servo)");
  }
  if (!PWMSetup_AssignChannelToTimer(TEMP_SERVO_CHANNEL, SERVO_TIMER))
  {
    HaltOnSetupError("PWMSetup_AssignChannelToTimer failed (OC2 Temperature_Servo)");
  }
  if (!PWMSetup_AssignChannelToTimer(TEMP_ZONE_SERVO_CHANNEL, SERVO_TIMER))
  {
    HaltOnSetupError("PWMSetup_AssignChannelToTimer failed (OC3 Temperature_Zone_Servo)");
  }
  if (!PWMSetup_AssignChannelToTimer(DISPENSE_SERVO_CHANNEL, SERVO_TIMER))
  {
    HaltOnSetupError("PWMSetup_AssignChannelToTimer failed (OC4 Dispense_Servo)");
  }
  if (!PWMSetup_AssignChannelToTimer(BUZZER_CHANNEL, BUZZER_TIMER))
  {
    HaltOnSetupError("PWMSetup_AssignChannelToTimer failed (OC5 buzzer)");
  }

  /*---------- Channel -> output pin (PPS) ----------*/
  if (!PWMSetup_MapChannelToOutputPin(TIMER_SERVO_CHANNEL, PWM_RPB15))
  {
    HaltOnSetupError("PWMSetup_MapChannelToOutputPin failed (OC1 -> RB15)");
  }
  if (!PWMSetup_MapChannelToOutputPin(TEMP_SERVO_CHANNEL, PWM_RPB11))
  {
    HaltOnSetupError("PWMSetup_MapChannelToOutputPin failed (OC2 -> RB11)");
  }
  if (!PWMSetup_MapChannelToOutputPin(TEMP_ZONE_SERVO_CHANNEL, PWM_RPB10))
  {
    HaltOnSetupError("PWMSetup_MapChannelToOutputPin failed (OC3 -> RB10)");
  }
  if (!PWMSetup_MapChannelToOutputPin(DISPENSE_SERVO_CHANNEL, PWM_RPA2))
  {
    HaltOnSetupError("PWMSetup_MapChannelToOutputPin failed (OC4 -> RA2)");
  }
  if (!PWMSetup_MapChannelToOutputPin(BUZZER_CHANNEL, PWM_RPB13))
  {
    HaltOnSetupError("PWMSetup_MapChannelToOutputPin failed (OC5 -> RB13)");
  }
}

/****************************************************************************
 Function
   InitADC

 Description
   Configures RB12/AN12 (pin 23) as the analog input for the RV1
   Heat_Potentiometer wiper (C6 to GND filters the wiper), then starts the
   ADC auto-scanning it.
   - Pin: ANSEL = 1 (analog) and TRIS = 1 (input). Both are reset defaults,
     but PIC32_AD_Lib does not touch them, so they are set explicitly here.
   - ADC: ADC_ConfigAutoScan() runs the converter continuously in the
     background (auto-sample + auto-convert, 10-bit, 0-1023 over
     AVSS..AVDD = 0..3.3 V). No interrupts are used.
   - Reading: call ADC_MultiRead(results) from application code. results[0]
     is the lowest-numbered ANx in ADC_SCAN_MASK (currently only AN12).
   - To add channels later, OR more bits into ADC_SCAN_MASK (max 8), set
     their ANSEL/TRIS here, and size the results array to match.
****************************************************************************/
static void InitADC(void)
{
  // RB12 (pin 23): AN12, RV1 Heat_Potentiometer wiper
  ANSELBbits.ANSB12 = 1;  // analog
  TRISBbits.TRISB12 = 1;  // input (an output driver would fight the pot)

  // Start continuous scanning of the channels in ADC_SCAN_MASK
  if (!ADC_ConfigAutoScan(ADC_SCAN_MASK))
  {
    HaltOnSetupError("ADC_ConfigAutoScan failed (more than 8 channels?)");
  }
}

/****************************************************************************
 Function
   InitDisplay

 Description
   Runs every DM display init step back to back (blocking). This is fine
   here because it runs once, before the framework starts.
   Requires SPI1 to be set up already (InitSPI1).
****************************************************************************/
static void InitDisplay(void)
{
  while (false == DM_TakeInitDisplayStep())
  {
  }
}

/****************************************************************************
 Function
   HaltOnSetupError

 Description
   Records the error message, triggers a debugger breakpoint, and halts.
   Inspect HWSetupErrorMsg in the Watch window to see which step failed.
****************************************************************************/
static void HaltOnSetupError(const char *msg)
{
  HWSetupErrorMsg = msg;
  __builtin_software_breakpoint();
  while (1)
  {
  }
}
