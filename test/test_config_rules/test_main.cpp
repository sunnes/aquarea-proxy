#include <unity.h>
#include <string.h>
#include "config_rules.h"

void setUp() {}
void tearDown() {}

static void rep(char *buf, size_t n, char c) { memset(buf, c, n); buf[n] = 0; }

void test_token_lengths() {
  char b[80];
  rep(b, 15, 'a'); TEST_ASSERT_FALSE(ConfigRules::validToken(b));
  rep(b, 16, 'a'); TEST_ASSERT_TRUE(ConfigRules::validToken(b));
  rep(b, 64, 'a'); TEST_ASSERT_TRUE(ConfigRules::validToken(b));
  rep(b, 65, 'a'); TEST_ASSERT_FALSE(ConfigRules::validToken(b));
  TEST_ASSERT_FALSE(ConfigRules::validToken("aaaaaaaa aaaaaaaa"));
  TEST_ASSERT_FALSE(ConfigRules::validToken("aaaaaaaa\"aaaaaaaa"));
  TEST_ASSERT_FALSE(ConfigRules::validToken("aaaaaaaa'aaaaaaaa"));
  TEST_ASSERT_FALSE(ConfigRules::validToken("aaaaaaaa`aaaaaaaa"));
  TEST_ASSERT_TRUE(ConfigRules::validToken("aaaaaaaa-_.~!#aaaaaaaa"));
}

void test_ap_password() {
  char b[80];
  rep(b, 7, 'a');  TEST_ASSERT_FALSE(ConfigRules::validApPassword(b));
  rep(b, 8, 'a');  TEST_ASSERT_TRUE(ConfigRules::validApPassword(b));
  rep(b, 63, 'a'); TEST_ASSERT_TRUE(ConfigRules::validApPassword(b));
  rep(b, 64, 'a'); TEST_ASSERT_FALSE(ConfigRules::validApPassword(b));
}

void test_ipv4() {
  uint8_t o[4] = {0};
  TEST_ASSERT_TRUE(ConfigRules::parseIPv4("192.0.2.5", o));
  TEST_ASSERT_EQUAL_UINT8(192, o[0]);
  TEST_ASSERT_EQUAL_UINT8(0, o[1]);
  TEST_ASSERT_EQUAL_UINT8(2, o[2]);
  TEST_ASSERT_EQUAL_UINT8(5, o[3]);
  const char *bad[] = {"256.1.1.1", "1.2.3", "ha.local", "", "1.2.3.4 "};
  for (const char *s : bad) TEST_ASSERT_FALSE_MESSAGE(ConfigRules::parseIPv4(s, o), s);
}

void test_port() {
  TEST_ASSERT_FALSE(ConfigRules::validPort(0));
  TEST_ASSERT_TRUE(ConfigRules::validPort(1));
  TEST_ASSERT_TRUE(ConfigRules::validPort(65535));
  TEST_ASSERT_FALSE(ConfigRules::validPort(65536));
}

void test_by_tag() {
  char b[32];
  TEST_ASSERT_TRUE(ConfigRules::validByTag("aquarea-control"));
  TEST_ASSERT_TRUE(ConfigRules::validByTag("cli"));
  TEST_ASSERT_FALSE(ConfigRules::validByTag("Aquarea"));
  rep(b, 17, 'a'); TEST_ASSERT_FALSE(ConfigRules::validByTag(b));
  TEST_ASSERT_FALSE(ConfigRules::validByTag(""));
}

void test_ssid() {
  char b[40];
  TEST_ASSERT_FALSE(ConfigRules::validSsid(""));
  rep(b, 32, 'a'); TEST_ASSERT_TRUE(ConfigRules::validSsid(b));
  rep(b, 33, 'a'); TEST_ASSERT_FALSE(ConfigRules::validSsid(b));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_token_lengths);
  RUN_TEST(test_ap_password);
  RUN_TEST(test_ipv4);
  RUN_TEST(test_port);
  RUN_TEST(test_by_tag);
  RUN_TEST(test_ssid);
  return UNITY_END();
}
