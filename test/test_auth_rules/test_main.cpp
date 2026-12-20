#include <unity.h>
#include "auth_rules.h"

using namespace AuthRules;

void setUp() {}
void tearDown() {}

static const char *TOK = "abcdefghijklmnop";

void test_bearer_current() {
  TEST_ASSERT_TRUE(check("Bearer abcdefghijklmnop", TOK));
}

void test_basic_current() {
  TEST_ASSERT_TRUE(check("Basic YXF1YXJlYTphYmNkZWZnaGlqa2xtbm9w", TOK));
  TEST_ASSERT_FALSE(check("Basic YWRtaW46YWJjZGVmZ2hpamtsbW5vcA==", TOK));   // user "admin"
}

void test_old_token_does_not_pass() {
  TEST_ASSERT_FALSE(check("Bearer oldoldoldoldoldold", TOK));
}

void test_empty_token_never_matches() {
  TEST_ASSERT_FALSE(check("Bearer ", TOK));
  TEST_ASSERT_FALSE(check("Bearer abc", ""));
  TEST_ASSERT_FALSE(check("Bearer abc", nullptr));
}

void test_malformed() {
  TEST_ASSERT_FALSE(check(nullptr, TOK));
  TEST_ASSERT_FALSE(check("", TOK));
  TEST_ASSERT_FALSE(check("Bearer", TOK));
  TEST_ASSERT_FALSE(check("Basic !!!", TOK));
}

void test_wrong_token_and_equal() {
  TEST_ASSERT_FALSE(check("Bearer abcdefghijklmnoq", TOK));
  TEST_ASSERT_TRUE(equalConstTime("abc", "abc"));
  TEST_ASSERT_FALSE(equalConstTime("abc", "abcd"));
}

void test_scheme_case_and_spaces() {
  TEST_ASSERT_TRUE(check("bearer abcdefghijklmnop", TOK));
  TEST_ASSERT_TRUE(check("BEARER   abcdefghijklmnop", TOK));
  TEST_ASSERT_TRUE(check("BASIC  YXF1YXJlYTphYmNkZWZnaGlqa2xtbm9w", TOK));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_bearer_current);
  RUN_TEST(test_basic_current);
  RUN_TEST(test_old_token_does_not_pass);
  RUN_TEST(test_empty_token_never_matches);
  RUN_TEST(test_malformed);
  RUN_TEST(test_wrong_token_and_equal);
  RUN_TEST(test_scheme_case_and_spaces);
  return UNITY_END();
}
