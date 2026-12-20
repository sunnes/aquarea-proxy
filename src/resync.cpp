#include "resync.h"
#include <EEPROM.h>
#include "control.h"
#include "changes.h"
#include "command_parse.h"
#include "protocol.h"
#include "registers.h"
#include "sniffer.h"
#include "telnet_log.h"

namespace Resync {

static const uint32_t HOLD_MS = 2UL * 60 * 1000;
// A mismatch that starts soon after boot is the power-cut case (the panel re-sent its own command):
// no command from anyone else is in flight, so a shorter hold is enough.
static const uint32_t HOLD_AFTER_BOOT_MS = 30UL * 1000;
static const uint32_t AFTER_BOOT_MS = 5UL * 60 * 1000;
static const uint32_t RETRY_MS = 10UL * 60 * 1000;
static const uint8_t MAX_ATTEMPTS = 3;
static const uint32_t STATUS_MAX_AGE_S = 30;
static const uint32_t CHECK_MS = 1000;
static const uint8_t REG_CURRENT_ERROR = 20;

// EEPROM: settings block at 512 (settings.cpp), old Wi-Fi bytes 0..113 left as is, saved registers 256..287 (registers.cpp). Two bytes here.
static const int EEPROM_ADDR = 400;
static const uint8_t EEPROM_MAGIC = 0x5A;

static bool on;
static Status st = {RS_OFF, 0, 0, 0, 0, 0, ""};
static bool mismatch;            // a mismatch is being tracked
static uint32_t mismatchMs, lastCheckMs, lastAttemptMs;
static uint8_t trackedWant;
static uint32_t holdMs = HOLD_MS;      // the command the attempts count belongs to
static char lastText[112];

// fmt takes the command text, the status flags text and extra, in that order.
static void say(const char *fmt, const char *extra = "") {
  char flagsText[40], cmdText[48], line[220];
  Registers::text(Control::REG_STATUS, flagsText, sizeof(flagsText));
  Protocol::describe(Control::REG_POWER, Registers::command(), cmdText, sizeof(cmdText));
  snprintf(line, sizeof(line), fmt, cmdText, flagsText, extra);
  TelnetLog::note(line);
}

void begin() {
  on = EEPROM.read(EEPROM_ADDR) == EEPROM_MAGIC && EEPROM.read(EEPROM_ADDR + 1) == 1;
  st.state = on ? RS_WAITING : RS_OFF;
}

bool enabled() { return on; }

// A toggle is rare: the commit (a few ms with interrupts off) may cost one bus frame, which the
// panel repeats anyway.
void setEnabled(bool v) {
  if (v == on) return;
  on = v;
  EEPROM.write(EEPROM_ADDR, EEPROM_MAGIC);
  EEPROM.write(EEPROM_ADDR + 1, v ? 1 : 0);
  EEPROM.commit();
  mismatch = false;
  st.attempts = 0;
  st.state = on ? RS_WAITING : RS_OFF;
  TelnetLog::note(on ? "resync: enabled" : "resync: disabled");
}

// Power differs, or both are ON and quiet differs (the quiet flag is not reliable while OFF).
static bool differs(uint8_t want, uint8_t act) {
  if ((want ^ act) & 1) return true;
  return (want & act & 1) && ((want ^ act) & Control::QUIET_BIT);
}

static void clearMismatch() {
  mismatch = false;
  st.attempts = 0;
  st.mismatchS = 0;
}

void poll() {
  if (!on) { st.state = RS_OFF; return; }
  uint32_t now = millis();
  if (now - lastCheckMs < CHECK_MS) return;
  lastCheckMs = now;

  if (!Registers::commandKnown() || !Registers::known(Control::REG_STATUS) ||
      Registers::ageSeconds(Control::REG_STATUS, now) > STATUS_MAX_AGE_S || !Sniffer::forwarding()) {
    st.state = RS_WAITING;
    clearMismatch();
    return;
  }
  uint8_t want = Registers::command();
  uint8_t act = Registers::value(Control::REG_STATUS);
  st.desired = want;
  st.actual = act;

  if (Registers::known(REG_CURRENT_ERROR) && Registers::value(REG_CURRENT_ERROR) != 0) {
    st.state = RS_ERROR;
    clearMismatch();
    return;
  }
  if (mismatch && want != trackedWant) clearMismatch();   // a new command: start over

  if (!differs(want, act)) {
    if (mismatch && st.attempts) say("resync: in sync again (command %s, status %s)%s");
    st.state = RS_IN_SYNC;
    clearMismatch();
    return;
  }

  if (!mismatch) {
    mismatch = true;
    mismatchMs = now;
    trackedWant = want;
    holdMs = now < AFTER_BOOT_MS ? HOLD_AFTER_BOOT_MS : HOLD_MS;
    char extra[48];
    snprintf(extra, sizeof(extra), "; waiting %lu s", (unsigned long)(holdMs / 1000));
    say("resync: mismatch, saved command %s but status %s%s", extra);
  }
  st.mismatchS = (now - mismatchMs) / 1000;
  if (st.attempts >= MAX_ATTEMPTS) {
    if (st.state != RS_GAVE_UP) say("resync: gave up, command %s, status %s%s; waiting for a new command");
    st.state = RS_GAVE_UP;
    return;
  }
  st.state = RS_MISMATCH;
  if (now - mismatchMs < holdMs) return;
  if (st.attempts && now - lastAttemptMs < RETRY_MS) return;
  if (Sniffer::injectBusy()) return;

  Control::Result r = Control::resendCommand(want);
  st.attempts++;
  st.total++;
  lastAttemptMs = millis();
  // One entry per field the command changes relative to the observed status flags (power, mode, quiet, heater).
  CommandParse::logFieldChanges("resync",
      CommandParse::baseFromStatus(Registers::known(Control::REG_STATUS), Registers::value(Control::REG_STATUS)),
      want, want, r.ok ? Changes::OK : r.refused ? Changes::REFUSED : Changes::FAILED, lastAttemptMs);
  snprintf(lastText, sizeof(lastText), "%s: %s", r.ok ? "ok" : "failed", r.message);
  st.last = lastText;
  char extra[140];
  snprintf(extra, sizeof(extra), " -> %s (attempt %u of %u)", lastText, st.attempts, MAX_ATTEMPTS);
  say("resync: re-sent command %s, status was %s%s", extra);
}

Status status() { return st; }

const char *stateName(State s) {
  switch (s) {
    case RS_OFF: return "off";
    case RS_WAITING: return "waiting";
    case RS_IN_SYNC: return "in_sync";
    case RS_ERROR: return "error_active";
    case RS_MISMATCH: return "mismatch";
    default: return "gave_up";
  }
}

}  // namespace Resync
