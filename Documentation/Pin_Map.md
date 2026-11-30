# PIC32MX170F256B Pin Map

28-pin SPDIP/SOIC. Generated from the current code:

- Pin setup: [HardwareInit.c](../ProjectSource/HardwareInit.c) and [HardwareInit.h](../ProjectHeaders/HardwareInit.h).
- Software owners: the services and checkers named in the tables.

Blank cells are things the code doesn't record. Fill them in from the schematic or the board.

**Notation:**
- **Dir:** In = input, Out = output, A = analog, — = not configured by code.
- **U1:** the 74ACT244 buffer. It is non-inverting, and its OE pins (1 and 19) are active low.

## Full pin table

| Pin | Name | Dir | Function | Connected to | Software owner / event | Notes |
|---|---|---|---|---|---|---|
| 1 | MCLR | — | Reset | SW1 reset button; SNAP programmer (U2) | — | |
| 2 | RA0 | Out | SPI1 SS1 | U1 I0/O0 → display CS | DM_Display (via MessageService / LEDService) | |
| 3 | RA1 | Out | SPI1 SDO1 | U1 I1/O1 → display DIN | DM_Display | |
| 4 | RB0 | — | PGED1 | SNAP programmer data | Config bits (ICESEL) | Don't use |
| 5 | RB1 | — | PGEC1 | SNAP programmer clock | Config bits (ICESEL) | Don't use |
| 6 | RB2 | In | IR_Veggies sensor | Flying Fish sensor OUT | `Check4VeggiesToken` → `ES_VEGGIES_DETECTED` | Active LOW. AN4, likely **not** 5 V tolerant. `VEGGIES_SENSOR_WIRED 1` |
| 7 | RB3 | In | IR_Cheese sensor | Flying Fish sensor OUT | `Check4CheeseToken` → `ES_CHEESE_DETECTED` | Active LOW. AN5, likely **not** 5 V tolerant. `CHEESE_SENSOR_WIRED 1` |
| 8 | VSS | — | Ground | | — | |
| 9 | RA2 | Out | OC4 PWM | M4 Dispense_Servo | ServoService (`ES_DISPENSE_TREAT`), log tag `SV4` | **Not** routed through U1 in the code comments; confirm on the board |
| 10 | RA3 | In | Start button | External pull-up to 3.3 V | `Check4StartButton` → `ES_START_PRESS` | Active LOW; internal pull-up off |
| 11 | RB4 | In | IR_Patty sensor | Flying Fish sensor OUT | `Check4PattyToken` → `ES_PATTY_DETECTED` | Active LOW. `PATTY_SENSOR_WIRED 1` |
| 12 | RA4 | In | IR_Bun sensor | Flying Fish sensor OUT | `Check4BunToken` → `ES_BUN_DETECTED` | Active LOW. `BUN_SENSOR_WIRED 1` |
| 13 | VDD | — | 3.3 V supply | | — | |
| 14 | RB5 | In | SW2 Seasoning_Switch (toggle) | R27 pull-up, C7 filter cap | `Check4SeasoningSwitch` → `ES_SEASONING_DETECTED` | Active LOW; any flip counts (`SEASONING_ANY_FLIP 1`) |
| 15 | RB6 | * | `UART_DEBUG_MODE 1`: U1RX<br>`UART_DEBUG_MODE 0`: Patty_LED | Terminal RX / Patty LED via R32 (330 Ω) | Terminal_HWInit / GameService `SetLED` | Unplug the LED in UART mode |
| 16 | RB7 | * | `UART_DEBUG_MODE 1`: U1TX<br>`UART_DEBUG_MODE 0`: Cheese_LED | Terminal TX / Cheese LED via R33 (330 Ω) | Terminal_HWInit / GameService `SetLED` | Unplug the LED in UART mode |
| 17 | RB8 | Out | D9 Bun_LED | R35 (330 Ω) → LED → GND | GameService `SetLED` (log `LED ...`) | Active HIGH (assumed) |
| 18 | RB9 | Out | D8 Veggies_LED | R34 (330 Ω) → LED → GND | GameService `SetLED` | Active HIGH (assumed) |
| 19 | VSS | — | Ground | | — | |
| 20 | VCAP | — | Core regulator cap | ___ µF to GND | — | |
| 21 | RB10 | Out | OC3 PWM | U1 I5/O5 → M3 Temperature_Zone_Servo | ServoService (`ES_SERVO_SETPOINT_SET` from HeatService), log `SV3` | 0° when heat detection off |
| 22 | RB11 | Out | OC2 PWM | U1 I4/O4 → M2 Temperature_Servo | ServoService (`ES_SERVO_CURRENT_TEMP_SET` from HeatService), log `SV2` | |
| 23 | RB12 | A | AN12 heat knob | RV1 Heat_Potentiometer wiper | HeatService (`ReadHeatLevel`, 50 ms sampling) | 0–1023 over 0–3.3 V |
| 24 | RB13 | Out | OC5 PWM (Timer3, 1 kHz) | U1 I6/O6 → BZ1 active piezo buzzer | GameService buzzer (log `BZ 1/0`) | Idles low = silent |
| 25 | RB14 | Out | SPI1 SCK1 | U1 I2/O2 → display CK | DM_Display | |
| 26 | RB15 | Out | OC1 PWM | U1 I3/O3 → M1 Timer_Servo | ServoService (`ES_SERVO_TIMER_SET` from the game clock), log `SV1` | Calibrated: 0° = ___ ticks, 180° = ___ ticks |
| 27 | AVSS | — | Analog ground | | — | |
| 28 | AVDD | — | Analog 3.3 V | | — | |

## By subsystem

### Display (MAX7219 dot-matrix, SPI1 at 100 kHz, 16-bit, clock idle high)

| Signal | PIC pin | U1 channel | Display pin |
|---|---|---|---|
| CS | 2 (RA0) | I0/O0 | CS |
| DIN | 3 (RA1) | I1/O1 | DIN |
| CLK | 25 (RB14) | I2/O2 | CK |

Display power: ___ V.

### Servos (Timer2, 50 Hz; 2500 ticks = 1 ms)

| Servo | OC | PIC pin | U1 channel | Driven by | Servo supply |
|---|---|---|---|---|---|
| M1 Timer_Servo | OC1 | 26 (RB15) | I3/O3 | Game clock: 0° at 0 s, 180° at `OVERALL_GAME_MAX_MS` | |
| M2 Temperature_Servo | OC2 | 22 (RB11) | I4/O4 | Heat knob position (current temp) | |
| M3 Temperature_Zone_Servo | OC3 | 21 (RB10) | I5/O5 | Heat setpoint (0° off, 90° on) | |
| M4 Dispense_Servo | OC4 | 9 (RA2) | ___ | Result-state dispense sweep (placeholder) | |

### Buzzer

| Item | Value |
|---|---|
| PIC pin | 24 (RB13), OC5 on Timer3 |
| Part | BZ1, Weichuang SFM-27-W active piezo buzzer (makes its own tone) |
| PWM | `BUZZER_FREQ_HZ` 1000 Hz, `BUZZER_DUTY_ON` 50 % (switches the buzzer on and off) |
| Path | U1 I6/O6 → BZ1 (no transistor) |
| Buzzer supply | |

### Inputs

| Input | PIC pin | Active level | Pull-up | Debounce | Wired flag | UART key |
|---|---|---|---|---|---|---|
| Start button | 10 (RA3) | LOW | R1, 2.1 kΩ + C8 | 20 ms | `START_BUTTON_WIRED 1` | `s` |
| Seasoning button SW2 | 14 (RB5) | LOW (press) | R27, 2.1 kΩ + C7 | 20 ms | `SEASONING_SWITCH_WIRED 1` | `e` |
| IR_Patty | 11 (RB4) | LOW | Sensor module | 10 ms | `PATTY_SENSOR_WIRED 1` | `p` |
| IR_Cheese | 7 (RB3) | LOW | Sensor module | 10 ms | `CHEESE_SENSOR_WIRED 1` | `c` |
| IR_Veggies | 6 (RB2) | LOW | Sensor module | 10 ms | `VEGGIES_SENSOR_WIRED 1` | `v` |
| IR_Bun | 12 (RA4) | LOW | Sensor module | 10 ms | `BUN_SENSOR_WIRED 1` | `b` |
| Heat knob RV1 | 23 (RB12) | Analog | — | 20-count move = interaction | `HEAT_KNOB_WIRED 1` | — |

Flying Fish sensor supply: ___ V. Sensors must be powered at 3.3 V, or their outputs must be level-shifted, because RB2/RB3 are not 5 V tolerant.

### LEDs (active HIGH assumed)

| LED | PIC pin | Resistor | Color |
|---|---|---|---|
| Patty_LED D6 | 15 (RB6), LED mode only | R32, 330 Ω | |
| Cheese_LED D7 | 16 (RB7), LED mode only | R33, 330 Ω | |
| Bun_LED D9 | 17 (RB8) | R35, 330 Ω | |
| Veggies_LED D8 | 18 (RB9) | R34, 330 Ω | |

### Programming / debug

| Signal | PIC pin |
|---|---|
| MCLR | 1 |
| PGED1 | 4 (RB0) |
| PGEC1 | 5 (RB1) |
| UART RX (115200) | 15 (RB6), when `UART_DEBUG_MODE 1` |
| UART TX (115200) | 16 (RB7), when `UART_DEBUG_MODE 1` |

## Unused / free pins

None. All 21 I/O pins are assigned. Adding anything (for example the Patty/Cheese LEDs while UART is on) means sharing or freeing a pin.

## Electrical reminders (datasheet DS60001168L)

- **Non-5V-tolerant pins:** −0.3 V to VDD + 0.3 V. This includes the analog-capable pins RA0–RA1, RB0–RB3 and RB12–RB15.
- **5V-tolerant pins:** up to 5.5 V when VDD ≥ 2.3 V. They are shaded in the pin diagram on pages 3–4.
- **Pin current:** 15 mA maximum per pin.
- **Input high threshold:** VIH = 0.65·VDD ≈ 2.15 V at 3.3 V.
