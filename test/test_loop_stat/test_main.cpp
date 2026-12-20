#include <unity.h>
#include "loop_stat.h"

using namespace LoopStat;

void setUp() { reset(); }
void tearDown() {}

void test_empty_is_zero() { TEST_ASSERT_EQUAL(0, maxMs(12345)); }

void test_max_within_window() {
  add(5, 1000); add(40, 2000); add(7, 3000);
  TEST_ASSERT_EQUAL(40, maxMs(3000));
  TEST_ASSERT_EQUAL(40, maxMs(3000));    // reading does not reset
}

void test_carried_into_next_window() {
  add(40, 1000); add(3, 1000 + WINDOW_MS + 10);
  TEST_ASSERT_EQUAL(40, maxMs(1000 + WINDOW_MS + 10));
  add(9, 1000 + WINDOW_MS + 20);
  TEST_ASSERT_EQUAL(40, maxMs(1000 + WINDOW_MS + 20));
}

void test_gone_after_two_windows() {
  add(40, 1000); add(3, 1000 + WINDOW_MS + 10);
  TEST_ASSERT_EQUAL(3, maxMs(1000 + 2 * WINDOW_MS + 10));
  TEST_ASSERT_EQUAL(0, maxMs(1000 + 3 * WINDOW_MS));
}

void test_long_gap_clears_both() {
  add(40, 1000); add(30, 1000 + WINDOW_MS + 1);
  TEST_ASSERT_EQUAL(0, maxMs(1000 + 10 * WINDOW_MS));
  add(2, 1000 + 10 * WINDOW_MS);
  TEST_ASSERT_EQUAL(2, maxMs(1000 + 10 * WINDOW_MS));
}

void test_millis_wrap() {
  uint32_t t = 0xFFFFFFFFu - 1000;
  add(40, t);
  add(3, t + 2000);                      // wrapped, same window
  TEST_ASSERT_EQUAL(40, maxMs(t + 2000));
  uint32_t t2 = t + WINDOW_MS + 5;       // next window, after the wrap
  add(4, t2);
  TEST_ASSERT_EQUAL(40, maxMs(t2));
  TEST_ASSERT_EQUAL(4, maxMs(t + 2 * WINDOW_MS + 10));
}

void test_earlier_time_after_roll_keeps_both() {
  add(100, 1000);                                    // the earlier window's max is the larger one
  uint32_t start = 1000 + WINDOW_MS - 50;           // pass begins just before the window ends
  TEST_ASSERT_EQUAL(100, maxMs(1000 + WINDOW_MS + 10));  // a read inside the pass rolls the window
  add(90, start);                                    // end of pass, stamped with its start time
  TEST_ASSERT_EQUAL(100, maxMs(1000 + WINDOW_MS + 20));  // the earlier max is not cleared
  TEST_ASSERT_EQUAL(100, maxMs(1000 + 2 * WINDOW_MS - 1));
  TEST_ASSERT_EQUAL(90, maxMs(1000 + 2 * WINDOW_MS + 10));  // next window: the new pass remains
}

void test_sections_are_independent() {
  addSection(HTTP, 90, 1000);
  addSection(MQTT, 20, 1000);
  add(110, 1000);
  TEST_ASSERT_EQUAL(90, sectionMaxMs(HTTP, 2000));
  TEST_ASSERT_EQUAL(20, sectionMaxMs(MQTT, 2000));
  TEST_ASSERT_EQUAL(0, sectionMaxMs(BUS, 2000));
  TEST_ASSERT_EQUAL(110, maxMs(2000));
}

void test_section_windows_roll() {
  addSection(HTTP, 90, 1000);
  addSection(HTTP, 5, 1000 + WINDOW_MS + 10);
  TEST_ASSERT_EQUAL(90, sectionMaxMs(HTTP, 1000 + WINDOW_MS + 10));
  TEST_ASSERT_EQUAL(5, sectionMaxMs(HTTP, 1000 + 2 * WINDOW_MS + 10));
}

void test_section_out_of_range_ignored() {
  addSection(-1, 50, 1000);
  addSection(SECTIONS, 50, 1000);
  TEST_ASSERT_EQUAL(0, sectionMaxMs(-1, 1000));
  TEST_ASSERT_EQUAL(0, sectionMaxMs(SECTIONS, 1000));
  TEST_ASSERT_EQUAL_STRING("", sectionName(SECTIONS));
}

void test_section_names() {
  TEST_ASSERT_EQUAL_STRING("ota", sectionName(OTA));
  TEST_ASSERT_EQUAL_STRING("http", sectionName(HTTP));
  TEST_ASSERT_EQUAL_STRING("bus", sectionName(BUS));
  TEST_ASSERT_EQUAL_STRING("mqtt", sectionName(MQTT));
}

void test_reset_clears_sections() {
  addSection(HTTP, 90, 1000);
  reset();
  TEST_ASSERT_EQUAL(0, sectionMaxMs(HTTP, 1000));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_empty_is_zero);
  RUN_TEST(test_max_within_window);
  RUN_TEST(test_carried_into_next_window);
  RUN_TEST(test_gone_after_two_windows);
  RUN_TEST(test_long_gap_clears_both);
  RUN_TEST(test_millis_wrap);
  RUN_TEST(test_earlier_time_after_roll_keeps_both);
  RUN_TEST(test_sections_are_independent);
  RUN_TEST(test_section_windows_roll);
  RUN_TEST(test_section_out_of_range_ignored);
  RUN_TEST(test_section_names);
  RUN_TEST(test_reset_clears_sections);
  return UNITY_END();
}
