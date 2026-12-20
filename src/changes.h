#pragma once
#include <stddef.h>
#include <stdint.h>

// RAM log of the last settings changes with their source (panel, mqtt, resync, http).
// Pure: no Arduino headers. Repeats of the same change fold into one entry with a count.
namespace Changes {

const size_t SIZE = 16;
const uint32_t FOLD_MS = 5UL * 60 * 1000;

enum Result : uint8_t { OK, REFUSED, FAILED };

struct Entry {
  uint32_t seq;
  uint32_t firstMs, lastMs;
  uint16_t count;
  char source[24];            // "panel", "mqtt", "resync", "http" or "http/<by>"
  char key[20];
  char oldText[32], newText[32];
  Result result;
};

// Texts longer than the fields are truncated. A repeat folds into the NEWEST entry with the same
// source and key, but only if that entry has the same new text and result and its lastMs is at
// most FOLD_MS ago (exactly FOLD_MS folds): count and lastMs rise, seq stays. So A, B, A makes
// three entries. A panel write the heat pump answered differently is logged as FAILED with old =
// what the panel asked for and new = what the heat pump answered.
void add(const char *source, const char *key, const char *oldText, const char *newText, Result r, uint32_t nowMs);
size_t count();                 // entries held, <= SIZE
const Entry *at(size_t i);      // 0 = oldest, nullptr past the end
const Entry *newest();          // nullptr when empty
void reset();                   // empty the log, seq restarts at 1 (tests)

// {"seq":12,"age_s":30,"source":"mqtt","key":"tank_set","old":"45","new":"50","result":"ok","count":1}
// Always NUL-terminated. Whole entry or "" (never a cut document) if buf is too small; the worst
// case with every character escaped is about 730 bytes (size the buffer >= 768), a normal entry about 150.
void toJson(const Entry &e, uint32_t nowMs, char *buf, size_t n);

}  // namespace Changes
