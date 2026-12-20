#include "wifi_fsm.h"
#include <string.h>

namespace WifiFsm {

uint8_t boot(Fsm &f, uint32_t nowMs, uint8_t savedChannel, bool haveBssid) {
  memset(&f, 0, sizeof(f));
  f.mode = TRYING;
  f.sinceMs = nowMs;
  f.channel = savedChannel;
  f.pinnedOk = haveBssid && savedChannel != 0;
  return CONNECT_ANY;
}

uint8_t networkChanged(Fsm &f, uint32_t nowMs) {
  uint8_t acts = CONNECT_ANY;
  if (f.mode == AP) acts |= CLOSE_AP;
  f.mode = TRYING;
  f.sinceMs = nowMs;
  f.pinnedOk = false;  // the saved router address belongs to the old network
  return acts;
}

uint8_t apChannel(const Fsm &f) { return f.channel ? f.channel : 1; }

static uint8_t toConnected(Fsm &f, const In &in) {
  f.mode = CONNECTED;
  if (in.channel != 0) {
    f.channel = in.channel;
    f.pinnedOk = true;
  }
  return CONNECTED_NOW;
}

uint8_t step(Fsm &f, const In &in) {
  uint8_t acts = 0;
  const uint32_t now = in.nowMs;
  switch (f.mode) {
    case TRYING:
      if (in.connected) {
        acts = toConnected(f, in);
      } else if (now - f.sinceMs >= TRY_MS) {
        f.mode = AP;
        f.lastScanMs = now;
        f.lastPinMs = now;
        acts = OPEN_AP;
        if (f.pinnedOk) acts |= CONNECT_PINNED;
      }
      break;
    case CONNECTED:
      if (!in.connected) {
        f.mode = LOST;
        f.lostMs = now;
        f.lastResetMs = now;
      }
      break;
    case LOST:
      if (in.connected) {
        acts = toConnected(f, in);
      } else if (now - f.lastResetMs >= RESET_MS) {
        f.lastResetMs += RESET_MS;  // 30, 60, 90 ... min from lostMs
        acts = RESET_WIFI | CONNECT_ANY;
      }
      break;
    case AP:
      if (in.connected) {
        acts = CLOSE_AP | toConnected(f, in);
      } else if (in.scanDone && in.scanFound && (in.scanChannel != apChannel(f) || !f.pinnedOk)) {
        f.channel = in.scanChannel;
        f.mode = TRYING;
        f.sinceMs = now;
        acts = CLOSE_AP | CONNECT_ANY;
      } else {
        if (now - f.lastScanMs >= SCAN_MS) {
          f.lastScanMs = now;
          acts |= SCAN;
        }
        if (!(acts & SCAN) && f.pinnedOk && now - f.lastPinMs >= PIN_RETRY_MS) {
          f.lastPinMs = now;
          acts |= CONNECT_PINNED;
        }
      }
      break;
  }
  return acts;
}

}  // namespace WifiFsm
