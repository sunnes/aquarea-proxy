#pragma once
#include <Arduino.h>
#include "loop_stat.h"

// Prometheus text exposition (format 0.0.4) of the heat pump state and the bus health.
// render() is hardware independent: the caller passes the few ESP values in Env and a sink
// that receives the text in chunks (so a slow client never blocks the bus).
namespace Metrics {

struct Env {
  uint32_t nowMs;      // millis()
  uint32_t freeHeap;   // ESP.getFreeHeap()
  int      rssi;       // dBm, 0 = Wi-Fi not connected
  bool     wifiConnected;
  bool     apOpen;
  uint32_t wifiReconnects;  // transitions into connected after the first one since boot
  uint8_t  wifiChannel;     // 0 = none
  uint32_t loopMaxMs;       // longest main loop pass in the last 1-2 minutes (LoopStat)
  bool     mqttEnabled;     // a broker is configured; the mqtt metrics are left out otherwise
  bool     mqttConnected;
  uint32_t mqttReconnects;  // connections after the first one since boot
  uint32_t mqttCommands[5]; // ok, refused, failed, busy, rejected (Mqtt::CmdResult order)
  uint32_t loopSectionMs[LoopStat::SECTIONS];  // the same per loop section (LoopStat::Section order)
};

typedef void (*Sink)(const char *data, size_t len, void *ctx);

void render(const Env &env, Sink sink, void *ctx);

}  // namespace Metrics
