#include "changes.h"
#include <stdio.h>
#include <string.h>

namespace Changes {

static Entry ring[SIZE];
static size_t held = 0;        // entries held
static size_t head = 0;        // next slot to write
static uint32_t nextSeq = 1;

void reset() { held = 0; head = 0; nextSeq = 1; }

static void copy(char *dst, size_t n, const char *src) {
  if (!src) src = "";
  strncpy(dst, src, n - 1);
  dst[n - 1] = 0;
}

size_t count() { return held; }

const Entry *at(size_t i) {
  if (i >= held) return nullptr;
  return &ring[(head + SIZE - held + i) % SIZE];
}

const Entry *newest() { return held ? at(held - 1) : nullptr; }

void add(const char *source, const char *key, const char *oldText, const char *newText, Result r, uint32_t nowMs) {
  Entry e = {};
  copy(e.source, sizeof(e.source), source);
  copy(e.key, sizeof(e.key), key);
  copy(e.oldText, sizeof(e.oldText), oldText);
  copy(e.newText, sizeof(e.newText), newText);
  e.result = r;

  for (size_t i = held; i-- > 0;) {                       // newest first
    Entry &o = ring[(head + SIZE - held + i) % SIZE];
    if (strcmp(o.source, e.source) || strcmp(o.key, e.key)) continue;
    if (o.result == r && !strcmp(o.newText, e.newText) && (uint32_t)(nowMs - o.lastMs) <= FOLD_MS) {
      if (o.count < UINT16_MAX) o.count++;       // saturate, never wrap to 0
      o.lastMs = nowMs;
      return;
    }
    break;                                                // newest of this source+key differs: new entry
  }
  e.seq = nextSeq++;
  e.firstMs = e.lastMs = nowMs;
  e.count = 1;
  ring[head] = e;
  head = (head + 1) % SIZE;
  if (held < SIZE) held++;
}

static bool full;   // set when toJson ran out of room

static size_t put(char *buf, size_t n, size_t pos, const char *s, bool escape) {
  for (; *s; s++) {
    unsigned char c = (unsigned char)*s;
    char tmp[8]; size_t l;
    if (escape && (c == '"' || c == '\\')) { tmp[0] = '\\'; tmp[1] = (char)c; l = 2; }
    else if (escape && c < 0x20) l = snprintf(tmp, sizeof(tmp), "\\u%04x", c);
    else { tmp[0] = (char)c; l = 1; }
    if (pos + l >= n) { full = true; return pos; }
    memcpy(buf + pos, tmp, l); pos += l;
  }
  return pos;
}

void toJson(const Entry &e, uint32_t nowMs, char *buf, size_t n) {
  if (!n) return;
  full = false;
  char num[48];
  size_t pos = 0;
  snprintf(num, sizeof(num), "{\"seq\":%lu,\"age_s\":%lu,\"source\":\"", (unsigned long)e.seq,
           (unsigned long)((uint32_t)(nowMs - e.lastMs) / 1000));
  pos = put(buf, n, pos, num, false);
  pos = put(buf, n, pos, e.source, true);
  pos = put(buf, n, pos, "\",\"key\":\"", false); pos = put(buf, n, pos, e.key, true);
  pos = put(buf, n, pos, "\",\"old\":\"", false); pos = put(buf, n, pos, e.oldText, true);
  pos = put(buf, n, pos, "\",\"new\":\"", false); pos = put(buf, n, pos, e.newText, true);
  pos = put(buf, n, pos, "\",\"result\":\"", false);
  pos = put(buf, n, pos, e.result == OK ? "ok" : e.result == REFUSED ? "refused" : "failed", false);
  snprintf(num, sizeof(num), "\",\"count\":%u}", (unsigned)e.count);
  pos = put(buf, n, pos, num, false);
  buf[full ? 0 : pos] = 0;
}

}  // namespace Changes
