#pragma once
#include <stdint.h>
#include <stddef.h>

// Device settings as stored in flash (EEPROM offset 512). Pure data and checks, no Arduino
// headers, so the layout, the CRC and the upgrade from the old layout are unit-tested on the host.
struct SettingsBlock {
  uint32_t magic;                 // 0x41515331 ('AQS1')
  uint16_t version;               // 1
  char ssid[33], wifiPass[65];
  uint8_t channel, bssid[6]; bool haveBssid;
  char apPass[64], token[65], prevToken[65];   // prevToken: unused; kept so the saved layout does not change
  uint8_t mqttIp[4]; uint16_t mqttPort; char mqttUser[33], mqttPass[65]; bool mqttOn;
  uint32_t crc;                   // CRC32 of all bytes before crc
};

uint32_t SettingsBlockCrc(const SettingsBlock &b);
bool SettingsBlockValid(const SettingsBlock &b);                  // magic, version, crc
// Upgrade from the old layout: oldSsid/oldPass are the strings at EEPROM 0 and 64 (may be empty).
void SettingsBlockDefaults(SettingsBlock &b, const char *oldSsid, const char *oldPass, const char *devicePassword);
// Old-layout bytes (raw, n bytes) to a string: at most outSize-1 characters, always terminated,
// stops at the first 0; a leading 0xFF (erased flash) means empty.
void SettingsOldString(const uint8_t *raw, size_t n, char *out, size_t outSize);
void SettingsBlockSeal(SettingsBlock &b);                          // sets magic, version, crc
