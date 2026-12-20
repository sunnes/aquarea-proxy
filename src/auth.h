#pragma once
#include <ESP8266WebServer.h>

// Access token for the HTTP API, /metrics, /setup and OTA. Accepted as "Authorization: Bearer <token>"
// or Basic (user "aquarea", password = token). After a change the old token stops working at once.
namespace Auth {
// Call before server.begin(): the web server only keeps request headers it was told to collect.
void begin(ESP8266WebServer &s);
// True when the request carries the token. Otherwise sends 401 (WWW-Authenticate: Basic realm="aquarea")
// and returns false, so a handler just does: if (!Auth::check(server)) return;
bool check(ESP8266WebServer &s);
// Saves a new token (the old one stops working at once) and applies it to OTA (Ota::setPassword, see ota.h).
void setToken(const char *t);
const char *token();
}
