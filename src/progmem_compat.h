#pragma once
// Constant data in flash on the ESP8266 (PROGMEM: .rodata would otherwise sit in the 80 KB of RAM),
// plain memory on the host, so the pure modules stay native-tested. Read flash data only with the
// helpers below; on the ESP8266 they also work on RAM pointers (aligned 32-bit reads).
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(ARDUINO)
#include <pgmspace.h>
#else
#define PROGMEM
#define PGM_P const char *
#define PSTR(s) (s)
#define pgm_read_byte(p) (*(const uint8_t *)(p))
#define pgm_read_ptr(p) (*(const void *const *)(p))
#define strlen_P strlen
#define strcmp_P strcmp
#define strcpy_P strcpy
#define memcpy_P memcpy
#define memcmp_P memcmp
#define vsnprintf_P vsnprintf
#endif
