#include "config_apply.h"
#include <stdlib.h>
#include <string.h>
#include "config_rules.h"

namespace ConfigApply {

static Result fail(const char *m) { return Result{false, m}; }
static Result good() { return Result{true, ""}; }
static bool empty(const char *s) { return !s || !*s; }

Result wifi(SettingsBlock &b, const char *ssid, const char *password, bool open) {
  if (empty(ssid) || !ConfigRules::validSsid(ssid)) return fail("SSID must be 1 to 32 characters");
  size_t pl = password ? strlen(password) : 0;
  bool changed = strcmp(ssid, b.ssid) != 0;
  if (pl == 0) {
    if (open) {
      b.wifiPass[0] = 0;
    } else if (changed) {
      return fail("password required for a new network (tick 'open network' if it has none)");
    }  // else: same SSID, keep the saved password
  } else {
    if (open) return fail("open network cannot have a password");
    if (pl < 8 || pl > 64) return fail("Wi-Fi password must be 8 to 64 characters");
    memcpy(b.wifiPass, password, pl + 1);
  }
  memcpy(b.ssid, ssid, strlen(ssid) + 1);
  b.channel = 0;
  b.haveBssid = false;
  return good();
}

Result apPassword(SettingsBlock &b, const char *password) {
  if (empty(password) || !ConfigRules::validApPassword(password)) return fail("access point password must be 8 to 63 characters");
  memcpy(b.apPass, password, strlen(password) + 1);
  return good();
}

Result token(const char *t) {
  if (empty(t) || !ConfigRules::validToken(t)) return fail("token must be 16 to 64 printable characters, no spaces");
  return good();
}

Result mqtt(SettingsBlock &b, const char *host, const char *port, const char *user, const char *password) {
  uint8_t ip[4];
  bool on = !empty(host);
  if (on && !ConfigRules::parseIPv4(host, ip)) return fail("broker must be an IPv4 address like 192.0.2.10");
  long p = 0;
  if (!empty(port)) {
    char *end;
    p = strtol(port, &end, 10);
    if (*end || !ConfigRules::validPort(p)) return fail("port must be 1 to 65535");
  }
  if (!empty(user) && strlen(user) > 32) return fail("user must be at most 32 characters");
  if (!empty(password) && strlen(password) > 64) return fail("password must be at most 64 characters");
  // all checks passed: apply
  b.mqttOn = on;
  if (on) memcpy(b.mqttIp, ip, 4);
  if (!empty(port)) b.mqttPort = (uint16_t)p;
  if (!empty(user)) strcpy(b.mqttUser, user);
  if (!empty(password)) strcpy(b.mqttPass, password);
  return good();
}

}  // namespace ConfigApply
