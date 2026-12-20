#include <unity.h>
#include <string.h>
#include "settings_block.h"

void setUp() {}
void tearDown() {}

void test_defaults_from_old_layout() {
  SettingsBlock b;
  SettingsBlockDefaults(b, "home", "pw123456", "devpass12");
  TEST_ASSERT_EQUAL_STRING("home", b.ssid);
  TEST_ASSERT_EQUAL_STRING("pw123456", b.wifiPass);
  TEST_ASSERT_EQUAL_STRING("devpass12", b.token);
  TEST_ASSERT_EQUAL_STRING("devpass12", b.apPass);
  TEST_ASSERT_FALSE(b.mqttOn);
  TEST_ASSERT_EQUAL_UINT8(0, b.channel);
  TEST_ASSERT_TRUE(SettingsBlockValid(b));
}

void test_defaults_blank_device() {
  SettingsBlock b;
  SettingsBlockDefaults(b, "", "", "devpass12");
  TEST_ASSERT_EQUAL_STRING("", b.ssid);
  TEST_ASSERT_TRUE(SettingsBlockValid(b));
}

void test_corrupt_crc_invalid() {
  SettingsBlock b;
  SettingsBlockDefaults(b, "home", "pw123456", "devpass12");
  b.token[3] ^= 0x01;
  TEST_ASSERT_FALSE(SettingsBlockValid(b));
}

void test_wrong_magic_invalid() {
  SettingsBlock b;
  memset(&b, 0xFF, sizeof(b));     // erased flash
  TEST_ASSERT_FALSE(SettingsBlockValid(b));
}

void test_device_password_shorter_than_16() {
  SettingsBlock b;
  SettingsBlockDefaults(b, "home", "pw", "devpass1");
  TEST_ASSERT_EQUAL_STRING("devpass1", b.token);
  TEST_ASSERT_TRUE(SettingsBlockValid(b));
}

void test_long_old_strings_truncated() {
  char longs[100];
  memset(longs, 'x', 99); longs[99] = 0;
  SettingsBlock b;
  SettingsBlockDefaults(b, longs, longs, "devpass12");
  TEST_ASSERT_EQUAL(32, strlen(b.ssid));
  TEST_ASSERT_EQUAL(64, strlen(b.wifiPass));
  TEST_ASSERT_TRUE(SettingsBlockValid(b));
}

void test_old_string_erased() {
  uint8_t raw[50]; memset(raw, 0xFF, sizeof(raw));
  char out[50]; memset(out, 'z', sizeof(out));
  SettingsOldString(raw, sizeof(raw), out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("", out);
}

void test_old_string_unterminated() {
  uint8_t raw[50]; memset(raw, 'x', sizeof(raw));
  char out[50];
  SettingsOldString(raw, sizeof(raw), out, sizeof(out));
  TEST_ASSERT_EQUAL(49, strlen(out));
}

void test_old_string_normal() {
  uint8_t raw[50] = {'h', 'o', 'm', 'e', 0, 'j', 'u', 'n', 'k'};
  char out[50];
  SettingsOldString(raw, sizeof(raw), out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("home", out);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_defaults_from_old_layout);
  RUN_TEST(test_defaults_blank_device);
  RUN_TEST(test_corrupt_crc_invalid);
  RUN_TEST(test_wrong_magic_invalid);
  RUN_TEST(test_device_password_shorter_than_16);
  RUN_TEST(test_long_old_strings_truncated);
  RUN_TEST(test_old_string_erased);
  RUN_TEST(test_old_string_unterminated);
  RUN_TEST(test_old_string_normal);
  return UNITY_END();
}
