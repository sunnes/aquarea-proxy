#include "auth.h"
#include <string.h>
#include "auth_rules.h"
#include "ota.h"
#include "settings.h"
#include "telnet_log.h"

namespace Auth {

void begin(ESP8266WebServer &s) {
  // Authorization is always collected by this core; X-Aquarea is the CSRF marker required on config writes.
  s.collectHeaders("Authorization", "X-Aquarea");
}

const char *token() { return Settings::get().token; }

bool check(ESP8266WebServer &s) {
  String h = s.header("Authorization");
  if (AuthRules::check(h.length() ? h.c_str() : nullptr, Settings::get().token)) return true;
  s.sendHeader("WWW-Authenticate", "Basic realm=\"aquarea\"");
  s.send(401, "text/plain", "Authentication required");
  return false;
}

void setToken(const char *t) {
  if (!t || !*t) {
    TelnetLog::note("access token change ignored: empty value");
    return;
  }
  SettingsBlock nb = Settings::get();
  strncpy(nb.token, t, sizeof(nb.token) - 1);
  nb.token[sizeof(nb.token) - 1] = 0;
  Settings::save(nb);
  Ota::setPassword(nb.token);
}

}  // namespace Auth
