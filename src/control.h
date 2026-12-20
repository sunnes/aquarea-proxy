#pragma once
#include <Arduino.h>

// Whitelisted heat pump commands, built on Sniffer request injection.
// Only the commands below exist; there is deliberately no "write any register".
namespace Control {

struct Result {
  bool ok;
  const char *message;   // short explanation (error or note)
  uint8_t reg;
  uint8_t sent;          // value written (0 for a read)
  uint8_t reply;         // value the heat pump answered
  bool refused;          // a safety rule blocked the command; nothing was sent
  bool notSent;          // nothing was sent although refused is false (value 0 or out of range): the HTTP answer is
                         // unchanged (a failure), Commands records it as refused
};

Result readRegister(uint8_t reg);   // status registers below 128 only; from 128 up value 0 is a write
// Timing guards from the service manual (WH-SDC03/05E3E5, sections 13.1.1 and 16.3):
//  - the compressor does not restart for 3 minutes after it stops, so power ON within 3 minutes of
//    our own power OFF is refused. This covers every write of register 144 that carries power ON:
//    mode, quiet and heater too (they keep the power bit from the status flags, which still show ON
//    for about 5 s after an OFF). If the panel turned the pump back ON within those 3 minutes, such
//    writes also wait until the delay ends. Otherwise mode changes are not limited (the panel allows
//    them any time);
//  - protection errors (F16, F20, F23, ...) lock out only after repeating N times within 20-30
//    minutes, and a reset clears that count, so resets are limited to one per 30 minutes
//    (H76, the panel link error this proxy can itself cause, is exempt). Power OFF is never refused.
Result setPower(bool on);           // reg 144 bit 0; write-only, other bits from the panel's last write
Result resetError();                // reg 129 = 2, as the panel does

// Operating mode = register 144 bits (bit 0 stays the power bit). Observed on the panel:
//   heat 2, cool 4, auto 32 (name inferred), tank 16, heat+tank 18, cool+tank 20, auto+tank 48
bool modeBits(const char *name, uint8_t &bits);   // false if not one of the observed modes
Result setMode(uint8_t bits);                     // keeps the current power state

// Switches in register 144, captured on the panel 2026-11-17 (each sets only its own bit):
//  - quiet, bit 64 (manual 12.14: outdoor fan target speed -80 rpm, at least 200 rpm): 144 3 -> 67
//    and back; the status flags (register 27) show bit 64 about 5 s later. The manual says OFF/ON
//    cancels quiet, but this panel keeps the bit (144 67 -> 66 -> 67), and so does setPower.
//  - heater, bit 128 (manual 12.9.1 "heater switch": allows the indoor backup heater, 3 kW, in
//    normal heating): 144 3 -> 131 and back. Not yet seen in the status flags.
// Power and the other bits are kept; only the power-on restart delay above applies.
// Refused until a panel write of 144 was seen since boot, so the other bits are known.
const uint8_t QUIET_BIT = 64;
const uint8_t HEATER_BIT = 128;
Result setQuiet(bool on);
Result setHeater(bool on);

// Write a whole register 144 value (power, mode, quiet, heater) as it was last commanded: used by
// the resync (resync.h) to put the heat pump back into the commanded state. Same power-on guard as
// setPower.
Result resendCommand(uint8_t value);

// Temperature settings (registers 130..138, signed degrees C, the same bytes the panel writes).
// Whitelisted by name; the limits are the control panel ranges from the service manual. The value
// 0 cannot be written because the protocol treats it as a query, so 0 is rejected unless the
// setting is zeroIsWrite. The heating curve must keep its shape: low_outdoor < high_outdoor and
// flow_low >= flow_high (checked against the other point's last known value).
// zeroIsWrite: on this register a request with value 0 is a write of 0, not a query (observed:
// a plain read of 138 reset the heat curve shift to 0). Such a register is never read.
struct Setting { const char *key; uint8_t reg; int8_t min, max; bool zeroIsWrite; };
const Setting *findSetting(const char *key);      // by key (e.g. "tank"), nullptr if unknown
const Setting *settingAt(size_t i);               // iterate; nullptr past the end
// Name of a register for the change log and MQTT: the setting key if whitelisted, "reset_error" (129),
// otherwise "reg<N>". Register 144 is not named here: its change-log entries are per field (power, mode,
// quiet, heater; see command_parse.h logFieldChanges). Always NUL-terminated in buf; 20 bytes always suffice.
const char *keyForReg(uint8_t reg, char *buf, size_t n);
Result setSetting(const Setting &s, int value);   // range- and curve-checked write, HP echo verified

// Time spent in the blocking wait loop of a command (it services the bus itself, so it is not a
// slow main loop pass): total ms since the last resetWaited(). Used by main.cpp for loop timing.
uint32_t waitedMs();
void resetWaited();

// register numbers (verified from panel captures)
const uint8_t REG_POWER = 144;
const uint8_t REG_RESET_ERROR = 129;
const uint8_t REG_STATUS = 27;       // read-only status flags (bit 0 on, 2 heat, 4 cool, 16 tank)

}  // namespace Control
