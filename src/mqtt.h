#pragma once
#include <Arduino.h>

// MQTT front end (AsyncMqttClient): Home Assistant discovery, state topics and commands on
// aquarea/set/<key>, which go through Commands like HTTP ones. Nothing here blocks loop(): the
// library is asynchronous, its callbacks only copy messages into a 4-entry queue and set flags,
// and poll() does at most one command and a few publishes per pass. The decisions (reconnect wait,
// queue, per-topic rule) are in mqtt_logic.h. Off while no broker is set (Settings mqttOn, IP).
namespace Mqtt {

enum CmdResult : uint8_t { CMD_OK, CMD_REFUSED, CMD_FAILED, CMD_BUSY, CMD_REJECTED, CMD_RESULTS };

void begin();            // in setup(), after Settings::begin() and Wifi::begin() (takes Wifi::onConnected)
void poll();             // from loop()
void configChanged();    // the MQTT settings were saved: drop the connection, take them, reconnect now

bool enabled();          // a broker is configured
bool connected();
uint32_t reconnects();   // connections after the first one since boot
uint32_t commands(uint8_t result);   // CmdResult; 0 for an unknown result

}  // namespace Mqtt
