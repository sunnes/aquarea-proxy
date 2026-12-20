// Turns submitted form fields into a SettingsBlock change. Pure C++ (no Arduino), unit-tested on the host.
#pragma once
#include "settings_block.h"

namespace ConfigApply {

struct Result {
  bool ok;
  const char *msg;   // error text (ok == false) or "" (ok == true); static string
};

// Wi-Fi: new SSID and password, clears channel/BSSID. Empty password keeps the saved one only when the
// SSID is unchanged; an open network needs open == true (and an empty password).
Result wifi(SettingsBlock &b, const char *ssid, const char *password, bool open);
Result apPassword(SettingsBlock &b, const char *password);
// Only validates the token; the caller applies it via Auth::setToken (it is not stored in a SettingsBlock here).
Result token(const char *t);
// host == "" -> MQTT off (other fields kept). Otherwise host must be a dotted IPv4. port, user, password:
// nullptr or "" = keep (an empty user cannot clear the saved one).
Result mqtt(SettingsBlock &b, const char *host, const char *port, const char *user, const char *password);

}  // namespace ConfigApply
