#include "settings_block.h"
#include <string.h>

static const uint32_t MAGIC = 0x41515331;   // 'AQS1'
static const uint16_t VERSION = 1;

uint32_t SettingsBlockCrc(const SettingsBlock &b) {
  const uint8_t *p = (const uint8_t *)&b;
  size_t n = offsetof(SettingsBlock, crc);
  uint32_t crc = 0xFFFFFFFF;
  for (size_t i = 0; i < n; i++) {
    crc ^= p[i];
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320 & (0 - (crc & 1)));
  }
  return ~crc;
}

bool SettingsBlockValid(const SettingsBlock &b) {
  return b.magic == MAGIC && b.version == VERSION && b.crc == SettingsBlockCrc(b);
}

static void copyStr(char *dst, size_t n, const char *src) {
  strncpy(dst, src ? src : "", n - 1);
  dst[n - 1] = 0;
}

// The device password becomes the first token and access point password as it is, even when it is
// shorter than 16 characters (the minimum for a token): the 16-character rule applies only to new
// tokens set through the API, and an existing installation must keep working after the upgrade.
void SettingsBlockDefaults(SettingsBlock &b, const char *oldSsid, const char *oldPass, const char *devicePassword) {
  memset(&b, 0, sizeof(b));        // also zeroes the padding, so the CRC is reproducible
  copyStr(b.ssid, sizeof(b.ssid), oldSsid);
  copyStr(b.wifiPass, sizeof(b.wifiPass), oldPass);
  copyStr(b.apPass, sizeof(b.apPass), devicePassword);
  copyStr(b.token, sizeof(b.token), devicePassword);
  b.mqttPort = 1883;
  SettingsBlockSeal(b);
}

void SettingsBlockSeal(SettingsBlock &b) {
  b.magic = MAGIC;
  b.version = VERSION;
  b.crc = SettingsBlockCrc(b);
}

void SettingsOldString(const uint8_t *raw, size_t n, char *out, size_t outSize) {
  if (outSize == 0) return;
  size_t i = 0;
  if (n > 0 && raw[0] != 0xFF) {
    for (; i < n && i < outSize - 1 && raw[i] != 0; i++) out[i] = (char)raw[i];
  }
  out[i] = 0;
}
