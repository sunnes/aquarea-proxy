#pragma once
#include <stdint.h>

// Access token checks, pure (no Arduino headers) so they are unit-tested on the host.
namespace AuthRules {
// header: the raw Authorization value ("Bearer x" or "Basic base64(user:pass)"), may be null.
// Basic must have user "aquarea". True only when the credential equals the current token.
bool check(const char *header, const char *token);
// Compares in time that does not depend on where the strings differ.
bool equalConstTime(const char *a, const char *b);
}
