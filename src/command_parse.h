#pragma once
#include <stddef.h>
#include <stdint.h>
#include "changes.h"

// Strict parsing of command values, shared by HTTP and MQTT. Pure: no Arduino headers.
namespace CommandParse {

// Exactly "1" or "0".
bool parseSwitch(const char *s, bool &on);

// An optional '-' and 1..4 digits, nothing else: no space, '+', decimal point or empty text.
// (4 digits are far above any setting's range; the range itself is checked by Control.)
bool parseInt(const char *s, int &out);

// Change-log source text: "mqtt" if fromMqtt, else "http/<by>" ("http" if by is null or empty).
// Always NUL-terminated, cut to n.
void sourceText(bool fromMqtt, const char *by, char *buf, size_t n);

// Control::Result flags -> change-log result: ok -> OK, else refused -> REFUSED, else FAILED.
Changes::Result resultKind(bool ok, bool refused);

// ---- Register 144 (power / mode / quiet / heater command) as change-log fields ----
// A panel or resync write of 144 is logged as one entry per field that changed, under the same key
// and text HTTP/MQTT use: power on/off, mode (heat, cool, auto, tank, heat+tank, cool+tank,
// auto+tank), quiet on/off, heater on/off. The bits match Control (see static_asserts in control.cpp).
const uint8_t BIT_POWER = 1, BIT_QUIET = 64, BIT_HEATER = 128;
const uint8_t BIT_HEAT = 2, BIT_COOL = 4, BIT_TANK = 16, BIT_AUTO = 32;
const uint8_t MODE_MASK = BIT_HEAT | BIT_COOL | BIT_TANK | BIT_AUTO;

// What is known about the value before the write: bits, and which of them are trusted.
struct Base { uint8_t bits; uint8_t known; };
Base baseFrom144(bool known, uint8_t v);          // the previous 144 value (all bits), or nothing
Base baseFromStatus(bool known, uint8_t flags27); // the status flags: power, quiet, heat/cool/tank (no auto, no heater)

// Mode text of 144 bits, as Registers::mode composes it ("heat+tank", "auto", ...); "unknown" if no mode bit.
void modeText(uint8_t bits, char *buf, size_t n);

struct FieldChange {
  const char *key;               // "power", "mode", "quiet", "heater"
  char oldText[24], newText[24];
  Changes::Result result;
};
// Fields (in that order) that differ between base and answered, or between asked and answered.
// asked == answered unless the heat pump answered differently: a field where they differ is FAILED
// (old = asked, new = answered); a field that was applied and differs from base is `ok` (old = base,
// "" if not known). A field that did not change gets no entry. Returns the number written (<= 4).
size_t fieldChanges(Base base, uint8_t asked, uint8_t answered, Changes::Result ok, FieldChange out[4]);
// The same, added to the change log under `source`.
void logFieldChanges(const char *source, Base base, uint8_t asked, uint8_t answered, Changes::Result ok, uint32_t nowMs);

// Is a panel write worth a change-log entry? Only if the heat pump answered differently from what the
// panel asked (mismatch), or the old value was known and the new one differs. A re-push of the same
// value, or a first sighting with an unknown old value, is not a change.
bool panelChangeWorthLogging(bool hadOld, uint8_t oldVal, uint8_t newVal, bool mismatch);

}  // namespace CommandParse
