#include "loop_stat.h"

namespace LoopStat {

// One rolling maximum: the current and the previous WINDOW_MS window.
struct Window { bool started; uint32_t curStart, cur, prev; };

static Window whole;   // the whole loop pass
static Window sections[SECTIONS];

static void roll(Window &w, uint32_t now) {
  if (!w.started) { w.started = true; w.curStart = now; w.cur = w.prev = 0; return; }
  uint32_t el = now - w.curStart;               // unsigned: survives the millis() wrap
  if (el > 0x80000000u) return;                 // "negative": a time before the window start (a pass
                                                // that began before a read rolled it): still inside
  if (el >= 2 * WINDOW_MS) { w.cur = w.prev = 0; w.curStart = now; }
  else if (el >= WINDOW_MS) { w.prev = w.cur; w.cur = 0; w.curStart += WINDOW_MS; }
}

static void addTo(Window &w, uint32_t ms, uint32_t now) {
  roll(w, now);
  if (ms > w.cur) w.cur = ms;
}

static uint32_t maxOf(Window &w, uint32_t now) {
  if (!w.started) return 0;
  roll(w, now);
  return w.cur > w.prev ? w.cur : w.prev;
}

static const char *const NAMES[SECTIONS] = {
  "ota", "http", "bus", "wifi", "setup", "telnet", "persist", "settings", "resync", "mqtt",
};

const char *sectionName(int s) { return s >= 0 && s < SECTIONS ? NAMES[s] : ""; }

void reset() {
  whole = Window{};
  for (Window &w : sections) w = Window{};
}

void add(uint32_t passMs, uint32_t nowMs) { addTo(whole, passMs, nowMs); }
uint32_t maxMs(uint32_t nowMs) { return maxOf(whole, nowMs); }

void addSection(int s, uint32_t ms, uint32_t nowMs) {
  if (s >= 0 && s < SECTIONS) addTo(sections[s], ms, nowMs);
}

uint32_t sectionMaxMs(int s, uint32_t nowMs) {
  return s >= 0 && s < SECTIONS ? maxOf(sections[s], nowMs) : 0;
}

}  // namespace LoopStat
