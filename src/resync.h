#pragma once
#include <Arduino.h>

// Optional resync of the heat pump to the last power/mode command (off by default, kept in flash).
//
// After a power cut the panel re-sends its own power/mode within seconds of boot, which need not
// be the last command that passed through this proxy (observed 2026-12-13: saved OFF tank quiet,
// panel wrote ON tank and the pump started). The last command is saved in flash, and that panel
// write in the first minute after boot does not replace it (Registers::command(), registers.h).
// When enabled, poll() compares that command with what the heat pump reports (status flags,
// register 27) and, when they stay different, sends the command again: the whole byte, so mode,
// quiet and the heater switch are restored with the power bit.
//
// Only what the status flags show reliably is compared: the power bit, and the quiet bit while
// both say ON. The mode bits are not compared: they show what the heat pump is doing right now
// (heat+tank shows heat or tank), not the mode that was chosen. The heater switch is not shown.
//
// Rules (so it never fights the panel or a fault):
//  - nothing happens until a command (144) and fresh status flags (<= 30 s old) are known;
//  - a mismatch must last HOLD (2 min; 30 s if it starts in the first 5 min after boot), long
//    enough for any command to show in the flags (~5 s);
//  - no resend while an error is active (register 20): the heat pump stopped for a reason;
//  - at most MAX_ATTEMPTS resends, RETRY (10 min) apart, then it gives up until the state matches
//    or a new command is seen; the power-on guard of Control::setPower applies.
// Every step is written to the telnet log.
namespace Resync {

void begin();                // call in setup(), after EEPROM.begin()
void poll();                 // call from loop()
bool enabled();
void setEnabled(bool on);    // saved in flash

enum State : uint8_t {
  RS_OFF,        // disabled
  RS_WAITING,    // no command or no fresh status flags yet
  RS_IN_SYNC,
  RS_ERROR,      // an error is active: no resend
  RS_MISMATCH,   // different, waiting for HOLD or RETRY
  RS_GAVE_UP     // MAX_ATTEMPTS resends did not help
};

struct Status {
  State state;
  uint8_t desired;        // register 144 (valid unless RS_OFF/RS_WAITING)
  uint8_t actual;         // register 27
  uint8_t attempts;       // resends for the current mismatch
  uint32_t total;         // resends since boot
  uint32_t mismatchS;     // seconds the current mismatch lasts (0 if none)
  const char *last;       // result of the last resend ("" if none)
};
Status status();
const char *stateName(State s);

}  // namespace Resync
