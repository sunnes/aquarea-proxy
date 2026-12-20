#pragma once
#include <Arduino.h>
#include "settings_block.h"

// Device settings in flash (Wi-Fi, access point password, access token, MQTT broker): one sealed
// block at EEPROM offset 512. The old Wi-Fi bytes at 0..113 are left untouched, so an older
// firmware flashed back still finds its Wi-Fi. But that firmware commits only 512 bytes, so it
// drops this block: upgrading again starts the token, AP password and MQTT from DEVICE_PASSWORD defaults.
namespace Settings {

const int EEPROM_SIZE = 1024;   // for EEPROM.begin(); the settings block sits at 512

// Call once in setup(), after EEPROM.begin(EEPROM_SIZE). Loads the block; if it is missing or corrupt,
// builds defaults from the old Wi-Fi bytes (0, 64) and DEVICE_PASSWORD, seals it and writes it.
void begin();
const SettingsBlock &get();

// Seals the block and puts it into the EEPROM buffer at once; the flash commit follows from
// poll() in a bus gap (same rule as Registers::persist(), a commit stalls the CPU and could
// corrupt forwarding). Returns true when the block was accepted (sealed and put), not when it is
// in flash yet. prevToken is an unused leftover of the block layout, always empty.
bool save(const SettingsBlock &b);
// Remembers the channel and BSSID of the connected network; writes only when the value changed.
void saveChannel(uint8_t ch, const uint8_t bssid[6]);

// Call from loop(): commits a pending save in a bus gap, or after 5 s without any heat pump
// reply (panel not polling), so a change is never lost on a quiet bus.
void poll();
// Commits a pending save right now, ignoring the gap. Only before a restart. Returns the commit
// result (true also when nothing was pending). A failed commit leaves the save pending, so
// poll() retries it at the next gap.
bool flush();

}  // namespace Settings
