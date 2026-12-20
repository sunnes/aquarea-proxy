#include <unity.h>
#include "command_parse.h"

using namespace CommandParse;

void setUp() {}
void tearDown() {}

void test_switch() {
  bool on = false;
  TEST_ASSERT_TRUE(parseSwitch("1", on)); TEST_ASSERT_TRUE(on);
  TEST_ASSERT_TRUE(parseSwitch("0", on)); TEST_ASSERT_FALSE(on);
  const char *bad[] = {"", "on", "ON", "2", "11", " 1", "1 ", "true", "-1"};
  for (const char *b : bad) TEST_ASSERT_FALSE_MESSAGE(parseSwitch(b, on), b);
  TEST_ASSERT_FALSE(parseSwitch(nullptr, on));
}

void test_int_ok() {
  int v = 99;
  TEST_ASSERT_TRUE(parseInt("50", v)); TEST_ASSERT_EQUAL(50, v);
  TEST_ASSERT_TRUE(parseInt("-5", v)); TEST_ASSERT_EQUAL(-5, v);
  TEST_ASSERT_TRUE(parseInt("0", v)); TEST_ASSERT_EQUAL(0, v);
  TEST_ASSERT_TRUE(parseInt("1000", v)); TEST_ASSERT_EQUAL(1000, v);
}

void test_int_bad() {
  int v = 7;
  const char *bad[] = {"", "-", " 50", "50 ", "50.0", "+5", "5a", "--5", "12345", "abc"};
  for (const char *b : bad) TEST_ASSERT_FALSE_MESSAGE(parseInt(b, v), b);
  TEST_ASSERT_FALSE(parseInt(nullptr, v));
  TEST_ASSERT_EQUAL(7, v);      // untouched on failure
}

void test_source_text() {
  char b[24];
  CommandParse::sourceText(false, nullptr, b, sizeof(b)); TEST_ASSERT_EQUAL_STRING("http", b);
  CommandParse::sourceText(false, "", b, sizeof(b)); TEST_ASSERT_EQUAL_STRING("http", b);
  CommandParse::sourceText(false, "cli", b, sizeof(b)); TEST_ASSERT_EQUAL_STRING("http/cli", b);
  CommandParse::sourceText(true, "cli", b, sizeof(b)); TEST_ASSERT_EQUAL_STRING("mqtt", b);
  CommandParse::sourceText(false, "0123456789abcdef", b, sizeof(b)); TEST_ASSERT_EQUAL_STRING("http/0123456789abcdef", b);
  CommandParse::sourceText(false, "0123456789abcdef", b, 8); TEST_ASSERT_EQUAL_STRING("http/01", b);
}

void test_result_kind() {
  TEST_ASSERT_EQUAL(Changes::OK, CommandParse::resultKind(true, false));
  TEST_ASSERT_EQUAL(Changes::REFUSED, CommandParse::resultKind(false, true));
  TEST_ASSERT_EQUAL(Changes::FAILED, CommandParse::resultKind(false, false));
}

// ---- register 144 as fields ----
static const Base ALL = baseFrom144(true, 0);
static void expectField(const FieldChange &c, const char *key, const char *o, const char *n, Changes::Result r) {
  TEST_ASSERT_EQUAL_STRING(key, c.key);
  TEST_ASSERT_EQUAL_STRING(o, c.oldText);
  TEST_ASSERT_EQUAL_STRING(n, c.newText);
  TEST_ASSERT_EQUAL(r, c.result);
}

void test_fields_each_alone() {
  FieldChange c[4];
  Base b = baseFrom144(true, 2);                       // heat, off
  TEST_ASSERT_EQUAL(1, fieldChanges(b, 3, 3, Changes::OK, c)); expectField(c[0], "power", "off", "on", Changes::OK);
  b = baseFrom144(true, 3);
  TEST_ASSERT_EQUAL(1, fieldChanges(b, 19, 19, Changes::OK, c)); expectField(c[0], "mode", "heat", "heat+tank", Changes::OK);
  TEST_ASSERT_EQUAL(1, fieldChanges(b, 67, 67, Changes::OK, c)); expectField(c[0], "quiet", "off", "on", Changes::OK);
  TEST_ASSERT_EQUAL(1, fieldChanges(b, 131, 131, Changes::OK, c)); expectField(c[0], "heater", "off", "on", Changes::OK);
  b = baseFrom144(true, 195);
  TEST_ASSERT_EQUAL(1, fieldChanges(b, 131, 131, Changes::OK, c)); expectField(c[0], "quiet", "on", "off", Changes::OK);
}

void test_fields_several_in_order() {
  FieldChange c[4];
  Base b = baseFrom144(true, 2);                       // heat, off, no quiet, no heater
  TEST_ASSERT_EQUAL(4, fieldChanges(b, 0xC0 | 32 | 1, 0xC0 | 32 | 1, Changes::OK, c));
  expectField(c[0], "power", "off", "on", Changes::OK);
  expectField(c[1], "mode", "heat", "auto", Changes::OK);
  expectField(c[2], "quiet", "off", "on", Changes::OK);
  expectField(c[3], "heater", "off", "on", Changes::OK);
}

void test_fields_nothing_changed() {
  FieldChange c[4];
  TEST_ASSERT_EQUAL(0, fieldChanges(baseFrom144(true, 211), 211, 211, Changes::OK, c));
}

void test_fields_unknown_old() {
  FieldChange c[4];
  TEST_ASSERT_EQUAL(4, fieldChanges(baseFrom144(false, 0), 211, 211, Changes::OK, c));
  expectField(c[0], "power", "", "on", Changes::OK);
  expectField(c[1], "mode", "", "heat+tank", Changes::OK);
  expectField(c[2], "quiet", "", "on", Changes::OK);
  expectField(c[3], "heater", "", "on", Changes::OK);
}

void test_fields_old_from_status() {
  FieldChange c[4];
  Base b = baseFromStatus(true, 1 | 2 | 64);           // on, heat, quiet; heater is not in the flags
  TEST_ASSERT_EQUAL(2, fieldChanges(b, 1 | 2 | 128, 1 | 2 | 128, Changes::OK, c));
  expectField(c[0], "quiet", "on", "off", Changes::OK);
  expectField(c[1], "heater", "", "on", Changes::OK);
  TEST_ASSERT_EQUAL(2, fieldChanges(b, 1 | 16 | 64, 1 | 16 | 64, Changes::OK, c));
  expectField(c[0], "mode", "heat", "tank", Changes::OK);
  expectField(c[1], "heater", "", "off", Changes::OK);
  TEST_ASSERT_EQUAL(1, fieldChanges(baseFromStatus(true, 1 | 2 | 64), 1 | 2 | 64, 1 | 2 | 64, Changes::OK, c));  // heater unknown
  expectField(c[0], "heater", "", "off", Changes::OK);
}

void test_fields_mismatch_per_field() {
  FieldChange c[4];
  // asked: power on + quiet on (65); answered: power on + quiet off (1). Base: off.
  TEST_ASSERT_EQUAL(2, fieldChanges(baseFrom144(true, 0), 65, 1, Changes::OK, c));
  expectField(c[0], "power", "off", "on", Changes::OK);
  expectField(c[1], "quiet", "on", "off", Changes::FAILED);
  // asked a mode, answered another
  TEST_ASSERT_EQUAL(1, fieldChanges(baseFrom144(true, 2), 4, 2, Changes::OK, c));
  expectField(c[0], "mode", "cool", "heat", Changes::FAILED);
}

void test_fields_overall_result() {
  FieldChange c[4];
  TEST_ASSERT_EQUAL(3, fieldChanges(baseFrom144(false, 0), 1, 1, Changes::REFUSED, c));   // power, quiet, heater
  expectField(c[0], "power", "", "on", Changes::REFUSED);
}

void test_mode_text_all_seven() {
  char b[32];
  const struct { uint8_t bits; const char *t; } m[] = {{2, "heat"}, {4, "cool"}, {32, "auto"}, {16, "tank"},
    {18, "heat+tank"}, {20, "cool+tank"}, {48, "auto+tank"}};
  for (auto &x : m) { modeText(x.bits | 1 | 64 | 128, b, sizeof(b)); TEST_ASSERT_EQUAL_STRING(x.t, b); }
  modeText(1, b, sizeof(b)); TEST_ASSERT_EQUAL_STRING("unknown", b);
  modeText(2 | 4, b, sizeof(b)); TEST_ASSERT_EQUAL_STRING("heat+cool", b);
}

void test_log_fields() {
  Changes::reset();
  logFieldChanges("panel", baseFrom144(true, 2), 3 | 64, 3, Changes::OK, 1000);
  TEST_ASSERT_EQUAL(2, Changes::count());
  TEST_ASSERT_EQUAL_STRING("power", Changes::at(0)->key);
  TEST_ASSERT_EQUAL_STRING("quiet", Changes::at(1)->key);
  TEST_ASSERT_EQUAL(Changes::FAILED, Changes::at(1)->result);
  Changes::reset();
}

void test_panel_change_worth_logging() {
  TEST_ASSERT_FALSE(CommandParse::panelChangeWorthLogging(true, 48, 48, false));   // same value re-pushed
  TEST_ASSERT_FALSE(CommandParse::panelChangeWorthLogging(false, 0, 25, false));   // first sighting
  TEST_ASSERT_TRUE(CommandParse::panelChangeWorthLogging(true, 48, 50, false));    // changed
  TEST_ASSERT_TRUE(CommandParse::panelChangeWorthLogging(true, 48, 48, true));     // HP answered differently
  TEST_ASSERT_TRUE(CommandParse::panelChangeWorthLogging(false, 0, 25, true));     // mismatch, unknown old
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_switch);
  RUN_TEST(test_int_ok);
  RUN_TEST(test_int_bad);
  RUN_TEST(test_source_text);
  RUN_TEST(test_result_kind);
  RUN_TEST(test_fields_each_alone);
  RUN_TEST(test_fields_several_in_order);
  RUN_TEST(test_fields_nothing_changed);
  RUN_TEST(test_fields_unknown_old);
  RUN_TEST(test_fields_old_from_status);
  RUN_TEST(test_fields_mismatch_per_field);
  RUN_TEST(test_fields_overall_result);
  RUN_TEST(test_mode_text_all_seven);
  RUN_TEST(test_log_fields);
  RUN_TEST(test_panel_change_worth_logging);
  return UNITY_END();
}
