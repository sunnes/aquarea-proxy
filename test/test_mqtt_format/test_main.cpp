#include <unity.h>
#include <string.h>
#include <stdio.h>
#include "mqtt_format.h"

using namespace MqttFormat;

static const char *KEYS[] = {"low_outdoor", "high_outdoor", "flow_low", "flow_high", "heat_off_outdoor",
                             "backup_on", "cool_set", "tank_set", "heat_shift"};
static const int8_t MINS[] = {-15, -15, 25, 25, 5, -15, 5, 40, -5};
static const int8_t MAXS[] = {15, 15, 55, 55, 35, 20, 20, 75, 5};

void setUp() { setSettings(KEYS, MINS, MAXS, 9); }
void tearDown() {}

static const Entity *find(const char *key) {   // entity() returns a copy: keep it here
  static Entity found;
  for (size_t i = 0; i < entityCount(); i++)
    if (strcmp(entity(i).key, key) == 0) { found = entity(i); return &found; }
  return nullptr;
}

static void expectKeys(Component c, const char *const *keys, size_t n) {
  size_t found = 0;
  for (size_t i = 0; i < entityCount(); i++) if (entity(i).comp == c) found++;
  TEST_ASSERT_EQUAL(n, found);
  for (size_t k = 0; k < n; k++) {
    const Entity *e = find(keys[k]);
    TEST_ASSERT_NOT_NULL_MESSAGE(e, keys[k]);
    TEST_ASSERT_EQUAL_MESSAGE(c, e->comp, keys[k]);
  }
}

void test_entities_cover_spec() {
  const char *sw[] = {"power", "quiet", "heater", "sync"};
  const char *sel[] = {"mode"};
  const char *btn[] = {"reset_error"};
  const char *sen[] = {"outdoor_temp", "flow_temp", "return_temp", "tank_temp", "compressor_hz", "pump_speed",
                       "heat_power_w", "cool_power_w", "tank_power_w", "error", "last_error", "sync_state",
                       "last_change"};
  const char *bin[] = {"defrost"};
  expectKeys(SWITCH, sw, 4);
  expectKeys(SELECT, sel, 1);
  expectKeys(BUTTON, btn, 1);
  expectKeys(SENSOR, sen, 13);
  expectKeys(BINARY_SENSOR, bin, 1);
  expectKeys(NUMBER, KEYS, 9);
  TEST_ASSERT_TRUE(find("sync")->config);
  TEST_ASSERT_TRUE(find("last_change")->diagnostic);
  TEST_ASSERT_FALSE(find("power")->config);
}

void test_numbers_from_settings() {
  const Entity *e = find("tank_set");
  TEST_ASSERT_NOT_NULL(e);
  TEST_ASSERT_EQUAL(NUMBER, e->comp);
  TEST_ASSERT_EQUAL(40, e->min);
  TEST_ASSERT_EQUAL(75, e->max);
  TEST_ASSERT_EQUAL_STRING("°C", e->unit);
  TEST_ASSERT_EQUAL_STRING("°C", find("heat_shift")->unit);
  TEST_ASSERT_NULL(find("heat_shift")->deviceClass);  // a shift: HA must not convert it as a temperature
  TEST_ASSERT_EQUAL_STRING("temperature", find("tank_set")->deviceClass);
  // replacing the settings replaces the numbers
  const char *k[] = {"tank_set"}; const int8_t lo[] = {41}, hi[] = {70};
  TEST_ASSERT_EQUAL(1, setSettings(k, lo, hi, 1));
  TEST_ASSERT_NULL(find("cool_set"));
  TEST_ASSERT_EQUAL(41, find("tank_set")->min);
}

void test_discovery_topic() {
  char b[96];
  discoveryTopic(*find("power"), b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("homeassistant/switch/aquarea/power/config", b);
  discoveryTopic(*find("tank_set"), b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("homeassistant/number/aquarea/tank_set/config", b);
  discoveryTopic(*find("defrost"), b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("homeassistant/binary_sensor/aquarea/defrost/config", b);
  discoveryTopic(*find("reset_error"), b, 20);  // truncates, stays terminated
  TEST_ASSERT_EQUAL(19, strlen(b));
}

void test_switch_payload() {
  char b[768];
  size_t n = discoveryPayload(*find("power"), "1.2.3", b, sizeof b);
  TEST_ASSERT_EQUAL(strlen(b), n);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"command_topic\":\"aquarea/set/power\""));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"state_topic\":\"aquarea/state/power\""));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"availability_topic\":\"aquarea/status\""));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"unique_id\":\"aquarea_power\""));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"payload_on\":\"ON\""));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"payload_off\":\"OFF\""));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"identifiers\":[\"aquarea\"]"));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"model\":\"WH-SXC12F9E8\""));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"sw_version\":\"1.2.3\""));
  TEST_ASSERT_NULL(strstr(b, "entity_category"));
  n = discoveryPayload(*find("sync"), "1", b, sizeof b);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"entity_category\":\"config\""));
  discoveryPayload(*find("last_change"), "1", b, sizeof b);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"entity_category\":\"diagnostic\""));
  TEST_ASSERT_NULL(strstr(b, "command_topic"));
}

void test_select_options() {
  char b[768];
  discoveryPayload(*find("mode"), "1", b, sizeof b);
  for (const char *m : MODES) {
    char q[32]; snprintf(q, sizeof q, "\"%s\"", m);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(b, q), m);
  }
  TEST_ASSERT_NOT_NULL(strstr(b, "\"options\":[\"heat\""));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"auto+tank\"]"));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"command_topic\":\"aquarea/set/mode\""));
}

void test_number_button_sensor_payloads() {
  char b[768];
  discoveryPayload(*find("tank_set"), "1", b, sizeof b);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"min\":40"));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"max\":75"));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"step\":1"));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"mode\":\"box\""));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"unit_of_measurement\":\"°C\""));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"command_topic\":\"aquarea/set/tank_set\""));
  discoveryPayload(*find("heat_shift"), "1", b, sizeof b);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"min\":-5"));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"unit_of_measurement\":\"°C\""));
  TEST_ASSERT_NULL(strstr(b, "device_class"));
  discoveryPayload(*find("reset_error"), "1", b, sizeof b);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"payload_press\":\"PRESS\""));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"command_topic\":\"aquarea/set/reset_error\""));
  TEST_ASSERT_NULL(strstr(b, "state_topic"));
  discoveryPayload(*find("heat_power_w"), "1", b, sizeof b);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"device_class\":\"power\""));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"unit_of_measurement\":\"W\""));
  discoveryPayload(*find("outdoor_temp"), "1", b, sizeof b);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"device_class\":\"temperature\""));
  discoveryPayload(*find("defrost"), "1", b, sizeof b);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"payload_on\":\"ON\""));
  TEST_ASSERT_NULL(strstr(b, "command_topic"));
}

void test_payload_fits() {
  char b[768];
  for (size_t i = 0; i < entityCount(); i++) {
    size_t n = discoveryPayload(entity(i), "1.2.3-some-long-version", b, sizeof b);
    TEST_ASSERT_TRUE_MESSAGE(n > 0 && n < 640, entity(i).key);
    TEST_ASSERT_EQUAL('{', b[0]);
    TEST_ASSERT_EQUAL('}', b[n - 1]);
  }
  // too small a buffer: 0 and terminated
  TEST_ASSERT_EQUAL(0, discoveryPayload(*find("mode"), "1", b, 50));
  TEST_ASSERT_EQUAL(0, b[0]);
}

void test_setsettings_capacity_and_bounds() {
  const char *k[20]; int8_t lo[20], hi[20];
  for (int i = 0; i < 20; i++) { k[i] = "x"; lo[i] = 0; hi[i] = 1; }
  TEST_ASSERT_EQUAL(16, setSettings(k, lo, hi, 20));
  TEST_ASSERT_EQUAL(20 + 16, entityCount());
  TEST_ASSERT_EQUAL_STRING("", entity(entityCount()).key);
  TEST_ASSERT_EQUAL_STRING("", entity(100000).key);
}

void test_topic_truncation() {
  char b[8];
  TEST_ASSERT_FALSE(discoveryTopic(*find("power"), b, sizeof b));
  TEST_ASSERT_EQUAL(7, strlen(b));
  char c[96];
  TEST_ASSERT_TRUE(discoveryTopic(*find("power"), c, sizeof c));
  TEST_ASSERT_FALSE(discoveryTopic(*find("power"), c, 0));
}

void test_has_entity_name_and_last_change() {
  char b[768];
  discoveryPayload(*find("power"), "1", b, sizeof b);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"has_entity_name\":true"));
  discoveryPayload(*find("last_change"), "1", b, sizeof b);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"value_template\":\"{{ value_json.source }} {{ value_json.key }} {{ value_json.new }}\""));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"json_attributes_topic\":\"aquarea/state/last_change\""));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"state_topic\":\"aquarea/state/last_change\""));
  discoveryPayload(*find("power"), "1", b, sizeof b);
  TEST_ASSERT_NULL(strstr(b, "value_template"));
}

// Minimal JSON syntax check: balanced {} [] outside strings, closed strings, valid escapes.
static bool validJson(const char *s) {
  char st[16]; int d = 0; bool in = false;
  for (; *s; s++) {
    if (in) {
      if (*s == '\\') { s++; if (!strchr("\"\\/bfnrtu", *s)) return false; }
      else if (*s == '"') in = false;
      else if ((unsigned char)*s < 0x20) return false;
    } else if (*s == '"') in = true;
    else if (*s == '{' || *s == '[') { if (d >= 16) return false; st[d++] = *s; }
    else if (*s == '}' || *s == ']') { if (!d || st[--d] != (*s == '}' ? '{' : '[')) return false; }
  }
  return !in && d == 0;
}

void test_payloads_valid_json() {
  char b[768];
  for (size_t i = 0; i < entityCount(); i++) {
    discoveryPayload(entity(i), "v\"1\\", b, sizeof b);
    TEST_ASSERT_TRUE_MESSAGE(validJson(b), entity(i).key);
  }
  TEST_ASSERT_FALSE(validJson("{\"a\":\"b}"));
  TEST_ASSERT_FALSE(validJson("{\"a\":[1}"));
}

void test_json_escape() {
  char b[768];
  discoveryPayload(*find("power"), "a\"b\\c", b, sizeof b);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"sw_version\":\"a\\\"b\\\\c\""));
}

static Parse parse(const char *topic, const char *payload, size_t len, bool retained, Cmd &c) {
  memset(&c, 0, sizeof c);
  return parseCommand(topic, (const uint8_t *)payload, len, retained, c);
}
static Parse parse(const char *topic, const char *payload, bool retained = false) {
  Cmd c;
  return parse(topic, payload, strlen(payload), retained, c);
}

void test_cmd_ok() {
  Cmd c;
  TEST_ASSERT_EQUAL(P_OK, parse("aquarea/set/power", "ON", 2, false, c));
  TEST_ASSERT_EQUAL_STRING("power", c.key); TEST_ASSERT_EQUAL_STRING("1", c.value);
  TEST_ASSERT_EQUAL(P_OK, parse("aquarea/set/quiet", "OFF", 3, false, c));
  TEST_ASSERT_EQUAL_STRING("0", c.value);
  TEST_ASSERT_EQUAL(P_OK, parse("aquarea/set/heater", "ON", 2, false, c));
  TEST_ASSERT_EQUAL(P_OK, parse("aquarea/set/sync", "OFF", 3, false, c));
  TEST_ASSERT_EQUAL(P_OK, parse("aquarea/set/tank_set", "50", 2, false, c));
  TEST_ASSERT_EQUAL_STRING("tank_set", c.key); TEST_ASSERT_EQUAL_STRING("50", c.value);
  TEST_ASSERT_EQUAL(P_OK, parse("aquarea/set/heat_shift", "-3", 2, false, c));
  TEST_ASSERT_EQUAL_STRING("-3", c.value);
  TEST_ASSERT_EQUAL(P_OK, parse("aquarea/set/heat_shift", "-123", 4, false, c));
  TEST_ASSERT_EQUAL(P_OK, parse("aquarea/set/mode", "heat+tank", 9, false, c));
  TEST_ASSERT_EQUAL_STRING("mode", c.key); TEST_ASSERT_EQUAL_STRING("heat+tank", c.value);
  for (size_t i = 0; i < sizeof MODES / sizeof MODES[0]; i++) {
    TEST_ASSERT_EQUAL(P_OK, parse("aquarea/set/mode", MODES[i], strlen(MODES[i]), false, c));
    TEST_ASSERT_EQUAL_STRING(MODES[i], c.value);
  }
  TEST_ASSERT_EQUAL(P_OK, parse("aquarea/set/reset_error", "PRESS", 5, false, c));
  TEST_ASSERT_EQUAL_STRING("reset_error", c.key); TEST_ASSERT_EQUAL_STRING("", c.value);
}

void test_cmd_payload_not_nul_terminated() {
  const char buf[] = {'O', 'N', 'X', 'Y'};   // no NUL anywhere
  Cmd c;
  TEST_ASSERT_EQUAL(P_OK, parse("aquarea/set/power", buf, 2, false, c));
  TEST_ASSERT_EQUAL_STRING("1", c.value);
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/power", buf, 3, false, c));
  const char num[] = {'5', '0', '9', '9'};
  TEST_ASSERT_EQUAL(P_OK, parse("aquarea/set/tank_set", num, 2, false, c));
  TEST_ASSERT_EQUAL_STRING("50", c.value);
}

void test_cmd_retained_first() {
  TEST_ASSERT_EQUAL(P_RETAINED, parse("aquarea/set/power", "ON", true));
  TEST_ASSERT_EQUAL(P_RETAINED, parse("aquarea/set/nope", "garbage", true));
  TEST_ASSERT_EQUAL(P_RETAINED, parse("aquarea/state/power", "ON", true));
}

void test_cmd_bad_values() {
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/power", "on"));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/power", " ON"));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/power", "ON\n"));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/power", "1"));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/power", ""));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/tank_set", "50.0"));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/tank_set", " 50"));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/tank_set", ""));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/tank_set", "-"));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/tank_set", "+5"));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/tank_set", "1234"));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/tank_set", "--5"));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/tank_set", "PRESS"));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/mode", "Heat"));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/mode", "heat "));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/mode", "tank+heat"));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/reset_error", "press"));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/reset_error", ""));
  // an embedded NUL is not a terminator
  Cmd c;
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/power", "ON\0X", 4, false, c));
}

void test_cmd_too_long() {
  char big[64];
  memset(big, '1', sizeof big);
  Cmd c;
  TEST_ASSERT_EQUAL(P_TOO_LONG, parse("aquarea/set/power", big, 64, false, c));
  TEST_ASSERT_EQUAL(P_TOO_LONG, parse("aquarea/set/nope", big, 64, false, c));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/power", big, 63, false, c));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/mode", big, 63, false, c));
}

void test_cmd_unknown() {
  TEST_ASSERT_EQUAL(P_UNKNOWN_KEY, parse("aquarea/set/write_reg", "1"));
  TEST_ASSERT_EQUAL(P_UNKNOWN_KEY, parse("aquarea/set/outdoor_temp", "5"));   // sensor: no command topic
  TEST_ASSERT_EQUAL(P_UNKNOWN_KEY, parse("aquarea/set/", "1"));
  TEST_ASSERT_EQUAL(P_UNKNOWN_KEY, parse("aquarea/set/power/x", "ON"));
  TEST_ASSERT_EQUAL(P_UNKNOWN_KEY, parse("aquarea/set/Power", "ON"));
  TEST_ASSERT_EQUAL(P_NOT_SET_TOPIC, parse("aquarea/state/power", "ON"));
  TEST_ASSERT_EQUAL(P_NOT_SET_TOPIC, parse("aquarea/set", "ON"));
  TEST_ASSERT_EQUAL(P_NOT_SET_TOPIC, parse("other/set/power", "ON"));
  TEST_ASSERT_EQUAL(P_NOT_SET_TOPIC, parse("", "ON"));
  TEST_ASSERT_EQUAL(P_NOT_SET_TOPIC, parse(nullptr, "ON"));
}

void test_cmd_settings_follow_registration() {
  Cmd c;
  static const char *K[] = {"only_one"};
  static const int8_t MN[] = {0}, MX[] = {9};
  setSettings(K, MN, MX, 1);
  TEST_ASSERT_EQUAL(P_UNKNOWN_KEY, parse("aquarea/set/tank_set", "50"));
  TEST_ASSERT_EQUAL(P_OK, parse("aquarea/set/only_one", "7", 1, false, c));
}

void test_cmd_real_setting_keys() {
  for (size_t i = 0; i < sizeof KEYS / sizeof KEYS[0]; i++) {
    char topic[48];
    snprintf(topic, sizeof topic, "aquarea/set/%s", KEYS[i]);
    Cmd c;
    TEST_ASSERT_EQUAL_MESSAGE(P_OK, parse(topic, "5", 1, false, c), KEYS[i]);
    TEST_ASSERT_EQUAL_STRING(KEYS[i], c.key);
    TEST_ASSERT_EQUAL_STRING("5", c.value);
  }
}

void test_cmd_every_settable_key_fits() {
  for (size_t i = 0; i < entityCount(); i++) {
    Component k = entity(i).comp;
    if (k == SENSOR || k == BINARY_SENSOR) continue;
    TEST_ASSERT_TRUE_MESSAGE(strlen(entity(i).key) < sizeof(Cmd::key), entity(i).key);
  }
}

void test_cmd_number_digit_limits() {
  Cmd c;
  TEST_ASSERT_EQUAL(P_OK, parse("aquarea/set/tank_set", "999", 3, false, c));
  TEST_ASSERT_EQUAL_STRING("999", c.value);
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/tank_set", "-1234"));
  TEST_ASSERT_EQUAL(P_BAD_VALUE, parse("aquarea/set/tank_set", "1000"));
}

void test_parse_text() {
  for (int p = P_OK; p <= P_TOO_LONG; p++) {
    TEST_ASSERT_NOT_NULL(parseText((Parse)p));
    TEST_ASSERT_TRUE(strlen(parseText((Parse)p)) > 0);
  }
  TEST_ASSERT_EQUAL_STRING("ok", parseText(P_OK));
  TEST_ASSERT_NOT_NULL(parseText((Parse)200));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_entities_cover_spec);
  RUN_TEST(test_numbers_from_settings);
  RUN_TEST(test_discovery_topic);
  RUN_TEST(test_switch_payload);
  RUN_TEST(test_select_options);
  RUN_TEST(test_number_button_sensor_payloads);
  RUN_TEST(test_payload_fits);
  RUN_TEST(test_json_escape);
  RUN_TEST(test_setsettings_capacity_and_bounds);
  RUN_TEST(test_topic_truncation);
  RUN_TEST(test_has_entity_name_and_last_change);
  RUN_TEST(test_payloads_valid_json);
  RUN_TEST(test_cmd_ok);
  RUN_TEST(test_cmd_payload_not_nul_terminated);
  RUN_TEST(test_cmd_retained_first);
  RUN_TEST(test_cmd_bad_values);
  RUN_TEST(test_cmd_too_long);
  RUN_TEST(test_cmd_unknown);
  RUN_TEST(test_cmd_settings_follow_registration);
  RUN_TEST(test_cmd_real_setting_keys);
  RUN_TEST(test_cmd_every_settable_key_fits);
  RUN_TEST(test_cmd_number_digit_limits);
  RUN_TEST(test_parse_text);
  return UNITY_END();
}
