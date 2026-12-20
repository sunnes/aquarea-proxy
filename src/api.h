#pragma once
#include <ESP8266WebServer.h>

// HTTP API for the command line (all endpoints need the access token; every POST also needs the header
// "X-Aquarea: 1", else 403, against cross-site forms):
//   GET  /metrics                   Prometheus metrics (text format)
//   GET  /api/state                 decoded registers + control status (JSON)
//   GET  /api/read?reg=N            read one register from the heat pump
//   POST /api/power?on=1|0          heating on / off
//   POST /api/mode?m=<mode>         heat cool auto tank heat+tank cool+tank auto+tank (keeps power)
//   POST /api/quiet?on=1|0, /api/heater?on=1|0   switches in register 144
//   POST /api/set?k=<key>&v=<n>     temperature setting (GET /api/settings lists them)
//   POST /api/reset_error           clear the error (as the panel does)
//   GET  /api/errors[?code=H76]     current/last error decoded + the service manual error code table
//   GET  /api/sync, POST /api/sync?on=1|0   resync to the last command after a power loss (resync.h)
namespace Api {
void begin(ESP8266WebServer &server);
// Access token check (Bearer, or Basic user "aquarea" + token), see auth.h. Sends the 401 challenge itself and returns false
// when the request is not authorized, so a handler just does: if (!Api::authorized()) return;
// Also used by the /setup page.
bool authorized();
}
