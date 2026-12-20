#include "mqtt_logic.h"
#include "mqtt_format.h"
#include <stdio.h>
#include <string.h>

namespace MqttLogic {

// ---- Backoff ----

void Backoff::reset(uint32_t now) {
  from_ = now;
  wait_ = 0;
  delay_ = MIN_MS;
}

void Backoff::failed(uint32_t now, uint32_t rnd) {
  from_ = now;
  wait_ = delay_ / 100 * (80 + rnd % 41);   // 80..120 %; delay_ is a multiple of 100
  delay_ = delay_ >= MAX_MS / 2 ? MAX_MS : delay_ * 2;
}

// ---- Link ----

Link::Action Link::poll(uint32_t now, bool canConnect, uint32_t rnd) {
  (void)rnd;
  if (!canConnect) {
    if (state_ == IDLE) return NONE;
    state_ = IDLE;               // the backoff is left alone: reset() follows when Wi-Fi is back
    return ABORT;
  }
  switch (state_) {
    case IDLE:
      if (!backoff_.due(now)) return NONE;
      state_ = CONNECTING;
      since_ = now;
      return CONNECT;
    case CONNECTING:
      if (now - since_ < CONNECT_TIMEOUT_MS) return NONE;
      state_ = IDLE;
      backoff_.failed(now, rnd);
      return ABORT;
    default:
      return NONE;
  }
}

void Link::connected(uint32_t now) {
  if (state_ != CONNECTING) return;
  state_ = CONNECTED;
  since_ = now;
}

void Link::disconnected(uint32_t now, uint32_t rnd) {
  if (state_ == IDLE) return;                 // our own abort, already handled
  if (state_ == CONNECTED && now - since_ >= STABLE_MS) backoff_.reset(now);
  backoff_.failed(now, rnd);
  state_ = IDLE;
}

// ---- Ring ----

static inline void fence() { __atomic_signal_fence(__ATOMIC_SEQ_CST); }

Ring::Put Ring::put(const char *topic, const uint8_t *data, size_t len, size_t index, size_t total, bool retained) {
  if (index == 0) {
    partial_ = false;          // a new message; an unfinished one before it is abandoned
    dropping_ = false;
    if ((uint8_t)(head_ - tail_) >= SIZE) {
      dropping_ = len < total;
      return PUT_BUSY;
    }
    Msg &m = slot_[head_ % SIZE];
    size_t t = 0;
    for (; topic && topic[t] && t < Msg::TOPIC - 1; t++) m.topic[t] = topic[t];
    m.topic[t] = 0;
    m.len = total;
    m.retained = retained;
    total_ = total;
  } else if (!partial_) {
    if (dropping_ && index + len >= total) dropping_ = false;
    return PUT_DROPPED;
  }
  Msg &m = slot_[head_ % SIZE];
  for (size_t i = 0; i < len && index + i < Msg::PAYLOAD; i++) m.payload[index + i] = data[i];
  if (index + len < total_) {
    partial_ = true;
    return PUT_PART;
  }
  partial_ = false;
  fence();                     // the slot is complete before the consumer can see it
  head_ = head_ + 1;
  return PUT_DONE;
}

bool Ring::take(Msg &out) {
  if (head_ == tail_) return false;
  fence();
  memcpy(&out, &slot_[tail_ % SIZE], sizeof out);
  fence();                     // copied before the producer may reuse the slot
  tail_ = tail_ + 1;
  return true;
}

// ---- Topics ----

void Topics::reset(uint32_t now) {
  for (Slot &s : s_) { s.text[0] = 0; s.at = now; s.done = false; }
  full_ = now;
}

void Topics::tick(uint32_t now) {
  if (now - full_ < FULL_MS) return;
  full_ = now;
  for (Slot &s : s_) s.done = false;
}

bool Topics::due(size_t i, const char *text, bool immediate, uint32_t now) const {
  if (i >= N) return false;
  const Slot &s = s_[i];
  if (!s.done) return true;
  if (strncmp(s.text, text, TEXT - 1) == 0) return false;
  return immediate || now - s.at >= MIN_GAP_MS;
}

void Topics::published(size_t i, const char *text, uint32_t now) {
  if (i >= N) return;
  Slot &s = s_[i];
  strncpy(s.text, text, TEXT - 1);
  s.text[TEXT - 1] = 0;
  s.at = now;
  s.done = true;
}

// ---- State topics ----

static const char *const STATE_KEYS[ST_FIRST_SETTING] = {
  "power", "mode", "quiet", "heater", "sync", "error", "last_error", "last_change",
  "defrost", "sync_state", "outdoor_temp", "flow_temp", "return_temp", "tank_temp", "compressor_hz",
  "pump_speed", "heat_power_w", "cool_power_w", "tank_power_w",
};

const char *stateKey(size_t i) { return i < ST_FIRST_SETTING ? STATE_KEYS[i] : nullptr; }

bool stateImmediate(size_t i) { return i <= ST_LAST_CHANGE; }

size_t stateCount(size_t nSettings) {
  size_t n = ST_FIRST_SETTING + nSettings;
  return n > Topics::N ? Topics::N : n;
}

bool modeKnown(const char *mode) { return MqttFormat::isMode(mode); }

bool errorText(int raw, const char *code, char *out, size_t n) {
  if (raw < 0) return false;
  if (raw == 0) snprintf(out, n, "none");
  else if (code) snprintf(out, n, "%s", code);
  else snprintf(out, n, "raw %d", raw);
  return true;
}

void lastChangeFingerprint(bool have, uint32_t seq, uint16_t count, uint8_t result, char *out, size_t n) {
  if (have) snprintf(out, n, "%lu/%u/%u", (unsigned long)seq, (unsigned)count, (unsigned)result);
  else snprintf(out, n, "none");
}

const char *lastChangePayload(const char *json) { return json && json[0] ? json : "{}"; }

// ---- resultJson ----

namespace {
struct Out {
  char *buf; size_t n, len; bool ok;
  void ch(char c) {
    if (len + 1 >= n) { ok = false; return; }
    buf[len++] = c;
    buf[len] = 0;
  }
  void raw(const char *s) { while (*s && ok) ch(*s++); }
  void str(const char *s, size_t l) {
    ch('"');
    for (size_t i = 0; i < l && ok; i++) {
      unsigned char c = (unsigned char)s[i];
      if (c == '"' || c == '\\') { ch('\\'); ch((char)c); }
      else if (c < 0x20 || c >= 0x80) ch('?');
      else ch((char)c);
    }
    ch('"');
  }
};
}  // namespace

size_t resultJson(char *buf, size_t n, const char *key, const char *value, size_t len, bool ok, bool refused,
                  const char *message) {
  if (!n) return 0;
  buf[0] = 0;
  Out o{buf, n, 0, true};
  if (!key) key = "";
  if (!value) len = 0;
  if (!message) message = "";
  o.raw("{\"key\":"); o.str(key, strlen(key));
  o.raw(",\"value\":"); o.str(value, len);
  o.raw(ok ? ",\"ok\":true" : ",\"ok\":false");
  o.raw(refused ? ",\"refused\":true" : ",\"refused\":false");
  o.raw(",\"message\":"); o.str(message, strlen(message));
  o.raw("}");
  if (!o.ok) { buf[0] = 0; return 0; }
  return o.len;
}

bool mayPublish(uint32_t freeHeap, size_t len, bool discovery) {
  uint32_t need = HEAP_FLOOR + (discovery ? 2 * (uint32_t)len : 0);
  return freeHeap >= need;
}

}  // namespace MqttLogic
