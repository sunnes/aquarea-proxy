#include "commands.h"
#include "changes.h"
#include "command_parse.h"
#include "protocol.h"
#include "registers.h"
#include "resync.h"
#include "telnet_log.h"

namespace Commands {

static Control::Result bad(const char *msg) {
  Control::Result r = {};
  r.message = msg;
  r.refused = true;
  return r;
}

static const char *onOff(bool on) { return on ? "on" : "off"; }

static void currentSwitch(uint8_t reg, uint8_t bit, char *buf, size_t n) {
  snprintf(buf, n, "%s", Registers::known(reg) ? onOff(Registers::value(reg) & bit) : "");
}

Control::Result run(Source src, const char *by, const char *key, const char *value) {
  if (!key) key = "";
  if (!value) value = "";
  char source[24];
  CommandParse::sourceText(src == SRC_MQTT, by, source, sizeof(source));

  char oldT[32] = "", newT[32] = "";
  Control::Result r;
  bool sw;
  int n;
  uint8_t bits;
  const Control::Setting *st;

  if (!strcmp(key, "power") || !strcmp(key, "quiet") || !strcmp(key, "heater")) {
    bool isPower = key[0] == 'p', isQuiet = key[0] == 'q';
    if (isPower) currentSwitch(Control::REG_STATUS, 1, oldT, sizeof(oldT));
    else if (isQuiet) currentSwitch(Control::REG_STATUS, Control::QUIET_BIT, oldT, sizeof(oldT));
    else currentSwitch(Control::REG_POWER, Control::HEATER_BIT, oldT, sizeof(oldT));
    if (!CommandParse::parseSwitch(value, sw)) {
      r = bad("value must be 1 or 0");
      snprintf(newT, sizeof(newT), "%s", value);
    } else {
      snprintf(newT, sizeof(newT), "%s", onOff(sw));
      r = isPower ? Control::setPower(sw) : isQuiet ? Control::setQuiet(sw) : Control::setHeater(sw);
    }
  } else if (!strcmp(key, "mode")) {
    Registers::mode(oldT, sizeof(oldT));
    if (!strcmp(oldT, "unknown")) oldT[0] = '\0';
    snprintf(newT, sizeof(newT), "%s", value);
    r = Control::modeBits(value, bits) ? Control::setMode(bits) : bad("unknown mode name");
  } else if (!strcmp(key, "sync")) {
    snprintf(oldT, sizeof(oldT), "%s", onOff(Resync::enabled()));
    if (!CommandParse::parseSwitch(value, sw)) {
      r = bad("value must be 1 or 0");
      snprintf(newT, sizeof(newT), "%s", value);
    } else {
      snprintf(newT, sizeof(newT), "%s", onOff(sw));
      Resync::setEnabled(sw);
      r = Control::Result{true, "ok", 0, 0, 0, false};
    }
  } else if (!strcmp(key, "reset_error")) {
    r = value[0] ? bad("reset_error takes no value") : Control::resetError();
  } else if ((st = Control::findSetting(key))) {
    if (Registers::known(st->reg)) Registers::text(st->reg, oldT, sizeof(oldT));
    if (!CommandParse::parseInt(value, n)) {
      r = bad("integer value required");
      snprintf(newT, sizeof(newT), "%s", value);
    } else {
      if (n >= -128 && n <= 127) Protocol::describe(st->reg, (uint8_t)(int8_t)n, newT, sizeof(newT));
      else snprintf(newT, sizeof(newT), "%d", n);
      r = Control::setSetting(*st, n);       // reports a value outside its range
    }
  } else {
    r = bad("unknown key");
    snprintf(newT, sizeof(newT), "%s", value);
  }

  // A rule that sent nothing (0, out of range) is a refusal, not a bus failure; HTTP keeps r as it is.
  bool refusal = r.refused || r.notSent;
  Changes::Result kind = CommandParse::resultKind(r.ok, refusal);
  Changes::add(source, key, oldT, newT, kind, millis());
  if (src == SRC_HTTP) {                      // MQTT commands are already logged by Mqtt
    char line[160];
    snprintf(line, sizeof(line), "change: %s %s=%s -> %s", source, key, newT, r.ok ? "ok" : refusal ? "refused" : "failed");
    TelnetLog::note(line);
  }
  return r;
}

}  // namespace Commands
