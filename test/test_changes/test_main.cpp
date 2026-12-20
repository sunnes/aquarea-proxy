#include <unity.h>
#include <string.h>
#include <stdio.h>
#include "changes.h"

using namespace Changes;

void setUp() { reset(); }
void tearDown() {}

void test_add_and_seq() {
  add("panel", "tank_set", "45", "50", OK, 1000);
  add("mqtt", "power", "off", "on", OK, 2000);
  add("resync", "command", "a", "b", FAILED, 3000);
  TEST_ASSERT_EQUAL(3, count());
  TEST_ASSERT_EQUAL(1, at(0)->seq);
  TEST_ASSERT_EQUAL(3, newest()->seq);
}

void test_count_saturates() {
  for (uint32_t i = 0; i < 65540; i++) add("mqtt", "power", "off", "on", OK, 1000 + i);
  TEST_ASSERT_EQUAL(1, count());
  TEST_ASSERT_EQUAL(65535, newest()->count);
}

void test_fold_repeat() {
  add("mqtt", "tank_set", "45", "50", OK, 1000);
  add("mqtt", "tank_set", "45", "50", OK, 1000 + 2 * 60 * 1000);
  TEST_ASSERT_EQUAL(1, count());
  TEST_ASSERT_EQUAL(2, newest()->count);
  TEST_ASSERT_EQUAL(1000 + 120000, newest()->lastMs);
  TEST_ASSERT_EQUAL(1000, newest()->firstMs);
  TEST_ASSERT_EQUAL(1, newest()->seq);
  add("mqtt", "tank_set", "45", "50", OK, 1000 + 120000 + 6 * 60 * 1000);
  TEST_ASSERT_EQUAL(2, count());
  TEST_ASSERT_EQUAL(2, newest()->seq);
}

void test_no_fold_different_result() {
  add("mqtt", "power", "off", "on", REFUSED, 1000);
  add("mqtt", "power", "off", "on", OK, 2000);
  TEST_ASSERT_EQUAL(2, count());
}

void test_ring_wraps() {
  for (int i = 0; i < 20; i++) {
    char v[8]; snprintf(v, sizeof v, "%d", i);
    add("panel", "tank_set", "0", v, OK, 1000 + i);
  }
  TEST_ASSERT_EQUAL(16, count());
  TEST_ASSERT_EQUAL(5, at(0)->seq);
  TEST_ASSERT_EQUAL(20, newest()->seq);
}

void test_json() {
  for (int i = 0; i < 11; i++) { char v[8]; snprintf(v, sizeof v, "%d", i); add("panel", "k", "0", v, OK, 0); }
  add("mqtt", "tank_set", "45", "50", OK, 10000);
  char buf[200];
  toJson(*newest(), 40000, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING(
      "{\"seq\":12,\"age_s\":30,\"source\":\"mqtt\",\"key\":\"tank_set\",\"old\":\"45\",\"new\":\"50\",\"result\":\"ok\",\"count\":1}",
      buf);
}

void test_long_text_truncated() {
  add("http/a\"b", "k", "o\\ld", "0123456789012345678901234567890123456789", FAILED, 0);
  const Entry *e = newest();
  TEST_ASSERT_EQUAL(31, strlen(e->newText));
  char buf[250];
  toJson(*e, 0, buf, sizeof buf);
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"source\":\"http/a\\\"b\""));
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"old\":\"o\\\\ld\""));
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"result\":\"failed\""));
  TEST_ASSERT_EQUAL('}', buf[strlen(buf) - 1]);
  char small[20];
  toJson(*e, 0, small, sizeof small);        // too small: still NUL-terminated
  TEST_ASSERT_EQUAL_STRING("", small);       // never a cut document
  char exact[250];
  toJson(*e, 0, exact, sizeof exact);
  size_t need = strlen(exact);
  char tight[250];
  toJson(*e, 0, tight, need + 1);            // exactly enough
  TEST_ASSERT_EQUAL_STRING(exact, tight);
  toJson(*e, 0, tight, need);                // one byte short
  TEST_ASSERT_EQUAL_STRING("", tight);
}

void test_key_source_truncated() {
  add("0123456789012345678901234567890", "heat_off_outdoor_and_more_x", "a", "b", OK, 0);
  TEST_ASSERT_EQUAL(23, strlen(newest()->source));
  TEST_ASSERT_EQUAL(19, strlen(newest()->key));
  add("p", "heat_off_outdoor", "a", "b", OK, 0);
  TEST_ASSERT_EQUAL_STRING("heat_off_outdoor", newest()->key);
}

void test_aba_not_folded() {
  add("mqtt", "tank_set", "45", "50", OK, 1000);
  add("mqtt", "tank_set", "50", "45", OK, 2000);
  add("mqtt", "tank_set", "45", "50", OK, 3000);
  TEST_ASSERT_EQUAL(3, count());
  TEST_ASSERT_EQUAL(3, newest()->seq);
  TEST_ASSERT_EQUAL(1, newest()->count);
}

void test_fold_after_other_key() {
  add("mqtt", "tank_set", "45", "50", OK, 1000);
  add("mqtt", "heat_set", "1", "2", OK, 2000);
  add("mqtt", "tank_set", "45", "50", OK, 3000);
  TEST_ASSERT_EQUAL(2, count());
  TEST_ASSERT_EQUAL(2, at(0)->count);
  TEST_ASSERT_EQUAL(1, at(0)->seq);
}

void test_fold_boundary_inclusive() {
  add("mqtt", "k", "a", "b", OK, 1000);
  add("mqtt", "k", "a", "b", OK, 1000 + FOLD_MS);
  TEST_ASSERT_EQUAL(1, count());
  add("mqtt", "k", "a", "b", OK, 1000 + FOLD_MS + FOLD_MS + 1);
  TEST_ASSERT_EQUAL(2, count());
}

void test_fold_across_wrap() {
  uint32_t t = 0xFFFFFFFFUL - 1000;
  add("mqtt", "k", "a", "b", OK, t);
  add("mqtt", "k", "a", "b", OK, t + 60000);          // wraps past 0
  TEST_ASSERT_EQUAL(1, count());
  TEST_ASSERT_EQUAL(2, newest()->count);
}

void test_no_fold_after_eviction() {
  add("mqtt", "k", "a", "b", OK, 1000);
  for (int i = 0; i < 16; i++) { char kk[8]; snprintf(kk, sizeof kk, "x%d", i); add("panel", kk, "0", "1", OK, 1100); }
  add("mqtt", "k", "a", "b", OK, 1200);
  TEST_ASSERT_EQUAL(16, count());
  TEST_ASSERT_EQUAL(1, newest()->count);
  TEST_ASSERT_EQUAL(18, newest()->seq);
}

void test_at_past_end() {
  TEST_ASSERT_NULL(at(0));
  TEST_ASSERT_NULL(newest());
  add("mqtt", "k", "a", "b", OK, 1);
  TEST_ASSERT_NOT_NULL(at(0));
  TEST_ASSERT_NULL(at(1));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_add_and_seq);
  RUN_TEST(test_fold_repeat);
  RUN_TEST(test_no_fold_different_result);
  RUN_TEST(test_ring_wraps);
  RUN_TEST(test_json);
  RUN_TEST(test_long_text_truncated);
  RUN_TEST(test_key_source_truncated);
  RUN_TEST(test_aba_not_folded);
  RUN_TEST(test_fold_after_other_key);
  RUN_TEST(test_fold_boundary_inclusive);
  RUN_TEST(test_fold_across_wrap);
  RUN_TEST(test_no_fold_after_eviction);
  RUN_TEST(test_at_past_end);
  RUN_TEST(test_count_saturates);
  return UNITY_END();
}
