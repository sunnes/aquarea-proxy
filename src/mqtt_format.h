#pragma once
// Home Assistant discovery and topic mapping. Pure: no Arduino headers, built natively for tests.
#include <stddef.h>
#include <stdint.h>

namespace MqttFormat {

enum Component : uint8_t { SWITCH, SELECT, NUMBER, BUTTON, SENSOR, BINARY_SENSOR };

// The strings may point into flash on the ESP8266 (PROGMEM, see progmem_compat.h): read them with the
// *_P helpers or pgm_read_byte (both also work on RAM), never with plain str* functions on the device.
struct Entity {
  const char *key;
  Component comp;
  const char *name;
  const char *unit;          // may be null
  const char *deviceClass;   // may be null
  int min, max;              // NUMBER only
  bool config, diagnostic;   // entity_category
};

// The spec's table; the NUMBER entities follow the fixed ones and come from setSettings().
size_t entityCount();
// A copy (the tables are in flash). i >= entityCount() returns an invalid entity (empty key).
Entity entity(size_t i);

// Called once by the MQTT client at begin, with Control's settings table. The key strings are NOT copied:
// they must outlive this module (Control's static table). At most 16 are taken; returns how many were.
size_t setSettings(const char *const *keys, const int8_t *mins, const int8_t *maxs, size_t n);

// "homeassistant/<component>/aquarea/<key>/config". False (buf truncated, terminated) if it does not fit.
bool discoveryTopic(const Entity &e, char *buf, size_t n);

// Returns the length, or 0 (buf emptied) if it does not fit.
size_t discoveryPayload(const Entity &e, const char *swVersion, char *buf, size_t n);

// A parsed aquarea/set/<key> command; value is in the form Commands::run accepts.
struct Cmd { char key[20]; char value[16]; };
enum Parse : uint8_t { P_OK, P_RETAINED, P_NOT_SET_TOPIC, P_UNKNOWN_KEY, P_BAD_VALUE, P_TOO_LONG };

// Strict, exact (no case folding, no trimming). payload is NOT NUL-terminated: only len bytes are read.
// Order: retained, not a set topic, 64+ bytes, unknown/unsettable key, bad value. `out` is written only on P_OK.
// Setting values are checked for shape only (-?[0-9]{1,3}); range checks stay in Control.
Parse parseCommand(const char *topic, const uint8_t *payload, size_t len, bool retained, Cmd &out);
// Short lowercase text for aquarea/result and telnet.
const char *parseText(Parse p);

// "heat", "cool", "tank", "heat+tank", "cool+tank", "auto", "auto+tank". Table and strings are in flash
// on the ESP8266: read an entry with pgm_read_ptr and its text with the *_P helpers.
const size_t MODE_COUNT = 7;
extern const char *const MODES[MODE_COUNT];
bool isMode(const char *text);      // exactly one of MODES (the options the Home Assistant select offers)

}  // namespace MqttFormat
