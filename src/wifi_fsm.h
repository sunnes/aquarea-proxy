// Wi-Fi recovery state machine (pure logic, no Arduino headers).
// The ESP driver feeds it the clock and the link state, and executes the returned actions.
#pragma once
#include <stdint.h>

namespace WifiFsm {
const uint32_t TRY_MS = 60000, SCAN_MS = 300000, RESET_MS = 1800000;
const uint32_t PIN_RETRY_MS = 20000;  // AP open: retry on the saved channel and router address

enum Mode : uint8_t { TRYING, CONNECTED, LOST, AP };
enum Act : uint8_t {  // bit flags, several per step
  CONNECT_ANY = 1, CONNECT_PINNED = 2, OPEN_AP = 4, CLOSE_AP = 8, SCAN = 16, RESET_WIFI = 32, CONNECTED_NOW = 64 };

struct In {
  uint32_t nowMs;
  bool connected;
  uint8_t channel;                                     // station channel while connected
  bool scanDone, scanFound; uint8_t scanChannel;       // scan result for the saved SSID; scanDone is true for one step
};

struct Fsm {
  Mode mode;
  uint32_t sinceMs;     // entered TRYING
  uint32_t lastScanMs;  // AP: last scan request
  uint32_t lostMs;      // entered LOST
  uint8_t channel;
  bool pinnedOk;        // channel and router address known
  uint32_t lastPinMs;   // AP: last pinned attempt
  uint32_t lastResetMs; // LOST: last Wi-Fi reset (or lostMs)
};

uint8_t boot(Fsm &f, uint32_t nowMs, uint8_t savedChannel, bool haveBssid);  // -> TRYING, CONNECT_ANY
uint8_t networkChanged(Fsm &f, uint32_t nowMs);                              // -> TRYING, CLOSE_AP if AP, CONNECT_ANY
uint8_t step(Fsm &f, const In &in);
uint8_t apChannel(const Fsm &f);                                             // f.channel, or 1 if 0
}
