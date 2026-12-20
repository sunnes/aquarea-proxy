#pragma once
#include <Arduino.h>

// Wi-Fi driver on the recovery state machine (wifi_fsm.h). Nothing here blocks: begin() issues the
// boot actions and returns, poll() runs from loop(). The ESP is never restarted because of Wi-Fi.
namespace Wifi {
void begin();                       // after Settings::begin()
void poll();                        // from loop()
void networkChanged();              // a new network was saved: try it for 1 minute, then the access point
bool connected();
bool apOpen();
uint32_t reconnects();              // transitions into connected after the first one since boot
uint8_t channel();                  // station channel when connected, access point channel when open, else 0
void onConnected(void (*cb)());     // one callback, called on every transition into connected
}
