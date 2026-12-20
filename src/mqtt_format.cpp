#include "mqtt_format.h"
#include <stdio.h>
#include <string.h>
#include "progmem_compat.h"

namespace MqttFormat {

// Constant tables and texts live in flash (progmem_compat.h): RAM is short on the ESP8266. Entity
// strings handed out by entity() may point into flash, so everything here reads them with the *_P
// helpers / pgm_read_byte, which work on RAM pointers too (settings keys come from Control in RAM).

static const char DEG[] PROGMEM = "\xC2\xB0" "C";   // °C in UTF-8
static const char HZ[] PROGMEM = "Hz";
static const char WATT[] PROGMEM = "W";
static const char C_TEMP[] PROGMEM = "temperature";
static const char C_FREQ[] PROGMEM = "frequency";
static const char C_POWER[] PROGMEM = "power";
enum : uint8_t { U_NONE, U_DEG, U_HZ, U_W };
enum : uint8_t { K_NONE, K_TEMP, K_FREQ, K_POWER };
static const char *const UNITS[] PROGMEM = {nullptr, DEG, HZ, WATT};
static const char *const CLASSES[] PROGMEM = {nullptr, C_TEMP, C_FREQ, C_POWER};

// The fixed entities, strings inline so the whole row is in flash.
struct Fixed { char key[14]; char name[21]; uint8_t comp, unit, cls; bool config, diagnostic; };
static const Fixed FIXED[] PROGMEM = {
  {"power", "Power", SWITCH, U_NONE, K_NONE, false, false},
  {"quiet", "Quiet mode", SWITCH, U_NONE, K_NONE, false, false},
  {"heater", "Backup heater", SWITCH, U_NONE, K_NONE, false, false},
  {"sync", "Resync", SWITCH, U_NONE, K_NONE, true, false},
  {"mode", "Mode", SELECT, U_NONE, K_NONE, false, false},
  {"reset_error", "Reset error", BUTTON, U_NONE, K_NONE, false, false},
  {"outdoor_temp", "Outdoor temperature", SENSOR, U_DEG, K_TEMP, false, false},
  {"flow_temp", "Flow temperature", SENSOR, U_DEG, K_TEMP, false, false},
  {"return_temp", "Return temperature", SENSOR, U_DEG, K_TEMP, false, false},
  {"tank_temp", "Tank temperature", SENSOR, U_DEG, K_TEMP, false, false},
  {"compressor_hz", "Compressor frequency", SENSOR, U_HZ, K_FREQ, false, false},
  {"pump_speed", "Pump speed", SENSOR, U_NONE, K_NONE, false, false},
  {"heat_power_w", "Heating power", SENSOR, U_W, K_POWER, false, false},
  {"cool_power_w", "Cooling power", SENSOR, U_W, K_POWER, false, false},
  {"tank_power_w", "Tank heating power", SENSOR, U_W, K_POWER, false, false},
  {"error", "Error", SENSOR, U_NONE, K_NONE, false, false},
  {"last_error", "Last error", SENSOR, U_NONE, K_NONE, false, false},
  {"sync_state", "Sync state", SENSOR, U_NONE, K_NONE, false, false},
  {"last_change", "Last change", SENSOR, U_NONE, K_NONE, false, true},
  {"defrost", "Defrost", BINARY_SENSOR, U_NONE, K_NONE, false, false},
};
static const size_t NFIXED = sizeof(FIXED) / sizeof(FIXED[0]);

// Display names for the Control whitelist; an unknown key is shown as itself.
struct Label { char key[17]; char name[44]; };
static const Label LABELS[] PROGMEM = {
  {"low_outdoor", "Heating curve low outdoor point"},
  {"high_outdoor", "Heating curve high outdoor point"},
  {"flow_low", "Flow temperature at low outdoor point"},
  {"flow_high", "Flow temperature at high outdoor point"},
  {"heat_off_outdoor", "Heating off above outdoor temperature"},
  {"backup_on", "Backup heater on below outdoor temperature"},
  {"cool_set", "Cooling flow target"},
  {"tank_set", "Tank target"},
  {"heat_shift", "Heating curve shift"},
};
static const uint8_t NO_LABEL = 0xFF;

static const char M_HEAT[] PROGMEM = "heat";
static const char M_COOL[] PROGMEM = "cool";
static const char M_TANK[] PROGMEM = "tank";
static const char M_HEAT_TANK[] PROGMEM = "heat+tank";
static const char M_COOL_TANK[] PROGMEM = "cool+tank";
static const char M_AUTO[] PROGMEM = "auto";
static const char M_AUTO_TANK[] PROGMEM = "auto+tank";
const char *const MODES[MODE_COUNT] PROGMEM = {M_HEAT, M_COOL, M_TANK, M_HEAT_TANK, M_COOL_TANK, M_AUTO, M_AUTO_TANK};
static PGM_P mode(size_t i) { return (PGM_P)pgm_read_ptr(&MODES[i]); }

bool isMode(const char *text) {
  if (!text) return false;
  for (size_t i = 0; i < MODE_COUNT; i++) if (strcmp_P(text, mode(i)) == 0) return true;
  return false;
}

// The NUMBER entities: the key stays Control's (RAM, not copied), the rest is rebuilt by entity().
static const size_t MAX_SETTINGS = 16;
struct Set { const char *key; int8_t min, max; uint8_t label; bool shift; };
static Set settingsEnt[MAX_SETTINGS];
static size_t nSettings = 0;

size_t setSettings(const char *const *keys, const int8_t *mins, const int8_t *maxs, size_t n) {
  if (n > MAX_SETTINGS) n = MAX_SETTINGS;
  for (size_t i = 0; i < n; i++) {
    uint8_t label = NO_LABEL;
    for (size_t l = 0; l < sizeof(LABELS) / sizeof(LABELS[0]); l++)
      if (strcmp_P(keys[i], LABELS[l].key) == 0) label = (uint8_t)l;
    // a shift: unit °C but no device class (HA would convert it as an absolute temperature)
    settingsEnt[i] = Set{keys[i], mins[i], maxs[i], label, strcmp(keys[i], "heat_shift") == 0};
  }
  nSettings = n;
  return n;
}

size_t entityCount() { return NFIXED + nSettings; }

Entity entity(size_t i) {
  if (i < NFIXED) {
    const Fixed &f = FIXED[i];
    uint8_t u = pgm_read_byte(&f.unit), c = pgm_read_byte(&f.cls);
    return Entity{f.key, (Component)pgm_read_byte(&f.comp), f.name, (PGM_P)pgm_read_ptr(&UNITS[u]),
                  (PGM_P)pgm_read_ptr(&CLASSES[c]), 0, 0, pgm_read_byte(&f.config) != 0,
                  pgm_read_byte(&f.diagnostic) != 0};
  }
  if (i - NFIXED < nSettings) {
    const Set &s = settingsEnt[i - NFIXED];
    return Entity{s.key, NUMBER, s.label == NO_LABEL ? s.key : LABELS[s.label].name, DEG,
                  s.shift ? nullptr : C_TEMP, s.min, s.max, false, false};
  }
  return Entity{"", SENSOR, "", nullptr, nullptr, 0, 0, false, false};
}

static PGM_P compName(Component c) {
  switch (c) {
    case SWITCH: return PSTR("switch");
    case SELECT: return PSTR("select");
    case NUMBER: return PSTR("number");
    case BUTTON: return PSTR("button");
    case SENSOR: return PSTR("sensor");
    default: return PSTR("binary_sensor");
  }
}

namespace {
// Appends to buf, always terminated; a piece that does not fit is cut and clears ok. Every string
// may be in flash (read with pgm_read_byte).
struct Out {
  char *buf; size_t n, len; bool ok;
  void ch(char c) {
    if (len + 1 >= n) { ok = false; return; }
    buf[len++] = c;
    buf[len] = 0;
  }
  void raw(PGM_P s) {
    for (char c; ok && (c = (char)pgm_read_byte(s)) != 0; s++) ch(c);
  }
  void esc(PGM_P s) {   // JSON string content, escaping " \ and control characters
    for (char c; ok && (c = (char)pgm_read_byte(s)) != 0; s++) {
      if (c == '"' || c == '\\') { ch('\\'); ch(c); }
      else if ((unsigned char)c < 0x20) {
        char t[8];
        snprintf(t, sizeof t, "\\u%04x", (unsigned char)c);
        for (char *p = t; *p; p++) ch(*p);
      } else ch(c);
    }
  }
  void str(PGM_P s) { ch('"'); esc(s); ch('"'); }
  void key(PGM_P k) { raw(PSTR(",\"")); raw(k); raw(PSTR("\":")); }
  void kv(PGM_P k, PGM_P v) { key(k); str(v); }
  void kvInt(PGM_P k, int v) {
    char t[16]; snprintf(t, sizeof t, "%d", v);
    key(k);
    for (char *p = t; *p; p++) ch(*p);
  }
  void kv2(PGM_P k, PGM_P a, PGM_P b) { key(k); ch('"'); esc(a); esc(b); ch('"'); }   // "<a><b>"
};
}  // namespace

bool discoveryTopic(const Entity &e, char *buf, size_t n) {
  if (!n) return false;
  buf[0] = 0;
  Out o{buf, n, 0, true};
  o.raw(PSTR("homeassistant/")); o.raw(compName(e.comp)); o.raw(PSTR("/aquarea/")); o.raw(e.key);
  o.raw(PSTR("/config"));
  return o.ok;
}

size_t discoveryPayload(const Entity &e, const char *swVersion, char *buf, size_t n) {
  if (!n) return 0;
  buf[0] = 0;
  Out o{buf, n, 0, true};
  o.raw(PSTR("{\"name\":")); o.str(e.name);
  o.kv2(PSTR("unique_id"), PSTR("aquarea_"), e.key);
  bool hasState = e.comp != BUTTON;
  bool hasCmd = e.comp == SWITCH || e.comp == SELECT || e.comp == NUMBER || e.comp == BUTTON;
  if (hasState) o.kv2(PSTR("state_topic"), PSTR("aquarea/state/"), e.key);
  if (hasCmd) o.kv2(PSTR("command_topic"), PSTR("aquarea/set/"), e.key);
  o.kv(PSTR("availability_topic"), PSTR("aquarea/status"));
  o.raw(PSTR(",\"has_entity_name\":true"));
  if (strcmp_P("last_change", e.key) == 0) {   // state is the change-entry JSON: short text, the rest as attributes
    o.kv(PSTR("value_template"), PSTR("{{ value_json.source }} {{ value_json.key }} {{ value_json.new }}"));
    o.kv2(PSTR("json_attributes_topic"), PSTR("aquarea/state/"), e.key);
  }
  if (e.comp == SWITCH || e.comp == BINARY_SENSOR) { o.kv(PSTR("payload_on"), PSTR("ON")); o.kv(PSTR("payload_off"), PSTR("OFF")); }
  if (e.comp == BUTTON) o.kv(PSTR("payload_press"), PSTR("PRESS"));
  if (e.comp == SELECT) {
    o.raw(PSTR(",\"options\":["));
    for (size_t i = 0; i < MODE_COUNT; i++) { if (i) o.ch(','); o.str(mode(i)); }
    o.ch(']');
  }
  if (e.comp == NUMBER) {
    o.kvInt(PSTR("min"), e.min); o.kvInt(PSTR("max"), e.max); o.kvInt(PSTR("step"), 1); o.kv(PSTR("mode"), PSTR("box"));
  }
  if (e.unit) o.kv(PSTR("unit_of_measurement"), e.unit);
  if (e.deviceClass) o.kv(PSTR("device_class"), e.deviceClass);
  if (e.config) o.kv(PSTR("entity_category"), PSTR("config"));
  else if (e.diagnostic) o.kv(PSTR("entity_category"), PSTR("diagnostic"));
  o.raw(PSTR(",\"device\":{\"identifiers\":[\"aquarea\"],\"name\":\"Aquarea\",\"model\":\"WH-SXC12F9E8\","
             "\"manufacturer\":\"Panasonic\",\"sw_version\":"));
  o.str(swVersion ? swVersion : "");
  o.raw(PSTR("}}"));
  if (!o.ok) { buf[0] = 0; return 0; }
  return o.len;
}

static bool payloadIs(const uint8_t *p, size_t len, PGM_P lit) {
  return strlen_P(lit) == len && memcmp_P(p, lit, len) == 0;
}

Parse parseCommand(const char *topic, const uint8_t *payload, size_t len, bool retained, Cmd &out) {
  if (retained) return P_RETAINED;
  static const char PREFIX[] = "aquarea/set/";
  const size_t PL = sizeof(PREFIX) - 1;
  if (!topic || strncmp(topic, PREFIX, PL) != 0) return P_NOT_SET_TOPIC;
  if (len >= 64) return P_TOO_LONG;
  const char *key = topic + PL;
  Entity e;
  bool found = false;
  for (size_t i = 0; i < entityCount() && !found; i++) {
    e = entity(i);
    if (e.comp != SWITCH && e.comp != SELECT && e.comp != NUMBER && e.comp != BUTTON) continue;
    found = strcmp_P(key, e.key) == 0;
  }
  if (!found) return P_UNKNOWN_KEY;
  char val[16];
  switch (e.comp) {
    case SWITCH:
      if (payloadIs(payload, len, PSTR("ON"))) strcpy(val, "1");
      else if (payloadIs(payload, len, PSTR("OFF"))) strcpy(val, "0");
      else return P_BAD_VALUE;
      break;
    case BUTTON:
      if (!payloadIs(payload, len, PSTR("PRESS"))) return P_BAD_VALUE;
      val[0] = 0;
      break;
    case SELECT: {
      bool ok = false;
      for (size_t i = 0; i < MODE_COUNT; i++)
        if (payloadIs(payload, len, mode(i))) { ok = true; strcpy_P(val, mode(i)); break; }
      if (!ok) return P_BAD_VALUE;
      break;
    }
    default: {   // NUMBER: -?[0-9]{1,3}
      size_t d = (len > 0 && payload[0] == '-') ? 1 : 0;
      if (len - d < 1 || len - d > 3) return P_BAD_VALUE;
      for (size_t i = d; i < len; i++)
        if (payload[i] < '0' || payload[i] > '9') return P_BAD_VALUE;
      memcpy(val, payload, len);
      val[len] = 0;
    }
  }
  if (strlen_P(e.key) >= sizeof out.key) return P_UNKNOWN_KEY;
  strcpy_P(out.key, e.key);
  strcpy(out.value, val);
  return P_OK;
}

const char *parseText(Parse p) {
  switch (p) {
    case P_OK: return "ok";
    case P_RETAINED: return "retained ignored";
    case P_NOT_SET_TOPIC: return "not a set topic";
    case P_UNKNOWN_KEY: return "unknown key";
    case P_BAD_VALUE: return "bad value";
    case P_TOO_LONG: return "too long";
  }
  return "error";
}

}  // namespace MqttFormat
