/****************************************************************************

  DebugLog.h
  Short, non-blocking trace messages to the UART terminal.

  LOG(...) takes DB_printf arguments (only %d %u %x %c %s, no longs or
  floats). DB_printf copies the text into the 1 KB transmit buffer
  (terminal.c) and returns; ES_Run sends it to the UART when the services
  are idle, so logging never waits on the UART. If more than ~1 KB is
  queued faster than 115200 baud (~11 bytes/ms) can send it, the OLDEST
  text is overwritten, so keep lines short and only log on changes.

  Line format: "<tag> <detail>\r\n"
    IN  input event        G   game state      H   heat state
    LED LED output         BZ  buzzer          SV  servo angle
    MSG main message       OVR heat override   STR strike count

  Terminal output only reaches the PC with UART_DEBUG_MODE 1
  (HardwareInit.h); in LED mode it is discarded harmlessly.

 ****************************************************************************/

#ifndef DebugLog_H
#define DebugLog_H

#include "dbprintf.h"

// 1 = trace messages on, 0 = compiled out (no code, no buffer use)
#define DEBUG_LOG_ENABLE 1

#if DEBUG_LOG_ENABLE
#define LOG(...) DB_printf(__VA_ARGS__)
#else
#define LOG(...) do { } while (0)
#endif

#endif /* DebugLog_H */
