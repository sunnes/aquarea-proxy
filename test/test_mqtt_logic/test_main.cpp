#include <unity.h>
#include <string.h>
#include "mqtt_logic.h"
#include "mqtt_format.h"

using namespace MqttLogic;

void setUp() {}
void tearDown() {}

static const uint32_t MID = 20;   // rnd giving no jitter: 80 + 20 % 41 = 100 %

// ---------------- Backoff ----------------

void test_backoff_due_at_once_after_reset() {
  Backoff b; b.reset(1000);
  TEST_ASSERT_TRUE(b.due(1000));
  TEST_ASSERT_EQUAL_UINT32(5000, b.nextDelayMs());
}

void test_backoff_doubles_to_cap() {
  Backoff b; b.reset(0);
  uint32_t now = 0;
  const uint32_t expect[] = {5000, 10000, 20000, 40000, 80000, 160000, 300000, 300000};
  for (uint32_t e : expect) {
    b.failed(now, MID);
    TEST_ASSERT_EQUAL_UINT32(e, b.waitMs());
    TEST_ASSERT_FALSE(b.due(now + e - 1));
    TEST_ASSERT_TRUE(b.due(now + e));
    now += e;
  }
}

void test_backoff_jitter_bounds() {
  Backoff lo; lo.reset(0); lo.failed(0, 0);        // 0 % 41 = 0  -> 80 %
  TEST_ASSERT_EQUAL_UINT32(4000, lo.waitMs());
  Backoff hi; hi.reset(0); hi.failed(0, 40);       // 40 % 41 = 40 -> 120 %
  TEST_ASSERT_EQUAL_UINT32(6000, hi.waitMs());
  Backoff cap; cap.reset(0);
  for (int i = 0; i < 12; i++) cap.failed(0, 40);
  TEST_ASSERT_EQUAL_UINT32(360000, cap.waitMs());   // 5 min + 20 %
  for (uint32_t r = 0; r < 1000; r++) {
    Backoff b; b.reset(0); b.failed(0, r * 2654435761u);
    TEST_ASSERT_TRUE(b.waitMs() >= 4000 && b.waitMs() <= 6000);
  }
}

void test_backoff_reset_restarts_at_5s() {
  Backoff b; b.reset(0);
  for (int i = 0; i < 5; i++) b.failed(0, MID);
  b.reset(7);
  TEST_ASSERT_TRUE(b.due(7));
  b.failed(7, MID);
  TEST_ASSERT_EQUAL_UINT32(5000, b.waitMs());
}

void test_backoff_millis_wrap() {
  Backoff b; b.reset(0);
  uint32_t t = 0xFFFFF000u;
  b.failed(t, MID);                           // wait 5 s across the wrap
  TEST_ASSERT_FALSE(b.due(t + 4999));
  TEST_ASSERT_TRUE(b.due(t + 5000));          // t + 5000 wraps to a small value
}

// ---------------- Link ----------------

void test_link_connects_when_allowed() {
  Link l; l.reset(0);
  TEST_ASSERT_EQUAL(Link::NONE, l.poll(0, false, MID));     // no Wi-Fi / not configured
  TEST_ASSERT_EQUAL(Link::IDLE, l.state());
  TEST_ASSERT_EQUAL(Link::CONNECT, l.poll(10, true, MID));
  TEST_ASSERT_EQUAL(Link::CONNECTING, l.state());
  TEST_ASSERT_EQUAL(Link::NONE, l.poll(20, true, MID));     // only one attempt at a time
  l.connected(100);
  TEST_ASSERT_EQUAL(Link::CONNECTED, l.state());
  TEST_ASSERT_EQUAL(Link::NONE, l.poll(200, true, MID));
}

void test_link_connect_timeout_aborts_and_waits() {
  Link l; l.reset(0);
  TEST_ASSERT_EQUAL(Link::CONNECT, l.poll(0, true, MID));
  TEST_ASSERT_EQUAL(Link::NONE, l.poll(Link::CONNECT_TIMEOUT_MS - 1, true, MID));
  TEST_ASSERT_EQUAL(Link::ABORT, l.poll(Link::CONNECT_TIMEOUT_MS, true, MID));   // TCP accepted, no CONNACK
  TEST_ASSERT_EQUAL(Link::IDLE, l.state());
  uint32_t t = Link::CONNECT_TIMEOUT_MS;
  l.disconnected(t + 1, MID);                    // the library's callback for our own abort: ignored
  TEST_ASSERT_EQUAL(Link::NONE, l.poll(t + 4999, true, MID));
  TEST_ASSERT_EQUAL(Link::CONNECT, l.poll(t + 5000, true, MID));
  TEST_ASSERT_EQUAL(Link::ABORT, l.poll(t + 5000 + Link::CONNECT_TIMEOUT_MS, true, MID));
  t += 5000 + Link::CONNECT_TIMEOUT_MS;
  TEST_ASSERT_EQUAL(Link::NONE, l.poll(t + 9999, true, MID));   // doubled
  TEST_ASSERT_EQUAL(Link::CONNECT, l.poll(t + 10000, true, MID));
}

void test_link_refused_connect_doubles() {
  Link l; l.reset(0);
  l.poll(0, true, MID);
  l.disconnected(50, MID);                       // TCP refused / CONNACK refused
  TEST_ASSERT_EQUAL(Link::IDLE, l.state());
  TEST_ASSERT_EQUAL(Link::NONE, l.poll(5049, true, MID));
  TEST_ASSERT_EQUAL(Link::CONNECT, l.poll(5050, true, MID));
  l.disconnected(5060, MID);
  TEST_ASSERT_EQUAL(Link::NONE, l.poll(5060 + 9999, true, MID));
  TEST_ASSERT_EQUAL(Link::CONNECT, l.poll(5060 + 10000, true, MID));
}

void test_link_short_connection_keeps_doubling() {
  Link l; l.reset(0);
  l.poll(0, true, MID); l.disconnected(1, MID);              // next wait 5 s, then 10 s
  l.poll(5001, true, MID); l.connected(5002);
  l.disconnected(5002 + 1000, MID);                          // dropped after 1 s: 10 s
  TEST_ASSERT_EQUAL(Link::NONE, l.poll(6002 + 9999, true, MID));
  TEST_ASSERT_EQUAL(Link::CONNECT, l.poll(6002 + 10000, true, MID));
}

void test_link_stable_connection_drop_waits_5s() {
  Link l; l.reset(0);
  l.poll(0, true, MID); l.disconnected(1, MID);
  l.poll(5001, true, MID); l.disconnected(5002, MID);        // delay is now 20 s
  l.poll(15002, true, MID); l.connected(15003);
  uint32_t drop = 15003 + Link::STABLE_MS;
  l.disconnected(drop, MID);
  TEST_ASSERT_EQUAL(Link::NONE, l.poll(drop + 4999, true, MID));
  TEST_ASSERT_EQUAL(Link::CONNECT, l.poll(drop + 5000, true, MID));
}

void test_link_wifi_lost_aborts() {
  Link l; l.reset(0);
  l.poll(0, true, MID); l.connected(10);
  TEST_ASSERT_EQUAL(Link::ABORT, l.poll(20, false, MID));
  TEST_ASSERT_EQUAL(Link::IDLE, l.state());
  TEST_ASSERT_EQUAL(Link::NONE, l.poll(30, false, MID));
  l.disconnected(25, MID);                                    // late callback of the abort: ignored
  TEST_ASSERT_EQUAL(Link::IDLE, l.state());
  l.reset(40);                                                // Wi-Fi back
  TEST_ASSERT_EQUAL(Link::CONNECT, l.poll(40, true, MID));
  // while connecting
  TEST_ASSERT_EQUAL(Link::ABORT, l.poll(50, false, MID));
}

void test_link_reset_retries_now() {
  Link l; l.reset(0);
  for (uint32_t t = 0; t < 2000000; t += Link::CONNECT_TIMEOUT_MS) l.poll(t, true, MID);   // long backoff
  l.reset(3000000);
  TEST_ASSERT_EQUAL(Link::CONNECT, l.poll(3000000, true, MID));
}

// ---------------- Ring ----------------

static Ring::Put putStr(Ring &r, const char *topic, const char *p, bool retained = false) {
  size_t n = strlen(p);
  return r.put(topic, (const uint8_t *)p, n, 0, n, retained);
}

void test_ring_fifo_and_full() {
  static Ring r; r.clear();
  Msg m;
  TEST_ASSERT_FALSE(r.take(m));
  TEST_ASSERT_EQUAL(Ring::PUT_DONE, putStr(r, "aquarea/set/power", "ON"));
  TEST_ASSERT_EQUAL(Ring::PUT_DONE, putStr(r, "aquarea/set/mode", "heat", true));
  TEST_ASSERT_EQUAL(Ring::PUT_DONE, putStr(r, "aquarea/set/tank_set", "50"));
  TEST_ASSERT_EQUAL(Ring::PUT_DONE, putStr(r, "aquarea/set/quiet", "OFF"));
  TEST_ASSERT_EQUAL(4, r.size());
  TEST_ASSERT_EQUAL(Ring::PUT_BUSY, putStr(r, "aquarea/set/heater", "ON"));
  TEST_ASSERT_EQUAL(4, r.size());
  TEST_ASSERT_TRUE(r.take(m));
  TEST_ASSERT_EQUAL_STRING("aquarea/set/power", m.topic);
  TEST_ASSERT_EQUAL(2, m.len);
  TEST_ASSERT_EQUAL_MEMORY("ON", m.payload, 2);
  TEST_ASSERT_FALSE(m.retained);
  TEST_ASSERT_TRUE(r.take(m));
  TEST_ASSERT_EQUAL_STRING("aquarea/set/mode", m.topic);
  TEST_ASSERT_TRUE(m.retained);
  TEST_ASSERT_EQUAL(Ring::PUT_DONE, putStr(r, "aquarea/set/heater", "ON"));   // room again
  TEST_ASSERT_TRUE(r.take(m)); TEST_ASSERT_EQUAL_STRING("aquarea/set/tank_set", m.topic);
  TEST_ASSERT_TRUE(r.take(m)); TEST_ASSERT_EQUAL_STRING("aquarea/set/quiet", m.topic);
  TEST_ASSERT_TRUE(r.take(m)); TEST_ASSERT_EQUAL_STRING("aquarea/set/heater", m.topic);
  TEST_ASSERT_FALSE(r.take(m));
}

void test_ring_index_wraps() {
  static Ring r; r.clear();
  Msg m;
  for (int i = 0; i < 600; i++) {     // past the uint8_t index wrap
    char p[8]; p[0] = (char)('0' + i % 10); p[1] = 0;
    TEST_ASSERT_EQUAL(Ring::PUT_DONE, putStr(r, "t", p));
    TEST_ASSERT_TRUE(r.take(m));
    TEST_ASSERT_EQUAL('0' + i % 10, m.payload[0]);
  }
  TEST_ASSERT_EQUAL(0, r.size());
}

void test_ring_long_payload_keeps_full_len() {
  static Ring r; r.clear();
  uint8_t big[200]; memset(big, 'x', sizeof big);
  TEST_ASSERT_EQUAL(Ring::PUT_DONE, r.put("aquarea/set/power", big, 200, 0, 200, false));
  Msg m; TEST_ASSERT_TRUE(r.take(m));
  TEST_ASSERT_EQUAL(200, m.len);
}

void test_ring_chunks_assembled() {
  static Ring r; r.clear();
  const uint8_t a[] = {'h', 'e'}, b[] = {'a', 't'};
  TEST_ASSERT_EQUAL(Ring::PUT_PART, r.put("aquarea/set/mode", a, 2, 0, 4, false));
  Msg m; TEST_ASSERT_FALSE(r.take(m));             // not visible until complete
  TEST_ASSERT_EQUAL(Ring::PUT_DONE, r.put("aquarea/set/mode", b, 2, 2, 4, false));
  TEST_ASSERT_TRUE(r.take(m));
  TEST_ASSERT_EQUAL(4, m.len);
  TEST_ASSERT_EQUAL_MEMORY("heat", m.payload, 4);
  // a long chunked message: only the first PAYLOAD bytes are kept, len is the total
  uint8_t c[50]; memset(c, 'y', sizeof c);
  TEST_ASSERT_EQUAL(Ring::PUT_PART, r.put("x", c, 50, 0, 150, false));
  TEST_ASSERT_EQUAL(Ring::PUT_PART, r.put("x", c, 50, 50, 150, false));
  TEST_ASSERT_EQUAL(Ring::PUT_DONE, r.put("x", c, 50, 100, 150, false));
  TEST_ASSERT_TRUE(r.take(m));
  TEST_ASSERT_EQUAL(150, m.len);
}

void test_ring_chunks_of_dropped_message_ignored() {
  static Ring r; r.clear();
  for (int i = 0; i < 4; i++) putStr(r, "t", "1");
  const uint8_t a[] = {'h', 'e'};
  TEST_ASSERT_EQUAL(Ring::PUT_BUSY, r.put("aquarea/set/mode", a, 2, 0, 4, false));
  Msg m; r.take(m);                                 // room now, but the rest of the dropped one
  TEST_ASSERT_EQUAL(Ring::PUT_DROPPED, r.put("aquarea/set/mode", a, 2, 2, 4, false));
  TEST_ASSERT_EQUAL(3, r.size());
  TEST_ASSERT_EQUAL(Ring::PUT_DROPPED, r.put("x", a, 2, 5, 9, false));   // stray chunk
  TEST_ASSERT_EQUAL(Ring::PUT_DONE, putStr(r, "t", "2"));
}

void test_ring_topic_cut_and_terminated() {
  static Ring r; r.clear();
  char longTopic[100]; memset(longTopic, 'a', 99); longTopic[99] = 0;
  TEST_ASSERT_EQUAL(Ring::PUT_DONE, putStr(r, longTopic, "1"));
  Msg m; TEST_ASSERT_TRUE(r.take(m));
  TEST_ASSERT_EQUAL(Msg::TOPIC - 1, strlen(m.topic));
}

// ---------------- Topics ----------------

void test_topics_all_due_after_reset() {
  static Topics t; t.reset(0);
  for (size_t i = 0; i < Topics::N; i++) TEST_ASSERT_TRUE(t.due(i, "x", false, 0));
  TEST_ASSERT_FALSE(t.due(Topics::N, "x", true, 0));    // out of range: never due
}

void test_topics_unchanged_not_due() {
  static Topics t; t.reset(0);
  t.published(3, "21", 100);
  TEST_ASSERT_FALSE(t.due(3, "21", false, 100));
  TEST_ASSERT_FALSE(t.due(3, "21", true, 100000));
}

void test_topics_10s_gap_for_normal() {
  static Topics t; t.reset(0);
  t.published(3, "21", 1000);
  TEST_ASSERT_FALSE(t.due(3, "22", false, 1000 + 9999));
  TEST_ASSERT_TRUE(t.due(3, "22", false, 1000 + 10000));
}

void test_topics_immediate() {
  static Topics t; t.reset(0);
  t.published(0, "ON", 1000);
  TEST_ASSERT_TRUE(t.due(0, "OFF", true, 1001));
}

void test_topics_full_republish() {
  static Topics t; t.reset(0);
  t.published(5, "a", 10);
  t.tick(Topics::FULL_MS - 1);
  TEST_ASSERT_FALSE(t.due(5, "a", false, Topics::FULL_MS - 1));
  t.tick(Topics::FULL_MS);
  TEST_ASSERT_TRUE(t.due(5, "a", false, Topics::FULL_MS));     // even unchanged, even within 10 s of... anything
  t.published(5, "a", Topics::FULL_MS);
  TEST_ASSERT_FALSE(t.due(5, "a", false, Topics::FULL_MS + 1));
  t.tick(2 * Topics::FULL_MS - 1);
  TEST_ASSERT_FALSE(t.due(5, "a", false, 2 * Topics::FULL_MS - 1));
  t.tick(2 * Topics::FULL_MS);
  TEST_ASSERT_TRUE(t.due(5, "a", false, 2 * Topics::FULL_MS));
}

void test_topics_reset_restarts_period() {
  static Topics t; t.reset(0);
  t.published(1, "a", 0);
  t.reset(500000);
  t.published(1, "a", 500000);
  t.tick(Topics::FULL_MS + 1);                 // 10 min from boot, but only 100 s from the reset
  TEST_ASSERT_FALSE(t.due(1, "a", false, Topics::FULL_MS + 1));
}

void test_topics_long_text_compared_by_prefix() {
  static Topics t; t.reset(0);
  t.published(2, "0123456789012345678901234567", 0);
  TEST_ASSERT_FALSE(t.due(2, "01234567890123456789012XXXX", true, 1));   // same first 23
  TEST_ASSERT_TRUE(t.due(2, "0123456789012345678901X", true, 1));
}

void test_topics_wrap() {
  static Topics t; t.reset(0xFFFFF000u);
  t.published(0, "1", 0xFFFFF000u);
  TEST_ASSERT_FALSE(t.due(0, "2", false, 0xFFFFF000u + 9999));
  TEST_ASSERT_TRUE(t.due(0, "2", false, 0xFFFFF000u + 10000));
}

// ---------------- resultJson ----------------

void test_result_json() {
  char b[200];
  size_t n = resultJson(b, sizeof b, "tank_set", "50", 2, false, true, "out of range 40..75");
  TEST_ASSERT_EQUAL_STRING(
      "{\"key\":\"tank_set\",\"value\":\"50\",\"ok\":false,\"refused\":true,\"message\":\"out of range 40..75\"}", b);
  TEST_ASSERT_EQUAL(strlen(b), n);
  resultJson(b, sizeof b, "power", "ON", 2, true, false, nullptr);
  TEST_ASSERT_EQUAL_STRING("{\"key\":\"power\",\"value\":\"ON\",\"ok\":true,\"refused\":false,\"message\":\"\"}", b);
}

void test_result_json_escapes_and_not_terminated_value() {
  char b[200];
  const char v[] = {'a', '"', '\\', '\n', (char)0xC2, 'Z'};    // 'Z' is past len
  resultJson(b, sizeof b, "k\"", v, 5, false, true, "m");
  TEST_ASSERT_EQUAL_STRING("{\"key\":\"k\\\"\",\"value\":\"a\\\"\\\\??\",\"ok\":false,\"refused\":true,\"message\":\"m\"}", b);
}

void test_result_json_too_small() {
  char b[30];
  TEST_ASSERT_EQUAL(0, resultJson(b, sizeof b, "tank_set", "50", 2, false, true, "out of range"));
  TEST_ASSERT_EQUAL_STRING("", b);
}

// ---------------- state topics ----------------

void test_state_keys_follow_spec() {
  const char *expect[] = {"power", "mode", "quiet", "heater", "sync", "error", "last_error", "last_change",
                          "defrost", "sync_state", "outdoor_temp", "flow_temp", "return_temp", "tank_temp",
                          "compressor_hz", "pump_speed", "heat_power_w", "cool_power_w", "tank_power_w"};
  TEST_ASSERT_EQUAL(sizeof expect / sizeof expect[0], ST_FIRST_SETTING);
  for (size_t i = 0; i < ST_FIRST_SETTING; i++) TEST_ASSERT_EQUAL_STRING(expect[i], stateKey(i));
  TEST_ASSERT_EQUAL_STRING("last_change", stateKey(ST_LAST_CHANGE));
  TEST_ASSERT_NULL(stateKey(ST_FIRST_SETTING));
  TEST_ASSERT_NULL(stateKey(1000));
}

void test_state_immediate_set() {
  const uint8_t now[] = {ST_POWER, ST_MODE, ST_QUIET, ST_HEATER, ST_SYNC, ST_ERROR, ST_LAST_ERROR, ST_LAST_CHANGE};
  size_t found = 0;
  for (size_t i = 0; i < Topics::N; i++) {
    bool want = false;
    for (uint8_t k : now) want = want || k == i;
    TEST_ASSERT_EQUAL_MESSAGE(want, stateImmediate(i), stateKey(i) ? stateKey(i) : "setting");
    found += want;
  }
  TEST_ASSERT_EQUAL(8, found);
  TEST_ASSERT_FALSE(stateImmediate(ST_DEFROST));
  TEST_ASSERT_FALSE(stateImmediate(ST_SYNC_STATE));
  TEST_ASSERT_FALSE(stateImmediate(ST_FIRST_SETTING));   // settings wait the 10 s
}

void test_state_count_fits_table() {
  TEST_ASSERT_EQUAL(ST_FIRST_SETTING, stateCount(0));
  TEST_ASSERT_EQUAL(ST_FIRST_SETTING + 9, stateCount(9));
  TEST_ASSERT_EQUAL(ST_FIRST_SETTING + 12, stateCount(12));   // Snapshot's maximum still fits
  TEST_ASSERT_TRUE(ST_FIRST_SETTING + 12 <= Topics::N);
  TEST_ASSERT_EQUAL(Topics::N, stateCount(100));
}

void test_mode_known() {
  TEST_ASSERT_TRUE(modeKnown("heat+tank"));
  TEST_ASSERT_FALSE(modeKnown("unknown"));
  TEST_ASSERT_FALSE(modeKnown(""));
  TEST_ASSERT_FALSE(modeKnown(nullptr));
  TEST_ASSERT_FALSE(modeKnown("heat+cool"));      // not an option of the HA select
  TEST_ASSERT_FALSE(modeKnown("heat+tank+cool+"));
  for (size_t i = 0; i < MqttFormat::MODE_COUNT; i++) TEST_ASSERT_TRUE(modeKnown(MqttFormat::MODES[i]));
}

void test_error_text() {
  char b[24];
  TEST_ASSERT_FALSE(errorText(-1, "H76", b, sizeof b));
  TEST_ASSERT_TRUE(errorText(0, nullptr, b, sizeof b)); TEST_ASSERT_EQUAL_STRING("none", b);
  TEST_ASSERT_TRUE(errorText(156, "H76", b, sizeof b)); TEST_ASSERT_EQUAL_STRING("H76", b);
  TEST_ASSERT_TRUE(errorText(201, nullptr, b, sizeof b)); TEST_ASSERT_EQUAL_STRING("raw 201", b);
}

void test_last_change_fingerprint_and_payload() {
  char b[Topics::TEXT];
  lastChangeFingerprint(false, 0, 0, 0, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("none", b);
  lastChangeFingerprint(true, 12, 3, 1, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("12/3/1", b);
  lastChangeFingerprint(true, 4294967295u, 65535, 2, b, sizeof b);   // the worst case fits the table text
  TEST_ASSERT_EQUAL_STRING("4294967295/65535/2", b);
  TEST_ASSERT_EQUAL_STRING("{}", lastChangePayload(nullptr));
  TEST_ASSERT_EQUAL_STRING("{}", lastChangePayload(""));
  TEST_ASSERT_EQUAL_STRING("{\"seq\":1}", lastChangePayload("{\"seq\":1}"));
}

// ---------------- heap gate ----------------

void test_may_publish() {
  TEST_ASSERT_FALSE(mayPublish(HEAP_FLOOR - 1, 10, false));
  TEST_ASSERT_TRUE(mayPublish(HEAP_FLOOR, 10, false));
  TEST_ASSERT_FALSE(mayPublish(HEAP_FLOOR + 1199, 600, true));
  TEST_ASSERT_TRUE(mayPublish(HEAP_FLOOR + 1200, 600, true));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_backoff_due_at_once_after_reset);
  RUN_TEST(test_backoff_doubles_to_cap);
  RUN_TEST(test_backoff_jitter_bounds);
  RUN_TEST(test_backoff_reset_restarts_at_5s);
  RUN_TEST(test_backoff_millis_wrap);
  RUN_TEST(test_link_connects_when_allowed);
  RUN_TEST(test_link_connect_timeout_aborts_and_waits);
  RUN_TEST(test_link_refused_connect_doubles);
  RUN_TEST(test_link_short_connection_keeps_doubling);
  RUN_TEST(test_link_stable_connection_drop_waits_5s);
  RUN_TEST(test_link_wifi_lost_aborts);
  RUN_TEST(test_link_reset_retries_now);
  RUN_TEST(test_ring_fifo_and_full);
  RUN_TEST(test_ring_index_wraps);
  RUN_TEST(test_ring_long_payload_keeps_full_len);
  RUN_TEST(test_ring_chunks_assembled);
  RUN_TEST(test_ring_chunks_of_dropped_message_ignored);
  RUN_TEST(test_ring_topic_cut_and_terminated);
  RUN_TEST(test_topics_all_due_after_reset);
  RUN_TEST(test_topics_unchanged_not_due);
  RUN_TEST(test_topics_10s_gap_for_normal);
  RUN_TEST(test_topics_immediate);
  RUN_TEST(test_topics_full_republish);
  RUN_TEST(test_topics_reset_restarts_period);
  RUN_TEST(test_topics_long_text_compared_by_prefix);
  RUN_TEST(test_topics_wrap);
  RUN_TEST(test_result_json);
  RUN_TEST(test_result_json_escapes_and_not_terminated_value);
  RUN_TEST(test_result_json_too_small);
  RUN_TEST(test_state_keys_follow_spec);
  RUN_TEST(test_state_immediate_set);
  RUN_TEST(test_state_count_fits_table);
  RUN_TEST(test_mode_known);
  RUN_TEST(test_error_text);
  RUN_TEST(test_last_change_fingerprint_and_payload);
  RUN_TEST(test_may_publish);
  return UNITY_END();
}
