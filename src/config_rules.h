// Validation rules for device settings. Pure C++ (no Arduino) so they run in native unit tests.
#pragma once
#include <stdint.h>

namespace ConfigRules {

bool validToken(const char *t);                // 16..64 printable ASCII, no space, no " ' `
bool validApPassword(const char *p);           // 8..63 printable ASCII (space allowed)
bool parseIPv4(const char *s, uint8_t out[4]); // dotted quad only, no host names
bool validPort(long p);                        // 1..65535
bool validByTag(const char *s);                // 1..16 chars of [a-z0-9-]
bool validSsid(const char *s);                 // 1..32 bytes

}  // namespace ConfigRules
