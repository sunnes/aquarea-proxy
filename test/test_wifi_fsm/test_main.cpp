#include <unity.h>
#include "wifi_fsm.h"

using namespace WifiFsm;

void setUp() {}
void tearDown() {}

static In mk(uint32_t now, bool conn = false, uint8_t ch = 0) {
  In i = {}; i.nowMs = now; i.connected = conn; i.channel = ch; return i;
}
static In scan(uint32_t now, bool found, uint8_t ch) {
  In i = mk(now); i.scanDone = true; i.scanFound = found; i.scanChannel = ch; return i;
}
static void toAp(Fsm &f, uint32_t t0, uint8_t saved, bool bssid, uint8_t *acts = nullptr) {
  boot(f, t0, saved, bssid);
  uint8_t a = step(f, mk(t0 + TRY_MS));
  if (acts) *acts = a;
  TEST_ASSERT_EQUAL(AP, f.mode);
}

void test_boot_connects() {
  Fsm f; TEST_ASSERT_EQUAL(CONNECT_ANY, boot(f, 0, 0, false));
  TEST_ASSERT_EQUAL(CONNECTED_NOW, step(f, mk(10000, true, 6)));
  TEST_ASSERT_EQUAL(CONNECTED, f.mode);
}

void test_boot_fallback_after_60s() {
  Fsm f; boot(f, 0, 6, false);
  TEST_ASSERT_EQUAL(0, step(f, mk(59999)));
  TEST_ASSERT_EQUAL(OPEN_AP, step(f, mk(60000)));
  TEST_ASSERT_EQUAL(6, apChannel(f));
  Fsm g; boot(g, 0, 0, false);
  TEST_ASSERT_EQUAL(OPEN_AP, step(g, mk(60000)));
  TEST_ASSERT_EQUAL(1, apChannel(g));
}

void test_boot_fallback_pins_when_known() {
  Fsm f; boot(f, 0, 6, true);
  TEST_ASSERT_EQUAL(OPEN_AP | CONNECT_PINNED, step(f, mk(60000)));
  Fsm g; boot(g, 0, 6, false);
  TEST_ASSERT_EQUAL(OPEN_AP, step(g, mk(60000)));
  Fsm h; boot(h, 0, 0, true);  // BSSID without channel is not enough
  TEST_ASSERT_EQUAL(OPEN_AP, step(h, mk(60000)));
}

void test_lost_never_opens_ap() {
  Fsm f; boot(f, 0, 6, true);
  step(f, mk(1000, true, 6));
  TEST_ASSERT_EQUAL(0, step(f, mk(2000, false)));
  TEST_ASSERT_EQUAL(LOST, f.mode);
  int resets = 0;
  for (uint32_t t = 2000; t <= 2000 + 7200000u; t += 1000) {
    uint8_t a = step(f, mk(t, false));
    TEST_ASSERT_FALSE(a & OPEN_AP);
    if (a & RESET_WIFI) {
      resets++;
      TEST_ASSERT_EQUAL(RESET_WIFI | CONNECT_ANY, a);
      TEST_ASSERT_EQUAL(2000 + resets * RESET_MS, t);
    }
  }
  TEST_ASSERT_EQUAL(4, resets);
  TEST_ASSERT_EQUAL(LOST, f.mode);
}

void test_lost_recovers() {
  Fsm f; boot(f, 0, 6, true);
  step(f, mk(1000, true, 6));
  step(f, mk(2000, false));
  TEST_ASSERT_EQUAL(0, step(f, mk(2000 + 900000, false)));
  TEST_ASSERT_EQUAL(CONNECTED_NOW, step(f, mk(2000 + 900001, true, 6)));
  TEST_ASSERT_EQUAL(CONNECTED, f.mode);
}

void test_ap_closes_on_connect() {
  Fsm f; toAp(f, 0, 6, false);
  TEST_ASSERT_EQUAL(CLOSE_AP | CONNECTED_NOW, step(f, mk(70000, true, 6)));
  TEST_ASSERT_EQUAL(CONNECTED, f.mode);
}

void test_ap_scans_every_5_min() {
  Fsm f; toAp(f, 0, 6, false);
  uint32_t ap = 60000;
  TEST_ASSERT_EQUAL(0, step(f, mk(ap + SCAN_MS - 1)));
  TEST_ASSERT_EQUAL(SCAN, step(f, mk(ap + SCAN_MS)));
  TEST_ASSERT_EQUAL(0, step(f, mk(ap + SCAN_MS + 1000)));
  TEST_ASSERT_EQUAL(0, step(f, mk(ap + 2 * SCAN_MS - 1)));
  TEST_ASSERT_EQUAL(SCAN, step(f, mk(ap + 2 * SCAN_MS)));
}

void test_ap_moves_on_channel_change() {
  Fsm f; toAp(f, 0, 6, true);
  TEST_ASSERT_EQUAL(0, step(f, scan(65000, true, 6)));  // same channel, pinned: nothing
  TEST_ASSERT_EQUAL(0, step(f, scan(65001, false, 0))); // not found: nothing
  TEST_ASSERT_EQUAL(CLOSE_AP | CONNECT_ANY, step(f, scan(66000, true, 11)));
  TEST_ASSERT_EQUAL(TRYING, f.mode);
  TEST_ASSERT_EQUAL(0, step(f, mk(66000 + 59999)));
  TEST_ASSERT_EQUAL(OPEN_AP | CONNECT_PINNED, step(f, mk(66000 + 60000)));
  TEST_ASSERT_EQUAL(11, apChannel(f));
}

void test_ap_same_channel_unpinned_connects() {
  Fsm f; toAp(f, 0, 0, false);  // AP on channel 1, no BSSID known
  TEST_ASSERT_EQUAL(CLOSE_AP | CONNECT_ANY, step(f, scan(100000, true, 1)));
  TEST_ASSERT_EQUAL(TRYING, f.mode);
  TEST_ASSERT_EQUAL(0, step(f, mk(100000 + 59999)));
  TEST_ASSERT_EQUAL(OPEN_AP, step(f, mk(100000 + 60000)));
}

void test_ap_scan_step_has_no_pinned() {
  Fsm f; toAp(f, 0, 6, true);
  uint32_t ap = 60000;
  step(f, mk(ap + PIN_RETRY_MS));
  TEST_ASSERT_EQUAL(SCAN, step(f, mk(ap + SCAN_MS)));       // pinned retry is due too, but not with SCAN
  TEST_ASSERT_EQUAL(CONNECT_PINNED, step(f, mk(ap + SCAN_MS + 1)));
}

void test_network_changed_from_ap() {
  Fsm f; toAp(f, 0, 6, true);
  TEST_ASSERT_EQUAL(CLOSE_AP | CONNECT_ANY, networkChanged(f, 100000));
  TEST_ASSERT_EQUAL(TRYING, f.mode);
  TEST_ASSERT_EQUAL(CONNECT_ANY, networkChanged(f, 100500));  // not in AP: no CLOSE_AP
  TEST_ASSERT_EQUAL(0, step(f, mk(100500 + 59999)));
  TEST_ASSERT_EQUAL(OPEN_AP, step(f, mk(100500 + 60000)));
}

void test_wrap() {
  Fsm f; boot(f, 0xFFFF0000u, 0, false);
  TEST_ASSERT_EQUAL(0, step(f, mk(0xFFFF0000u + 59999)));
  TEST_ASSERT_EQUAL(OPEN_AP, step(f, mk(0xFFFF0000u + 60000)));  // wraps past 0
}

void test_ap_pinned_retry_every_20s() {
  Fsm f; uint8_t a; toAp(f, 0, 6, true, &a);
  TEST_ASSERT_EQUAL(OPEN_AP | CONNECT_PINNED, a);
  uint32_t ap = 60000;
  TEST_ASSERT_EQUAL(0, step(f, mk(ap + PIN_RETRY_MS - 1)));
  TEST_ASSERT_EQUAL(CONNECT_PINNED, step(f, mk(ap + PIN_RETRY_MS)));
  TEST_ASSERT_EQUAL(0, step(f, mk(ap + 2 * PIN_RETRY_MS - 1)));
  TEST_ASSERT_EQUAL(CONNECT_PINNED, step(f, mk(ap + 2 * PIN_RETRY_MS)));
  // no known BSSID: never pinned
  Fsm g; toAp(g, 0, 6, false);
  for (uint32_t t = ap; t < ap + 120000; t += 1000)
    TEST_ASSERT_FALSE(step(g, mk(t)) & CONNECT_PINNED);
}

void test_connected_updates_channel() {
  Fsm f; boot(f, 0, 6, false);
  step(f, mk(5000, true, 11));
  TEST_ASSERT_EQUAL(11, f.channel);
  TEST_ASSERT_TRUE(f.pinnedOk);
  // reboot-like: AP opens on the channel learned at connect
  Fsm k; boot(k, 0, 6, false);
  step(k, mk(1000, true, 11));
  networkChanged(k, 2000);  // user re-saves Wi-Fi; channel stays as last known
  TEST_ASSERT_EQUAL(11, apChannel(k));
  TEST_ASSERT_EQUAL(OPEN_AP, step(k, mk(2000 + TRY_MS)));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_boot_connects);
  RUN_TEST(test_boot_fallback_after_60s);
  RUN_TEST(test_boot_fallback_pins_when_known);
  RUN_TEST(test_lost_never_opens_ap);
  RUN_TEST(test_lost_recovers);
  RUN_TEST(test_ap_closes_on_connect);
  RUN_TEST(test_ap_scans_every_5_min);
  RUN_TEST(test_ap_moves_on_channel_change);
  RUN_TEST(test_ap_same_channel_unpinned_connects);
  RUN_TEST(test_ap_scan_step_has_no_pinned);
  RUN_TEST(test_network_changed_from_ap);
  RUN_TEST(test_wrap);
  RUN_TEST(test_ap_pinned_retry_every_20s);
  RUN_TEST(test_connected_updates_channel);
  return UNITY_END();
}
