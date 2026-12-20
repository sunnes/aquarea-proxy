#pragma once
#include <ESP8266WebServer.h>

// GET /setup (one HTML page) and /api/config* (GET, and POST for wifi, ap_password, token, mqtt).
// GET /api/config/ap_password returns the access point password (no-store); no other secret is returned.
// All need the access token. Secrets are never logged.
namespace SetupPage {
void begin(ESP8266WebServer &s);
void poll();   // from loop(): runs the deferred actions (Wi-Fi change ~500 ms after the answer, token change after it)

// Hooks for the MQTT client (B5); null until then.
extern void (*onMqttConfig)();        // called after the MQTT settings were saved
extern bool (*mqttConnected)();       // for GET /api/config "mqtt.connected" (false when null)
}
