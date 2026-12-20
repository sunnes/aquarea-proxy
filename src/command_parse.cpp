#include "command_parse.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

namespace CommandParse {

bool parseSwitch(const char *s, bool &on) {
  if (!s || s[1] != '\0' || (s[0] != '0' && s[0] != '1')) return false;
  on = s[0] == '1';
  return true;
}

bool parseInt(const char *s, int &out) {
  if (!s) return false;
  bool neg = *s == '-';
  if (neg) s++;
  int n = 0, digits = 0;
  for (; *s >= '0' && *s <= '9'; s++, digits++) {
    if (digits >= 4) return false;
    n = n * 10 + (*s - '0');
  }
  if (*s != '\0' || digits == 0) return false;
  out = neg ? -n : n;
  return true;
}

void sourceText(bool fromMqtt, const char *by, char *buf, size_t n) {
  if (!n) return;
  const char *head = fromMqtt ? "mqtt" : "http";
  size_t o = 0;
  for (; *head && o + 1 < n; head++) buf[o++] = *head;
  if (!fromMqtt && by && *by) {
    if (o + 1 < n) buf[o++] = '/';
    for (; *by && o + 1 < n; by++) buf[o++] = *by;
  }
  buf[o] = '\0';
}

Changes::Result resultKind(bool ok, bool refused) {
  return ok ? Changes::OK : refused ? Changes::REFUSED : Changes::FAILED;
}

Base baseFrom144(bool known, uint8_t v) { return known ? Base{v, 0xFF} : Base{0, 0}; }

Base baseFromStatus(bool known, uint8_t flags27) {
  const uint8_t K = BIT_POWER | BIT_QUIET | BIT_HEAT | BIT_COOL | BIT_TANK;
  return known ? Base{(uint8_t)(flags27 & K), K} : Base{0, 0};
}

void modeText(uint8_t bits, char *buf, size_t n) {
  static const struct { uint8_t bit; const char *name; } parts[] = {
    {BIT_HEAT, "heat"}, {BIT_COOL, "cool"}, {BIT_AUTO, "auto"}, {BIT_TANK, "tank"}};
  size_t len = 0;
  if (n) buf[0] = '\0';
  for (const auto &p : parts) {
    if (!(bits & p.bit) || len + 1 >= n) continue;
    int w = snprintf(buf + len, n - len, "%s%s", len ? "+" : "", p.name);
    len += (size_t)w < n - len ? (size_t)w : n - len - 1;
  }
  if (!len && n) snprintf(buf, n, "unknown");
}

// One field's text from bits; "" if the base does not know it.
static void fieldText(int field, uint8_t bits, bool known, char *buf, size_t n) {
  buf[0] = '\0';
  if (!known) return;
  if (field == 0) snprintf(buf, n, "%s", (bits & BIT_POWER) ? "on" : "off");
  else if (field == 1) { modeText(bits, buf, n); if (!strcmp(buf, "unknown")) buf[0] = '\0'; }
  else snprintf(buf, n, "%s", (bits & (field == 2 ? BIT_QUIET : BIT_HEATER)) ? "on" : "off");
}

size_t fieldChanges(Base base, uint8_t asked, uint8_t answered, Changes::Result ok, FieldChange out[4]) {
  static const char *const KEYS[4] = {"power", "mode", "quiet", "heater"};
  static const uint8_t MASKS[4] = {BIT_POWER, MODE_MASK, BIT_QUIET, BIT_HEATER};
  size_t n = 0;
  for (int f = 0; f < 4; f++) {
    uint8_t m = MASKS[f];
    bool failed = (asked & m) != (answered & m);
    uint8_t need = f == 1 ? (uint8_t)(BIT_HEAT | BIT_COOL | BIT_TANK) : m;   // the status flags have no auto bit
    bool baseKnown = (base.known & need) == need;
    char oldT[24], newT[24];
    fieldText(f, answered, true, newT, sizeof(newT));
    if (failed) fieldText(f, asked, true, oldT, sizeof(oldT));
    else fieldText(f, base.bits, baseKnown, oldT, sizeof(oldT));
    if (!failed && !strcmp(oldT, newT)) continue;
    FieldChange &c = out[n++];
    c.key = KEYS[f];
    snprintf(c.oldText, sizeof(c.oldText), "%s", oldT);
    snprintf(c.newText, sizeof(c.newText), "%s", newT);
    c.result = failed ? Changes::FAILED : ok;
  }
  return n;
}

void logFieldChanges(const char *source, Base base, uint8_t asked, uint8_t answered, Changes::Result ok, uint32_t nowMs) {
  FieldChange c[4];
  size_t n = fieldChanges(base, asked, answered, ok, c);
  for (size_t i = 0; i < n; i++) Changes::add(source, c[i].key, c[i].oldText, c[i].newText, c[i].result, nowMs);
}

bool panelChangeWorthLogging(bool hadOld, uint8_t oldVal, uint8_t newVal, bool mismatch) {
  return mismatch || (hadOld && oldVal != newVal);
}

}  // namespace CommandParse
