#include "mqtt.h"
#include <AsyncMqttClient.h>
#include <string.h>
#include "changes.h"
#include "commands.h"
#include "config.h"
#include "control.h"
#include "errors.h"
#include "mqtt_format.h"
#include "mqtt_logic.h"
#include "settings.h"
#include "snapshot.h"
#include "telnet_log.h"
#include "wifi.h"

// Two contexts: the library's callbacks (TCP/lwIP context, between loop() passes and inside
// yield()) and poll() (loop). Callbacks only fill the command ring (single producer, mqtt_logic.h)
// and bump counters/flags that poll() reads; they never call Control, Commands or Registers, never
// publish and never log. Everything else happens in poll().
namespace Mqtt {

using MqttLogic::Link;

namespace {

AsyncMqttClient client;
Link link;
MqttLogic::Ring ring;
MqttLogic::Topics topics;

// Broker settings: the library keeps the pointers, so they live here and change only in apply().
char user[sizeof(SettingsBlock::mqttUser)];
char secret[sizeof(SettingsBlock::mqttPass)];
bool configured = false;

// Written by callbacks only.
volatile uint32_t evConnected = 0, evDisconnected = 0;
volatile uint8_t evReason = 0;
volatile bool haOnline = false;
volatile uint32_t busyCount = 0;
volatile bool busyPending = false;
char busyKey[24];

// poll() side.
uint32_t seenConnected = 0, seenDisconnected = 0;
uint32_t connections = 0;
uint32_t counts[CMD_RESULTS];
uint32_t droppedQueued = 0;     // commands still queued when the connection went: counted as busy
bool wifiUp = false;            // Wifi::onConnected seen; handled in poll()
bool needOnline = false, needSubscribe = false;
size_t discoveryNext = 0;       // entityCount() when done
uint32_t discoveryAt = 0, stateAt = 0, heapNoteAt = 0;

char buf[768];                  // discovery payload, last_change JSON, result JSON: one at a time

const char STATUS_TOPIC[] = "aquarea/status";
const char SET_PREFIX[] = "aquarea/set/";
const char HA_STATUS[] = "homeassistant/status";
const uint32_t DISCOVERY_GAP_MS = 25;    // between discovery batches
const size_t DISCOVERY_PER_PASS = 2;
const uint32_t STATE_EVERY_MS = 100;     // state topics are checked this often
const size_t STATES_PER_PASS = 6;

// Telnet lines; the format strings stay in flash (RAM is short on this board).
#define LOG(fmt, ...) noteP(PSTR(fmt), ##__VA_ARGS__)
void noteP(PGM_P fmt, ...) {
  char line[120];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf_P(line, sizeof line, fmt, ap);
  va_end(ap);
  TelnetLog::note(line);
}

// ---- callbacks (TCP context) ----

void cbConnect(bool) { evConnected = evConnected + 1; }

void cbDisconnect(AsyncMqttClientDisconnectReason r) {
  evReason = (uint8_t)r;
  evDisconnected = evDisconnected + 1;
}

void cbMessage(char *topic, char *payload, AsyncMqttClientMessageProperties props, size_t len, size_t index,
               size_t total) {
  if (strcmp(topic, HA_STATUS) == 0) {
    if (index == 0 && len == total && len == 6 && memcmp(payload, "online", 6) == 0) haOnline = true;
    return;
  }
  MqttLogic::Ring::Put p = ring.put(topic, (const uint8_t *)payload, len, index, total, props.retain);
  if (p == MqttLogic::Ring::PUT_BUSY) {
    busyCount = busyCount + 1;
    const char *k = strncmp(topic, SET_PREFIX, sizeof SET_PREFIX - 1) == 0 ? topic + sizeof SET_PREFIX - 1 : topic;
    strncpy(busyKey, k, sizeof busyKey - 1);
    busyKey[sizeof busyKey - 1] = 0;
    busyPending = true;
  }
}

void cbWifi() { wifiUp = true; }

// ---- helpers (loop) ----

const char *reasonText(uint8_t r) {
  static const char *const T[] = {"tcp closed", "bad protocol version", "client id rejected", "server unavailable",
                                  "malformed credentials", "not authorized", "not enough memory", "tls fingerprint"};
  return r < sizeof T / sizeof T[0] ? T[r] : "?";
}

void apply() {
  const SettingsBlock &s = Settings::get();
  strncpy(user, s.mqttUser, sizeof user - 1);
  user[sizeof user - 1] = 0;
  strncpy(secret, s.mqttPass, sizeof secret - 1);
  secret[sizeof secret - 1] = 0;
  IPAddress ip(s.mqttIp[0], s.mqttIp[1], s.mqttIp[2], s.mqttIp[3]);
  configured = s.mqttOn && (uint32_t)ip != 0 && s.mqttPort != 0;
  client.setServer(ip, s.mqttPort);
  client.setCredentials(user[0] ? user : nullptr, user[0] ? secret : nullptr);
}

// Drops whatever the library is doing (no-op when disconnected) and tries again at once.
void restart() {
  client.disconnect(true);
  link.reset(millis());
}

bool heapOk(size_t len, bool discovery) {
  uint32_t heap = ESP.getFreeHeap();
  if (MqttLogic::mayPublish(heap, len, discovery)) return true;
  if (!heapNoteAt || millis() - heapNoteAt >= 60000) {   // at most one line a minute
    heapNoteAt = millis() | 1;
    LOG("mqtt: publish held back, free heap %lu", (unsigned long)heap);
  }
  return false;
}

bool publish(const char *topic, bool retain, const char *payload, size_t len, bool discovery = false) {
  if (!client.connected() || !heapOk(len, discovery)) return false;
  return client.publish(topic, 0, retain, payload, len) != 0;
}

void sendResult(const char *key, const char *value, size_t len, bool ok, bool refused, const char *message) {
  size_t n = MqttLogic::resultJson(buf, sizeof buf, key, value, len, ok, refused, message);
  if (n) publish("aquarea/result", false, buf, n);   // best effort, not retained
}

// Commands still queued when the connection drops are never run (a stale command must not act
// after a reconnect): each is counted as busy (dropped without running) and logged with its key.
void dropQueued() {
  MqttLogic::Msg m;
  while (ring.take(m)) {
    droppedQueued++;
    const char *k = strncmp(m.topic, SET_PREFIX, sizeof SET_PREFIX - 1) == 0 ? m.topic + sizeof SET_PREFIX - 1 : m.topic;
    LOG("mqtt: connection lost, queued command %s dropped", k);
  }
  ring.clear();   // also forgets a message half assembled from chunks
}

void handleEvents(uint32_t now) {
  if (evConnected != seenConnected) {
    seenConnected = evConnected;
    if (link.state() == Link::CONNECTING) {
      link.connected(now);
      if (connections++) LOG("mqtt: connected again (%lu)", (unsigned long)connections - 1);
      else LOG("mqtt: connected");
      needOnline = needSubscribe = true;
      discoveryNext = 0;
      topics.reset(now);
      dropQueued();     // normally empty already (emptied at the disconnect)
    } else {
      client.disconnect(true);   // a connection we had already given up on: drop it
    }
  }
  if (evDisconnected != seenDisconnected) {
    seenDisconnected = evDisconnected;
    dropQueued();
    if (link.state() != Link::IDLE) {
      link.disconnected(now, ESP.random());
      LOG("mqtt: disconnected (%s), next try in %lu s", reasonText(evReason),
           (unsigned long)(link.backoff().waitMs() / 1000));
    }
  }
}

// Session start, in order; each step is retried on the next pass until it is accepted.
bool sessionReady() {
  if (needOnline) {
    if (!publish(STATUS_TOPIC, true, "online", 6)) return false;
    needOnline = false;
  }
  if (needSubscribe) {
    if (!client.subscribe("aquarea/set/#", 0) || !client.subscribe(HA_STATUS, 0)) return false;
    needSubscribe = false;
  }
  return true;
}

void doCommand() {
  if (busyPending) {
    busyPending = false;
    LOG("mqtt: command queue full, dropped %s", busyKey);
    sendResult(busyKey, "", 0, false, true, "busy: command queue full");
  }
  MqttLogic::Msg m;
  if (!ring.take(m)) return;
  const char *key = strncmp(m.topic, SET_PREFIX, sizeof SET_PREFIX - 1) == 0 ? m.topic + sizeof SET_PREFIX - 1 : m.topic;
  size_t vlen = m.len < MqttLogic::Msg::PAYLOAD ? m.len : 0;   // 64+ bytes are not echoed
  MqttFormat::Cmd c;
  MqttFormat::Parse p = MqttFormat::parseCommand(m.topic, m.payload, m.len, m.retained, c);
  if (p != MqttFormat::P_OK) {
    counts[CMD_REJECTED]++;
    LOG("mqtt: %s rejected: %s", m.topic, MqttFormat::parseText(p));
    sendResult(key, (const char *)m.payload, vlen, false, true, MqttFormat::parseText(p));
    return;
  }
  Control::Result r = Commands::run(Commands::SRC_MQTT, nullptr, c.key, c.value);
  const bool refused = r.refused || r.notSent;      // nothing was sent: a refusal, not a bus failure
  counts[r.ok ? CMD_OK : refused ? CMD_REFUSED : CMD_FAILED]++;
  const char *msg = r.message ? r.message : "";
  LOG("mqtt: %s=%s %s %s", c.key, c.value, r.ok ? "ok" : refused ? "refused" : "failed", msg);
  sendResult(c.key, (const char *)m.payload, vlen, r.ok, refused, msg);
}

void doDiscovery(uint32_t now) {
  size_t total = MqttFormat::entityCount();
  if (discoveryNext >= total || now - discoveryAt < DISCOVERY_GAP_MS) return;
  discoveryAt = now;
  for (size_t k = 0; k < DISCOVERY_PER_PASS && discoveryNext < total; k++) {
    MqttFormat::Entity e = MqttFormat::entity(discoveryNext);   // its strings may be in flash
    char topic[80];
    size_t n = MqttFormat::discoveryPayload(e, AQUAREA_VERSION, buf, sizeof buf);
    if (!MqttFormat::discoveryTopic(e, topic, sizeof topic) || !n) {   // cannot happen with the fixed table
      char k[24];
      strncpy_P(k, e.key, sizeof k - 1);
      k[sizeof k - 1] = 0;
      LOG("mqtt: discovery for %s does not fit, skipped", k);
      discoveryNext++;
      continue;
    }
    if (!publish(topic, true, buf, n, true)) return;   // retried on a later pass
    discoveryNext++;
  }
  if (discoveryNext >= total) LOG("mqtt: discovery sent (%u entities)", (unsigned)total);
}

// ---- state topics ----

const char *onOff(bool b) { return b ? "ON" : "OFF"; }

// Text of state topic i (the payload, or the last_change fingerprint). False when the value is
// unknown (not published, so Home Assistant keeps its last value) or there is no slot i.
// Which topics exist, their order and which go out at once: mqtt_logic.h (StateIndex).
bool stateText(size_t i, const Snapshot::Data &d, char *text, size_t n) {
  using namespace MqttLogic;
  auto put = [&](bool known, const char *t) {
    if (known) snprintf(text, n, "%s", t);
    return known;
  };
  auto reg = [&](const Snapshot::Data::Reg &r) {
    if (r.known) snprintf(text, n, "%d", r.value);
    return r.known;
  };
  switch (i) {
    case ST_POWER: return put(d.powerKnown, onOff(d.powerOn));
    case ST_MODE: return put(modeKnown(d.mode), d.mode);
    case ST_QUIET: return put(d.quietKnown, onOff(d.quiet));
    case ST_HEATER: return put(d.heaterKnown, onOff(d.heater));
    case ST_SYNC: return put(true, onOff(d.syncOn));
    case ST_ERROR:
      return errorText(d.errorRaw, d.errorRaw > 0 ? Errors::rawToCode((uint8_t)d.errorRaw) : nullptr, text, n);
    case ST_LAST_ERROR:
      return errorText(d.lastErrorRaw, d.lastErrorRaw > 0 ? Errors::rawToCode((uint8_t)d.lastErrorRaw) : nullptr,
                       text, n);
    case ST_LAST_CHANGE: {
      const Changes::Entry *e = Changes::newest();
      lastChangeFingerprint(e != nullptr, e ? e->seq : 0, e ? e->count : 0, e ? (uint8_t)e->result : 0, text, n);
      return true;
    }
    case ST_DEFROST: return put(d.defrostKnown, onOff(d.defrost));
    case ST_SYNC_STATE: return put(d.syncState != nullptr, d.syncState);
    case ST_OUTDOOR_TEMP: return reg(d.outdoor);
    case ST_FLOW_TEMP: return reg(d.flow);
    case ST_RETURN_TEMP: return reg(d.ret);
    case ST_TANK_TEMP: return reg(d.tank);
    case ST_COMPRESSOR_HZ: return reg(d.compHz);
    case ST_PUMP_SPEED: return reg(d.pumpSpeed);
    case ST_HEAT_POWER_W: return reg(d.heatW);
    case ST_COOL_POWER_W: return reg(d.coolW);
    case ST_TANK_POWER_W: return reg(d.tankW);
    default: {
      size_t s = i - ST_FIRST_SETTING;
      if (s >= d.nSettings || !d.settings[s].known) return false;
      snprintf(text, n, "%d", d.settings[s].value);
      return true;
    }
  }
}

void doStates(uint32_t now) {
  if (now - stateAt < STATE_EVERY_MS) return;
  stateAt = now;
  topics.tick(now);
  Snapshot::Data snap;        // on the stack, like Api's /api/state
  Snapshot::read(snap);
  size_t sent = 0;
  size_t count = MqttLogic::stateCount(snap.nSettings);
  for (size_t i = 0; i < count && sent < STATES_PER_PASS; i++) {
    char text[MqttLogic::Topics::TEXT + 8];
    if (!stateText(i, snap, text, sizeof text)) continue;
    if (!topics.due(i, text, MqttLogic::stateImmediate(i), now)) continue;
    const char *key = MqttLogic::stateKey(i);
    if (!key) key = snap.settings[i - MqttLogic::ST_FIRST_SETTING].key;
    const char *payload = text;
    if (i == MqttLogic::ST_LAST_CHANGE) {   // the newest entry's JSON
      const Changes::Entry *e = Changes::newest();
      buf[0] = 0;
      if (e) Changes::toJson(*e, now, buf, sizeof buf);
      payload = MqttLogic::lastChangePayload(buf);
    }
    char topic[48];
    snprintf(topic, sizeof topic, "aquarea/state/%s", key);
    if (!publish(topic, true, payload, strlen(payload))) {
      stateAt = now - STATE_EVERY_MS;   // not queued: try again on the next pass
      return;
    }
    topics.published(i, text, now);
    sent++;
  }
  if (sent == STATES_PER_PASS) stateAt = now - STATE_EVERY_MS;   // more may be due: continue next pass
}

}  // namespace

void begin() {
  const char *keys[16];
  int8_t mins[16], maxs[16];
  size_t n = 0;
  for (; n < 16; n++) {
    const Control::Setting *s = Control::settingAt(n);
    if (!s) break;
    keys[n] = s->key; mins[n] = s->min; maxs[n] = s->max;
  }
  MqttFormat::setSettings(keys, mins, maxs, n);

  client.setClientId("aquarea");
  client.setKeepAlive(30);
  client.setCleanSession(true);
  client.setWill(STATUS_TOPIC, 0, true, "offline");
  client.onConnect(cbConnect);
  client.onDisconnect(cbDisconnect);
  client.onMessage(cbMessage);
  apply();
  link.reset(millis());
  Wifi::onConnected(cbWifi);
}

void configChanged() {
  apply();
  restart();
  if (configured) LOG("mqtt: settings changed, connecting");
  else LOG("mqtt: off");
}

void poll() {
  uint32_t now = millis();
  if (wifiUp) {
    wifiUp = false;
    restart();
  }
  handleEvents(now);
  bool can = configured && Wifi::connected();
  switch (link.poll(now, can, ESP.random())) {
    case Link::CONNECT:
      LOG("mqtt: connecting");
      client.connect();
      break;
    case Link::ABORT:
      client.disconnect(true);
      if (can) LOG("mqtt: no answer within %lu s, next try in %lu s", (unsigned long)(Link::CONNECT_TIMEOUT_MS / 1000),
                    (unsigned long)(link.backoff().waitMs() / 1000));
      else LOG("mqtt: Wi-Fi lost, connection dropped");
      break;
    default:
      break;
  }
  if (link.state() != Link::CONNECTED || !client.connected()) return;
  if (haOnline) {
    haOnline = false;
    // Home Assistant (re)started: discovery and states again. The retained "online" that arrives
    // right after subscribing finds the connect-time discovery still going: let it finish.
    if (discoveryNext >= MqttFormat::entityCount()) {
      discoveryNext = 0;
      topics.reset(now);
    }
  }
  if (!sessionReady()) return;
  doCommand();
  doDiscovery(millis());
  doStates(millis());
}

bool enabled() { return configured; }
bool connected() { return link.state() == Link::CONNECTED && client.connected(); }
uint32_t reconnects() { return connections > 1 ? connections - 1 : 0; }
uint32_t commands(uint8_t result) {
  if (result == CMD_BUSY) return busyCount + droppedQueued;
  return result < CMD_RESULTS ? counts[result] : 0;
}

}  // namespace Mqtt
