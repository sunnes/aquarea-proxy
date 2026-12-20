#include "config_rules.h"

#include <string.h>

namespace ConfigRules {

// True if every byte of s is within [lo, hi] and the length is within [minLen, maxLen].
// Length is capped while scanning so an unterminated or huge input is never walked in full.
static bool rangeOk(const char *s, size_t minLen, size_t maxLen, uint8_t lo, uint8_t hi) {
  if (!s) return false;
  size_t n = 0;
  for (; s[n]; n++) {
    if (n >= maxLen) return false;
    uint8_t c = (uint8_t)s[n];
    if (c < lo || c > hi) return false;
  }
  return n >= minLen;
}

// No quote characters: the CLI and pio_secrets strip them from secrets.env values.
bool validToken(const char *t) {
  if (!rangeOk(t, 16, 64, 0x21, 0x7E)) return false;
  return !strpbrk(t, "\"'`");
}

bool validApPassword(const char *p) { return rangeOk(p, 8, 63, 0x20, 0x7E); }

bool parseIPv4(const char *s, uint8_t out[4]) {
  if (!s) return false;
  uint8_t tmp[4];
  for (int i = 0; i < 4; i++) {
    int digits = 0;
    int v = 0;
    while (*s >= '0' && *s <= '9') {
      v = v * 10 + (*s - '0');
      if (++digits > 3 || v > 255) return false;
      s++;
    }
    if (digits == 0) return false;
    tmp[i] = (uint8_t)v;
    if (i < 3) {
      if (*s != '.') return false;
      s++;
    }
  }
  if (*s != 0) return false;
  memcpy(out, tmp, 4);
  return true;
}

bool validPort(long p) { return p >= 1 && p <= 65535; }

bool validByTag(const char *s) {
  if (!s) return false;
  size_t n = 0;
  for (; s[n]; n++) {
    if (n >= 16) return false;
    char c = s[n];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
  }
  return n >= 1;
}

bool validSsid(const char *s) {
  if (!s) return false;
  size_t n = strnlen(s, 33);
  return n >= 1 && n <= 32;
}

}  // namespace ConfigRules
