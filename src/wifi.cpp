#include "wifi.h"
#include <ESP8266WiFi.h>
#include <string.h>
#include "registers.h"
#include "settings.h"
#include "telnet_log.h"
#include "wifi_fsm.h"

namespace Wifi {
namespace {

const IPAddress AP_IP(10,1,1,1);
const IPAddress AP_subnet(255,255,255,0);
const char *const AP_ssid = "ESP8266_AP";

WifiFsm::Fsm fsm;
bool apIsOpen = false;
bool everConnected = false;
uint32_t reconnectCount = 0;
void (*connectedCb)() = nullptr;

// scan result, written by the SDK callback, consumed by poll()
volatile bool scanPending = false, scanReady = false, scanHit = false;
volatile uint8_t scanCh = 0;
uint32_t scanStartMs = 0;
const uint32_t SCAN_STALE_MS = 30000;   // no completion callback after this long: forget the scan

// AP open/close (WiFi.mode inside softAP can wait up to 1 s without Sniffer::poll) is done only in a bus gap,
// or after this long without heat pump replies. Until then the actions of that step wait here, in order.
uint8_t deferredActs = 0;
const uint32_t AP_NO_REPLY_MS = 5000;

const char *modeName(WifiFsm::Mode m) {
  switch (m) {
    case WifiFsm::TRYING:    return "trying";
    case WifiFsm::CONNECTED: return "connected";
    case WifiFsm::LOST:      return "lost, reconnecting";
    default:                 return "access point open";
  }
}

void connectAny() {
  const SettingsBlock &s = Settings::get();
  if (!s.ssid[0]) return;            // nothing saved: the access point opens after the try time
  WiFi.begin(s.ssid, s.wifiPass);
}

void connectPinned() {
  const SettingsBlock &s = Settings::get();
  if (!s.ssid[0]) return;
  WiFi.begin(s.ssid, s.wifiPass, fsm.channel, s.bssid);
}

void openAp() {
  WiFi.setAutoReconnect(false);      // SDK retries scan all channels and knock the AP's clients off
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAPConfig(AP_IP, AP_IP, AP_subnet);
  apIsOpen = WiFi.softAP(AP_ssid, Settings::get().apPass, WifiFsm::apChannel(fsm));
  if (!apIsOpen) TelnetLog::note("wifi: access point could not be started");
}

void closeAp() {
  WiFi.softAPdisconnect(true);   // wifioff=true here only drops the AP side, the station stays
  WiFi.setAutoReconnect(true);
  apIsOpen = false;
}

void onScan(int n) {
  const char *want = Settings::get().ssid;
  bool hit = false;
  uint8_t ch = 0;
  for (int i = 0; i < n; i++) {
    if (WiFi.SSID(i) == want) { hit = true; ch = (uint8_t)WiFi.channel(i); break; }
  }
  WiFi.scanDelete();
  scanHit = hit; scanCh = ch;
  scanReady = true;
}

void startScan() {
  if (scanPending) return;
  WiFi.scanNetworksAsync(onScan, false);
  if (WiFi.scanComplete() == WIFI_SCAN_FAILED) return;   // no callback will come: the next SCAN action retries
  scanPending = true;
  scanStartMs = millis();
}

void execute(uint8_t acts) {
  using namespace WifiFsm;
  if (acts & CLOSE_AP) closeAp();
  if (acts & OPEN_AP) openAp();
  if (acts & RESET_WIFI) WiFi.disconnect();
  if (acts & CONNECT_ANY) connectAny();
  if (acts & CONNECT_PINNED) connectPinned();
  if (acts & SCAN) startScan();
}

void run(uint8_t acts) {
  using namespace WifiFsm;
  if (acts & CONNECTED_NOW) {
    Settings::saveChannel(WiFi.channel(), WiFi.BSSID());
    if (everConnected) reconnectCount++;
    everConnected = true;
    if (connectedCb) connectedCb();
  }
  acts &= ~CONNECTED_NOW;
  if (!acts) return;
  // While something is deferred, later actions queue behind it, so the order is kept. A later
  // open/close and a later connect replace an earlier one that has not run yet.
  if (deferredActs || (acts & (OPEN_AP | CLOSE_AP))) {
    if (acts & OPEN_AP) deferredActs &= ~CLOSE_AP;
    if (acts & CLOSE_AP) deferredActs &= ~OPEN_AP;
    if (acts & (CONNECT_ANY | CONNECT_PINNED)) deferredActs &= ~(CONNECT_ANY | CONNECT_PINNED);
    deferredActs |= acts;
    return;
  }
  execute(acts);
}

void flushDeferred() {
  if (!deferredActs) return;
  if (!Registers::busGap() && Registers::msSinceReply() < AP_NO_REPLY_MS) return;
  uint8_t a = deferredActs;
  deferredActs = 0;
  execute(a);
}

void note(WifiFsm::Mode from) {
  char line[64];
  snprintf(line, sizeof(line), "wifi: %s -> %s", modeName(from), modeName(fsm.mode));
  TelnetLog::note(line);
}

}  // namespace

void begin() {
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  WiFi.mode(WIFI_STA);
  const SettingsBlock &s = Settings::get();
  run(WifiFsm::boot(fsm, millis(), s.channel, s.haveBssid));
}

void poll() {
  flushDeferred();
  if (scanPending && millis() - scanStartMs >= SCAN_STALE_MS) scanPending = false;   // callback never came
  WifiFsm::In in = {};
  in.nowMs = millis();
  in.connected = WiFi.status() == WL_CONNECTED;
  in.channel = in.connected ? (uint8_t)WiFi.channel() : 0;
  if (scanReady) {
    scanReady = false; scanPending = false;
    in.scanDone = true; in.scanFound = scanHit; in.scanChannel = scanCh;
  }
  WifiFsm::Mode before = fsm.mode;
  run(WifiFsm::step(fsm, in));
  if (fsm.mode != before) note(before);
}

void networkChanged() {
  WifiFsm::Mode before = fsm.mode;
  run(WifiFsm::networkChanged(fsm, millis()));
  if (fsm.mode != before) note(before);
}

bool connected() { return WiFi.status() == WL_CONNECTED; }
bool apOpen() { return apIsOpen; }
uint32_t reconnects() { return reconnectCount; }
uint8_t channel() {
  if (connected()) return (uint8_t)WiFi.channel();
  return apIsOpen ? WifiFsm::apChannel(fsm) : 0;
}
void onConnected(void (*cb)()) { connectedCb = cb; }

}  // namespace Wifi
