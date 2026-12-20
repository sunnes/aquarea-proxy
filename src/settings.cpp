#include "settings.h"
#include <EEPROM.h>
#include <string.h>
#include "registers.h"
#include "config.h"

namespace Settings {

static const int OFFSET = 512;
static const uint32_t QUIET_MS = 5000;   // no heat pump reply for this long: commit anyway
static_assert(OFFSET + sizeof(SettingsBlock) <= EEPROM_SIZE, "settings block does not fit in EEPROM");

static SettingsBlock cur;                // RAM copy; prevToken is unused and always empty
static bool pending;

// prevToken is an unused leftover of the block layout (kept so saved settings stay valid); never stored.
static void put(const SettingsBlock &b) {
  SettingsBlock s = b;
  memset(s.prevToken, 0, sizeof(s.prevToken));
  SettingsBlockSeal(s);
  EEPROM.put(OFFSET, s);
  pending = true;
}

void begin() {
  SettingsBlock b;
  EEPROM.get(OFFSET, b);
  if (SettingsBlockValid(b)) {
    cur = b;
    memset(cur.prevToken, 0, sizeof(cur.prevToken));
    return;
  }
  // Old layout: SSID at 0 and password at 64, 50 bytes each (may be blank or erased).
  uint8_t rawSsid[50], rawPass[50];
  for (int i = 0; i < 50; i++) {
    rawSsid[i] = EEPROM.read(i);
    rawPass[i] = EEPROM.read(64 + i);
  }
  char ssid[50], pass[50];
  SettingsOldString(rawSsid, sizeof(rawSsid), ssid, sizeof(ssid));
  SettingsOldString(rawPass, sizeof(rawPass), pass, sizeof(pass));
  SettingsBlockDefaults(cur, ssid, pass, DEVICE_PASSWORD);
  put(cur);
  flush();                                // boot: no bus traffic is being forwarded yet
}

const SettingsBlock &get() { return cur; }

bool save(const SettingsBlock &b) {
  cur = b;
  memset(cur.prevToken, 0, sizeof(cur.prevToken));
  SettingsBlockSeal(cur);
  put(cur);
  return true;
}

void saveChannel(uint8_t ch, const uint8_t bssid[6]) {
  if (cur.channel == ch && cur.haveBssid && memcmp(cur.bssid, bssid, 6) == 0) return;
  cur.channel = ch;
  memcpy(cur.bssid, bssid, 6);
  cur.haveBssid = true;
  put(cur);
}

void poll() {
  if (!pending) return;
  if (!Registers::busGap() && Registers::msSinceReply() <= QUIET_MS) return;
  flush();
}

bool flush() {
  if (!pending) return true;
  if (!EEPROM.commit()) return false;     // stays pending: retried at the next gap
  pending = false;
  return true;
}

}  // namespace Settings
