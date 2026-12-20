#include <unity.h>
#include <string.h>
#include "config_apply.h"

void setUp() {}
void tearDown() {}

static SettingsBlock base() {
  SettingsBlock b;
  memset(&b, 0, sizeof(b));
  strcpy(b.ssid, "home");
  strcpy(b.wifiPass, "secretpass");
  b.channel = 6; b.haveBssid = true;
  b.mqttPort = 1883; strcpy(b.mqttUser, "u"); strcpy(b.mqttPass, "p");
  b.mqttOn = true; b.mqttIp[0] = 192; b.mqttIp[1] = 0; b.mqttIp[2] = 2; b.mqttIp[3] = 1;
  return b;
}

void test_wifi_keeps_password_same_ssid() {
  SettingsBlock b = base();
  TEST_ASSERT_TRUE(ConfigApply::wifi(b, "home", "", false).ok);
  TEST_ASSERT_EQUAL_STRING("secretpass", b.wifiPass);
  TEST_ASSERT_EQUAL_UINT8(0, b.channel);
  TEST_ASSERT_FALSE(b.haveBssid);
}

void test_wifi_new_ssid_needs_password() {
  SettingsBlock b = base();
  ConfigApply::Result r = ConfigApply::wifi(b, "other", "", false);
  TEST_ASSERT_FALSE(r.ok);
  TEST_ASSERT_EQUAL_STRING("home", b.ssid);
  TEST_ASSERT_EQUAL_UINT8(6, b.channel);
}

void test_wifi_open_and_new_password() {
  SettingsBlock b = base();
  TEST_ASSERT_TRUE(ConfigApply::wifi(b, "cafe", "", true).ok);
  TEST_ASSERT_EQUAL_STRING("", b.wifiPass);
  TEST_ASSERT_TRUE(ConfigApply::wifi(b, "home", "newpassword", false).ok);
  TEST_ASSERT_EQUAL_STRING("newpassword", b.wifiPass);
  TEST_ASSERT_FALSE(ConfigApply::wifi(b, "home", "short", false).ok);
  TEST_ASSERT_FALSE(ConfigApply::wifi(b, "home", "newpassword", true).ok);
  TEST_ASSERT_FALSE(ConfigApply::wifi(b, "", "newpassword", false).ok);
}

void test_mqtt_empty_host_turns_off() {
  SettingsBlock b = base();
  TEST_ASSERT_TRUE(ConfigApply::mqtt(b, "", "", "", "").ok);
  TEST_ASSERT_FALSE(b.mqttOn);
  TEST_ASSERT_EQUAL_UINT8(192, b.mqttIp[0]);
  TEST_ASSERT_EQUAL_STRING("u", b.mqttUser);
  TEST_ASSERT_EQUAL_STRING("p", b.mqttPass);
}

void test_mqtt_set() {
  SettingsBlock b = base();
  b.mqttOn = false;
  TEST_ASSERT_TRUE(ConfigApply::mqtt(b, "192.0.2.9", "8883", "me", "pw").ok);
  TEST_ASSERT_TRUE(b.mqttOn);
  TEST_ASSERT_EQUAL_UINT8(9, b.mqttIp[3]);
  TEST_ASSERT_EQUAL_UINT16(8883, b.mqttPort);
  TEST_ASSERT_EQUAL_STRING("me", b.mqttUser);
  TEST_ASSERT_EQUAL_STRING("pw", b.mqttPass);
  // absent port/user/password keep the saved values
  TEST_ASSERT_TRUE(ConfigApply::mqtt(b, "192.0.2.10", nullptr, nullptr, nullptr).ok);
  TEST_ASSERT_EQUAL_UINT16(8883, b.mqttPort);
  TEST_ASSERT_EQUAL_STRING("pw", b.mqttPass);
}

void test_mqtt_errors_change_nothing() {
  SettingsBlock b = base();
  TEST_ASSERT_FALSE(ConfigApply::mqtt(b, "broker.local", "1883", "", "").ok);
  TEST_ASSERT_FALSE(ConfigApply::mqtt(b, "192.0.2.9", "0", "x", "").ok);
  TEST_ASSERT_FALSE(ConfigApply::mqtt(b, "192.0.2.9", "70000", "", "").ok);
  TEST_ASSERT_FALSE(ConfigApply::mqtt(b, "192.0.2.9", "18x", "", "").ok);
  TEST_ASSERT_EQUAL_UINT8(1, b.mqttIp[3]);
  TEST_ASSERT_EQUAL_STRING("u", b.mqttUser);
}

void test_ap_and_token() {
  SettingsBlock b = base();
  TEST_ASSERT_FALSE(ConfigApply::apPassword(b, "short").ok);
  TEST_ASSERT_TRUE(ConfigApply::apPassword(b, "longenough").ok);
  TEST_ASSERT_EQUAL_STRING("longenough", b.apPass);
  TEST_ASSERT_FALSE(ConfigApply::token("tooshort").ok);
  TEST_ASSERT_TRUE(ConfigApply::token("0123456789abcdef").ok);
}

static void noRaw(const ConfigApply::Result &r) {
  TEST_ASSERT_FALSE(r.ok);
  TEST_ASSERT_NULL(strchr(r.msg, '"'));
  TEST_ASSERT_NULL(strchr(r.msg, '\\'));
}

void test_error_messages_json_safe() {
  SettingsBlock b = base();
  noRaw(ConfigApply::wifi(b, "", "x", false));
  noRaw(ConfigApply::wifi(b, "other", "", false));
  noRaw(ConfigApply::wifi(b, "home", "short", false));
  noRaw(ConfigApply::wifi(b, "home", "newpassword", true));
  noRaw(ConfigApply::apPassword(b, "x"));
  noRaw(ConfigApply::token("x"));
  noRaw(ConfigApply::mqtt(b, "nohost", "", "", ""));
  noRaw(ConfigApply::mqtt(b, "192.0.2.9", "0", "", ""));
  noRaw(ConfigApply::mqtt(b, "192.0.2.9", "", "0123456789012345678901234567890123", ""));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_wifi_keeps_password_same_ssid);
  RUN_TEST(test_wifi_new_ssid_needs_password);
  RUN_TEST(test_wifi_open_and_new_password);
  RUN_TEST(test_mqtt_empty_host_turns_off);
  RUN_TEST(test_mqtt_set);
  RUN_TEST(test_mqtt_errors_change_nothing);
  RUN_TEST(test_ap_and_token);
  RUN_TEST(test_error_messages_json_safe);
  return UNITY_END();
}
