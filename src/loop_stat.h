// Longest main loop pass over the current and the previous 60 s window (pure logic, no Arduino
// headers). Two buckets rolled by time; millis() wrap-safe (unsigned subtraction).
// The same is kept per loop section (Ota::handle, server.handleClient, ...), so a slow pass can be
// traced to the part of the loop that took the time.
#pragma once
#include <stdint.h>

namespace LoopStat {
const uint32_t WINDOW_MS = 60000;

// Sections of main.cpp's loop(), in call order. SECTIONS is the count.
enum Section { OTA, HTTP, BUS, WIFI, SETUP, TELNET, PERSIST, SETTINGS, RESYNC, MQTT, SECTIONS };
const char *sectionName(int s);    // the metric label: "ota", "http", "bus", ... ("" if out of range)

void reset();                      // clears the whole pass and every section
void add(uint32_t passMs, uint32_t nowMs);
uint32_t maxMs(uint32_t nowMs);    // reading does not reset anything

void addSection(int s, uint32_t ms, uint32_t nowMs);   // out-of-range s is ignored
uint32_t sectionMaxMs(int s, uint32_t nowMs);          // 0 if out of range
}
