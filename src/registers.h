#pragma once
#include <Arduino.h>
#include "sniffer.h"

// Register state tracker: pairs each CP request with the HP reply, keeps the last
// known value of every register and reports changes / anomalies as events.
namespace Registers {

enum Kind : uint8_t {
  EV_NEW,        // register seen for the first time
  EV_CHANGED,    // value differs from last known
  EV_SET,        // panel wrote a value (HP acknowledged)
  EV_NAK,        // HP replied "55 FF 00" (no data) to a request
  EV_NOREPLY,    // request got no answer before the next request
  EV_UNMATCHED   // HP reply doesn't belong to the pending request
};

struct Event {
  uint32_t ts_ms;
  Kind     kind;
  uint8_t  reg;
  uint8_t  otherReg;      // EV_UNMATCHED: the register that was requested
  uint16_t latencyMs;     // request -> reply (approximate)
  bool     own;           // the request was injected by this proxy (HTTP/MQTT/resync), not the panel
  bool     mismatch;      // EV_SET: HP answered a different value than written
  bool     hadOld;        // EV_SET: the register had a known value before
  uint8_t  oldVal, askedVal;   // EV_SET: the value before, and the value written (newText is what the HP answered)
  char     oldText[32];   // previous value (or what was written for EV_SET mismatch)
  char     newText[32];
};

typedef void (*EventFn)(const Event &);

struct Stats {
  uint32_t txn;        // completed request/reply pairs
  uint32_t sets;
  uint32_t naks;
  uint32_t noreply;
  uint32_t unmatched;
};

void feed(const Sniffer::Frame &f, EventFn cb);   // call for every frame, cb may be null

bool known(uint8_t reg);
uint8_t value(uint8_t reg);
uint32_t updatedMs(uint8_t reg);          // millis() of last update, 0 = never
uint32_t ageSeconds(uint8_t reg, uint32_t nowMs);   // seconds since the last update (never negative)
const char *name(uint8_t reg);            // never null
void text(uint8_t reg, char *buf, size_t n);   // current value, decoded (e.g. "21 C", "120 W")
// Operating mode as text: "heat", "tank", "heat+tank", "cool", "auto", ... or "unknown".
// Taken from the last power/mode command (register 144, write-only, every write passes
// through this proxy); before any write was seen, from the status flags (register 27).
void mode(char *buf, size_t n);
bool isHighByte(uint8_t reg);             // 30/32/34: shown together with their low byte
const Stats &stats();

// Settings and config registers are kept so they survive ESP restarts and power loss: the panel
// sends them only when they are changed on it, and they can never be read (a value-0 request to
// them is a write). Two copies: RTC memory (RAM, written on every change, survives a software
// restart) and the EEPROM sector in flash (written by persist(): the first change at once, later
// changes at most once per 10 minutes, so a tuning session costs two flash writes). Register 144,
// the last power/mode command, is kept too (written to flash at once): it is the state the resync
// restores after a power loss. The ESP sits in the link, so while it is down
// the panel cannot change the heat pump's settings: restored values are current.
void restore();                           // call once in setup(), after EEPROM.begin(), before the bus is read
void persist();                           // call from loop(): writes flash when due, in a bus gap
bool busGap();                            // true right after a heat pump reply: safe moment for a flash commit
uint32_t msSinceReply();                  // ms since the last heat pump reply
bool restored(uint8_t reg);               // value came from the saved copy, not yet seen on the bus

// The saved power/mode command (register 144): the desired state for the resync. It differs from
// value(144) when the panel re-sent its own command in the first minute after boot (a power cut):
// that write reaches the heat pump but is not kept. Later panel writes and every command this
// proxy sends (commandSent, called by Control) replace it.
bool commandKnown();
uint8_t command();
void commandSent(uint8_t v);

}  // namespace Registers
