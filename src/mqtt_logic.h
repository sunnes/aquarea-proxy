#pragma once
// Decision logic of the MQTT client (mqtt.cpp), kept free of Arduino headers so it is unit-tested on
// the host: reconnect timing, the callback -> loop command queue, the per-topic "due" rule, the
// aquarea/result JSON and the heap gate. All times are millis() values; every comparison is a
// wrap-safe unsigned subtraction.
#include <stddef.h>
#include <stdint.h>

namespace MqttLogic {

// ---- Reconnect wait: 5 s doubling to 5 min, each wait +-20 % from the caller's random number ----
class Backoff {
 public:
  static const uint32_t MIN_MS = 5000, MAX_MS = 300000;
  Backoff() { reset(0); }
  void reset(uint32_t now);                     // next wait back to 5 s; an attempt is due at once
  void failed(uint32_t now, uint32_t rnd);      // wait the current delay +-20 %, then double it
  bool due(uint32_t now) const { return now - from_ >= wait_; }
  uint32_t nextDelayMs() const { return delay_; }   // the wait after the next failure (without jitter)
  uint32_t waitMs() const { return wait_; }         // the wait now running (with jitter)
 private:
  uint32_t from_, wait_, delay_;
};

// ---- Connection state; the ESP side turns the actions into AsyncMqttClient calls ----
// A connection that lasted STABLE_MS or more resets the wait to 5 s when it drops (so a broker
// restart is retried after 5 s); a shorter one keeps doubling (a broker that accepts and drops at
// once is not hammered). An attempt not connected within CONNECT_TIMEOUT_MS is aborted (a broker
// that accepts TCP but never answers CONNECT).
class Link {
 public:
  static const uint32_t CONNECT_TIMEOUT_MS = 10000, STABLE_MS = 60000;
  enum State : uint8_t { IDLE, CONNECTING, CONNECTED };
  enum Action : uint8_t { NONE, CONNECT, ABORT };

  void reset(uint32_t now) { state_ = IDLE; backoff_.reset(now); }   // Wi-Fi up, settings changed
  // canConnect: Wi-Fi up and MQTT configured. Call every loop pass.
  Action poll(uint32_t now, bool canConnect, uint32_t rnd);
  void connected(uint32_t now);                     // the library's onConnect (CONNACK accepted)
  void disconnected(uint32_t now, uint32_t rnd);    // the library's onDisconnect; ignored when IDLE
  State state() const { return state_; }
  const Backoff &backoff() const { return backoff_; }
 private:
  State state_ = IDLE;
  uint32_t since_ = 0;   // attempt start (CONNECTING) or connect time (CONNECTED)
  Backoff backoff_;
};

// ---- Command queue: filled from the TCP callback, emptied by poll() in loop() ----
// One producer (the callback), one consumer (loop): the producer writes only head_ and the slot at
// head_, the consumer only tail_; each index is written after its slot, so no lock is needed. A
// message split over several callbacks (index > 0) is assembled in the slot at head_ and becomes
// visible when complete. The payload keeps at most PAYLOAD bytes; len stays the full length (the
// parser rejects 64+ bytes before reading them). A topic longer than TOPIC-1 is cut (it can then
// never match a command topic, which are all far shorter).
struct Msg {
  static const size_t TOPIC = 32, PAYLOAD = 64;   // the longest command topic is 28
  char topic[TOPIC];
  uint8_t payload[PAYLOAD];
  size_t len;
  bool retained;
};

class Ring {
 public:
  static const uint8_t SIZE = 4;
  enum Put : uint8_t { PUT_DONE, PUT_PART, PUT_BUSY, PUT_DROPPED };
  // PUT_DONE: queued; PUT_PART: waiting for more chunks; PUT_BUSY: the queue was full, the message
  // is dropped (reported once, on its first chunk); PUT_DROPPED: a later chunk of a dropped or
  // unexpected message, ignored.
  Put put(const char *topic, const uint8_t *data, size_t len, size_t index, size_t total, bool retained);
  bool take(Msg &out);              // consumer: false when empty
  uint8_t size() const { return (uint8_t)(head_ - tail_); }
  void clear() { head_ = tail_ = 0; partial_ = false; }   // consumer side, only while no callback can run
 private:
  Msg slot_[SIZE];
  volatile uint8_t head_ = 0, tail_ = 0;   // free-running; slot = index % SIZE
  bool partial_ = false;                   // producer: assembling the slot at head_
  bool dropping_ = false;                  // producer: the rest of a dropped message follows
  size_t total_ = 0;
};

// ---- Per-topic publishing rule (spec "Topics") ----
// A topic is due when it was never published (or a full republish was asked for), or when its text
// differs from the last published one and it is immediate or its last publish is MIN_GAP_MS old.
// Unknown values are not offered at all by the caller. Texts are compared on the first TEXT-1
// characters (the caller passes a short fingerprint for long payloads such as last_change).
class Topics {
 public:
  static const size_t N = 32, TEXT = 24;
  static const uint32_t MIN_GAP_MS = 10000, FULL_MS = 600000;
  void reset(uint32_t now);         // all topics due (after a (re)connect); the 10 min period restarts
  void tick(uint32_t now);          // full republish every FULL_MS
  bool due(size_t i, const char *text, bool immediate, uint32_t now) const;
  void published(size_t i, const char *text, uint32_t now);
 private:
  struct Slot { char text[TEXT]; uint32_t at; bool done; };
  Slot s_[N];
  uint32_t full_ = 0;
};

// ---- State topics: aquarea/state/<key>, slot i of the Topics table ----
// The fixed topics come first, in this order; the Control settings follow from ST_FIRST_SETTING.
enum StateIndex : uint8_t {
  ST_POWER, ST_MODE, ST_QUIET, ST_HEATER, ST_SYNC, ST_ERROR, ST_LAST_ERROR, ST_LAST_CHANGE,   // immediate
  ST_DEFROST, ST_SYNC_STATE, ST_OUTDOOR_TEMP, ST_FLOW_TEMP, ST_RETURN_TEMP, ST_TANK_TEMP, ST_COMPRESSOR_HZ,
  ST_PUMP_SPEED, ST_HEAT_POWER_W, ST_COOL_POWER_W, ST_TANK_POWER_W,
  ST_FIRST_SETTING
};
const char *stateKey(size_t i);              // a fixed topic's key; nullptr for a setting slot or out of range
// Power, mode, the switches (quiet, heater, sync), the errors and last_change go out at once (spec).
bool stateImmediate(size_t i);
size_t stateCount(size_t nSettings);         // slots in use: the fixed ones + the settings, at most Topics::N
bool modeKnown(const char *mode);            // one of the 7 MODES; Registers::mode gives "unknown", or an odd combination such as "heat+cool", otherwise
// error / last_error: false (not published) for raw < 0 (unknown); "none" for 0; the code (from
// Errors::rawToCode, may be null) or "raw <n>" when the code is not known.
bool errorText(int raw, const char *code, char *out, size_t n);
// last_change: its JSON carries an age that changes every second, so the table compares this
// fingerprint instead ("<seq>/<count>/<result>", "none" before the first change).
void lastChangeFingerprint(bool have, uint32_t seq, uint16_t count, uint8_t result, char *out, size_t n);
// The payload: the entry's JSON, or "{}" when there is none (or it did not fit) - never empty, so
// Home Assistant's value_template always gets a JSON document.
const char *lastChangePayload(const char *json);

// ---- aquarea/result ----
// {"key":"tank_set","value":"50","ok":false,"refused":true,"message":"..."}; value is len raw bytes
// (not NUL-terminated). Strings are JSON-escaped; control characters and bytes >= 0x80 become '?'
// so the document is always valid. Returns the length, or 0 (buf emptied) if it does not fit.
size_t resultJson(char *buf, size_t n, const char *key, const char *value, size_t len, bool ok, bool refused,
                  const char *message);

// ---- Heap gate: the library queues every publish on the heap and never refuses while connected
// (until 4 KB), so a broker that stops reading would fill the heap. Publish only above a floor;
// discovery (long, retained, many at once) also keeps twice its own size free above it.
const uint32_t HEAP_FLOOR = 8192;
bool mayPublish(uint32_t freeHeap, size_t len, bool discovery);

}  // namespace MqttLogic
