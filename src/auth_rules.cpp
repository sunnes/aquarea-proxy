#include "auth_rules.h"
#include <string.h>
#include <strings.h>

namespace AuthRules {

bool equalConstTime(const char *a, const char *b) {
  if (!a || !b) return false;
  size_t la = strlen(a), lb = strlen(b);
  size_t n = la > lb ? la : lb;
  uint8_t diff = (la != lb);
  for (size_t i = 0; i < n; i++) {
    uint8_t ca = i < la ? (uint8_t)a[i] : 0;
    uint8_t cb = i < lb ? (uint8_t)b[i] : 0;
    diff |= ca ^ cb;
  }
  return diff == 0;
}

static int b64val(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

// Decodes standard base64 (with or without padding) into out; false on bad input or overflow.
static bool b64decode(const char *in, char *out, size_t outSize) {
  size_t o = 0;
  uint32_t acc = 0;
  int bits = 0;
  for (; *in && *in != '='; in++) {
    int v = b64val(*in);
    if (v < 0) return false;
    acc = (acc << 6) | (uint32_t)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (o + 1 >= outSize) return false;
      out[o++] = (char)((acc >> bits) & 0xFF);
    }
  }
  out[o] = 0;
  return o > 0;
}

// Pulls the credential out of the header: the token itself for Bearer, the password for Basic
// with user "aquarea". Returns false when malformed or empty.
static bool credential(const char *header, char *out, size_t outSize) {
  if (!header) return false;
  if (strncasecmp(header, "Bearer ", 7) == 0) {
    const char *t = header + 7;
    while (*t == ' ') t++;
    if (!*t || strlen(t) >= outSize) return false;
    strcpy(out, t);
    return true;
  }
  if (strncasecmp(header, "Basic ", 6) == 0) {
    char dec[160];
    const char *b = header + 6;
    while (*b == ' ') b++;
    if (!b64decode(b, dec, sizeof(dec))) return false;
    const char *colon = strchr(dec, ':');
    if (!colon || (size_t)(colon - dec) != 7 || strncmp(dec, "aquarea", 7) != 0) return false;
    const char *p = colon + 1;
    if (!*p || strlen(p) >= outSize) return false;
    strcpy(out, p);
    return true;
  }
  return false;
}

bool check(const char *header, const char *token) {
  char cred[96];
  if (!credential(header, cred, sizeof(cred))) return false;
  return token && *token && equalConstTime(cred, token);
}

}  // namespace AuthRules
