#include "api.h"
#include "auth.h"
#include "changes.h"
#include "commands.h"
#include "config_rules.h"
#include "config.h"
#include "control.h"
#include "errors.h"
#include "loop_stat.h"
#include "metrics.h"
#include <ESP8266WiFi.h>
#include "protocol.h"
#include "registers.h"
#include "resync.h"
#include "sniffer.h"
#include "snapshot.h"
#include "wifi.h"
#include "mqtt.h"

namespace Api {

static ESP8266WebServer *srv;

bool authorized() {
  return Auth::check(*srv);
}

// Every control write: the token, POST, and the header "X-Aquarea: 1". A cross-site page cannot
// send a custom header without a preflight the proxy never approves, so a form on another site
// cannot switch the heat pump even when the browser holds the login. Returns true when the
// handler may go on; otherwise the answer (401, 405 or 403) is already sent.
static bool controlWrite() {
  if (!authorized()) return false;      // 401 first, as on /api/config/*
  if (srv->method() != HTTP_POST) { srv->send(405, "application/json", "{\"ok\":false,\"message\":\"use POST\"}\n"); return false; }
  if (srv->header("X-Aquarea") != "1") {
    srv->send(403, "application/json", "{\"ok\":false,\"message\":\"missing X-Aquarea header\"}\n");
    return false;
  }
  return true;
}

static const char *stateName(Sniffer::InjectState s) {
  switch (s) {
    case Sniffer::INJ_IDLE: return "idle";
    case Sniffer::INJ_QUEUED: return "queued";
    case Sniffer::INJ_AWAIT: return "waiting";
    case Sniffer::INJ_OK: return "ok";
    case Sniffer::INJ_MISMATCH: return "mismatch";
    case Sniffer::INJ_TIMEOUT: return "timeout";
    default: return "no_slot";
  }
}

// One error code as JSON: code, title, judgement, check (array), raw (null if not known yet).
static void appendErrorInfo(String &j, const Errors::Info &e, int raw) {
  j += String("\"code\":\"") + e.code + "\",\"title\":\"" + e.title + "\",\"judgement\":\"" + e.judgement +
       "\",\"check\":[";
  const char *p = e.check;
  bool first = true;
  while (*p) {
    const char *sep = strstr(p, "; ");
    size_t len = sep ? (size_t)(sep - p) : strlen(p);
    if (!first) j += ",";
    first = false;
    j += "\"";
    j.concat(p, len);
    j += "\"";
    p += len + (sep ? 2 : 0);
  }
  j += "],\"raw\":";
  j += raw < 0 ? String("null") : String(raw);
}

// Error register 20 (current) or 24 (last) decoded: {"raw":156,"code":"H76",...,"age_s":12}, or null
// when the register has not been seen yet. An unknown raw value gets "code":null.
static void appendErrorReg(String &j, uint8_t reg) {
  if (!Registers::known(reg)) { j += "null"; return; }
  uint8_t raw = Registers::value(reg);
  Errors::Row row;
  const char *code = Errors::rawToCode(raw);
  j += "{";
  if (code && Errors::find(code, row)) {
    appendErrorInfo(j, row.info, raw);
  } else {
    j += String("\"code\":null,\"title\":\"unknown error code (raw ") + raw +
         "), see the control panel display\",\"raw\":" + raw;
  }
  j += String(",\"active\":") + (raw != 0 ? "true" : "false") +
       ",\"age_s\":" + Registers::ageSeconds(reg, millis()) + "}";
}

static void appendErrorRegs(String &j) {
  j += "\"current\":";
  appendErrorReg(j, 20);
  j += ",\"last\":";
  appendErrorReg(j, 24);
}

static String modeName() {
  char m[24];
  Registers::mode(m, sizeof(m));
  return String(m);
}

static void sendResult(const Control::Result &r) {
  char buf[256];
  snprintf(buf, sizeof(buf),
           "{\"ok\":%s,\"refused\":%s,\"message\":\"%s\",\"reg\":%u,\"sent\":%u,\"reply\":%u}\n",
           r.ok ? "true" : "false", r.refused ? "true" : "false", r.message, r.reg, r.sent, r.reply);
  // 409: a safety rule refused the command and nothing was sent; 502: the bus exchange failed.
  srv->send(r.ok ? 200 : (r.refused ? 409 : 502), "application/json", buf);
}

// Optional by=<tag> on a write: who asked (aquarea-control, the CLI). Logged as "http/<tag>".
// false = invalid, the 400 is sent.
static bool byTag(String &by) {
  if (!srv->hasArg("by")) return true;
  by = srv->arg("by");
  if (ConfigRules::validByTag(by.c_str())) return true;
  srv->send(400, "application/json", "{\"ok\":false,\"message\":\"by must be 1..16 characters of a-z 0-9 -\"}\n");
  return false;
}

static const char *byOrNull(const String &by) { return by.length() ? by.c_str() : nullptr; }

static void appendSync(String &j) {
  Resync::Status rs = Resync::status();
  j += String("{\"enabled\":") + (Resync::enabled() ? "true" : "false") + ",\"state\":\"" +
       Resync::stateName(rs.state) + "\",\"attempts\":" + rs.attempts + ",\"total\":" + rs.total +
       ",\"mismatch_s\":" + rs.mismatchS + ",\"last\":\"" + rs.last + "\"";
  if (Registers::commandKnown()) {      // the saved command: the state the resync restores
    char t[48];
    Protocol::describe(Control::REG_POWER, Registers::command(), t, sizeof(t));
    j += String(",\"saved_command\":{\"raw\":") + Registers::command() + ",\"text\":\"" + t + "\"}";
  }
  j += "}";
}

static void handleState() {
  if (!authorized()) return;
  // Only power, quiet and heater come from Snapshot. mode (modeName: Snapshot cuts it at 15
  // characters), error, registers (raw, text, age) and sync are built as before, because the answer
  // must stay byte-identical and Snapshot has no raw values, texts or ages. Do not assume the two match.
  Snapshot::Data d;
  Snapshot::read(d);
  String j;
  j.reserve(4096);
  j += String("{\"version\":\"") + AQUAREA_VERSION + "\",\"uptime_s\":" + String(millis() / 1000);
  if (d.powerKnown) j += String(",\"power\":\"") + (d.powerOn ? "on" : "off") + "\"";
  j += ",\"mode\":\"" + modeName() + "\"";       // not d.mode: that one is cut at 15 characters
  if (d.quietKnown) j += String(",\"quiet\":") + (d.quiet ? "true" : "false");
  // heater switch: from the last command (144); the status flags have not shown it yet
  if (d.heaterKnown) j += String(",\"heater\":") + (d.heater ? "true" : "false");
  if (Registers::known(27)) j += String(",\"flags\":") + Registers::value(27);
  j += ",\"error\":{";
  appendErrorRegs(j);
  j += "}";
  j += ",\"sync\":";
  appendSync(j);
  j += ",\"forwarding\":";
  j += Sniffer::forwarding() ? "true" : "false";
  Sniffer::InjectStatus st = Sniffer::injectStatus();
  j += String(",\"control\":{\"state\":\"") + stateName(st.state) + "\",\"reg\":" + st.reg +
       ",\"sent\":" + st.sent + ",\"reply\":" + st.reply + "}";
  const Registers::Stats &rs = Registers::stats();
  j += String(",\"stats\":{\"txn\":") + rs.txn + ",\"sets\":" + rs.sets + ",\"naks\":" + rs.naks +
       ",\"noreply\":" + rs.noreply + ",\"unmatched\":" + rs.unmatched + "}";
  j += ",\"registers\":{";
  bool first = true;
  for (int r = 0; r < 256; r++) {
    if (!Registers::known(r)) continue;
    char text[32];
    Registers::text(r, text, sizeof(text));
    if (!first) j += ",";
    first = false;
    j += String("\"") + r + "\":{\"name\":\"" + Registers::name(r) + "\",\"raw\":" + Registers::value(r) +
         ",\"text\":\"" + text + "\",\"age_s\":" + Registers::ageSeconds(r, millis());
    if (Registers::restored(r)) j += ",\"restored\":true";      // from the saved copy, not yet seen on the bus
    for (size_t i = 0; const Control::Setting *st = Control::settingAt(i); i++)
      if (st->reg == r) j += String(",\"set_key\":\"") + st->key + "\"";     // usable with /api/set?k=
    j += "}";
  }
  j += "}";
  // Sent in chunks like /metrics: the change log follows, one entry per chunk, bus serviced between.
  srv->setContentLength(CONTENT_LENGTH_UNKNOWN);
  srv->send(200, "application/json", "");
  srv->sendContent(j);
  Sniffer::poll();
  static char entry[768];       // Changes::toJson worst case ~730 bytes
  uint32_t now = millis();
  size_t n = Changes::count();
  srv->sendContent(",\"changes\":[");
  bool firstEntry = true;
  for (size_t i = 0; i < n; i++) {
    const Changes::Entry *e = Changes::at(i);
    if (!e) break;
    Changes::toJson(*e, now, entry, sizeof(entry));
    if (!entry[0]) continue;
    if (!firstEntry) srv->sendContent(",");
    firstEntry = false;
    srv->sendContent(entry);
    Sniffer::poll();
  }
  srv->sendContent("]}\n");
  srv->sendContent("");     // end of the chunked body
}

// Prometheus scrape endpoint. The text is sent in chunks and the bus is serviced between
// chunks, so even a slow scraper cannot delay the forwarding.
static void metricsSink(const char *data, size_t len, void *) {
  srv->sendContent(data, len);
  Sniffer::poll();
}

static void handleMetrics() {
  if (!authorized()) return;
  Metrics::Env env = {millis(), ESP.getFreeHeap(), WiFi.status() == WL_CONNECTED ? (int)WiFi.RSSI() : 0,
                       Wifi::connected(), Wifi::apOpen(), Wifi::reconnects(), Wifi::channel(),
                       LoopStat::maxMs(millis()), Mqtt::enabled(), Mqtt::connected(), Mqtt::reconnects(), {}};
  for (uint8_t i = 0; i < Mqtt::CMD_RESULTS; i++) env.mqttCommands[i] = Mqtt::commands(i);
  for (int i = 0; i < LoopStat::SECTIONS; i++) env.loopSectionMs[i] = LoopStat::sectionMaxMs(i, env.nowMs);
  srv->setContentLength(CONTENT_LENGTH_UNKNOWN);
  srv->send(200, "text/plain; version=0.0.4; charset=utf-8", "");
  Metrics::render(env, metricsSink, nullptr);
  srv->sendContent("");     // end of the chunked body
}

static void handleRead() {
  if (!authorized()) return;
  if (!srv->hasArg("reg")) { srv->send(400, "application/json", "{\"ok\":false,\"message\":\"reg required\"}\n"); return; }
  int reg = srv->arg("reg").toInt();
  if (reg < 0 || reg > 254) { srv->send(400, "application/json", "{\"ok\":false,\"message\":\"reg 0..254\"}\n"); return; }
  sendResult(Control::readRegister((uint8_t)reg));
}

static void handlePower() {
  if (!controlWrite()) return;
  String by;
  if (!byTag(by)) return;
  if (!srv->hasArg("on") || (srv->arg("on") != "0" && srv->arg("on") != "1")) {
    srv->send(400, "application/json", "{\"ok\":false,\"message\":\"on=1 or on=0 required\"}\n");
    return;
  }
  sendResult(Commands::run(Commands::SRC_HTTP, byOrNull(by), "power", srv->arg("on").c_str()));
}

// POST /api/quiet?on=1|0, /api/heater?on=1|0: one switch bit of register 144.
static void handleSwitch(const char *key) {
  if (!controlWrite()) return;
  String by;
  if (!byTag(by)) return;
  if (!srv->hasArg("on") || (srv->arg("on") != "0" && srv->arg("on") != "1")) {
    srv->send(400, "application/json", "{\"ok\":false,\"message\":\"on=1 or on=0 required\"}\n");
    return;
  }
  sendResult(Commands::run(Commands::SRC_HTTP, byOrNull(by), key, srv->arg("on").c_str()));
}
static void handleQuiet() { handleSwitch("quiet"); }
static void handleHeater() { handleSwitch("heater"); }

static void handleMode() {
  if (!controlWrite()) return;
  String by;
  if (!byTag(by)) return;
  String m = srv->arg("m");
  m.toLowerCase();
  m.replace(' ', '+');      // an unencoded '+' in a URL arrives as a space
  m.replace('_', '+');
  uint8_t bits;
  if (!Control::modeBits(m.c_str(), bits)) {
    srv->send(400, "application/json",
              "{\"ok\":false,\"message\":\"m must be one of heat cool auto tank heat+tank cool+tank auto+tank\"}\n");
    return;
  }
  sendResult(Commands::run(Commands::SRC_HTTP, byOrNull(by), "mode", m.c_str()));
}

// GET /api/settings: whitelist with limits, current value, raw byte and age. The values are the
// ones last seen on the bus ("?" if none yet). They are never read from the heat pump: on these
// registers a request with value 0 writes 0 (see Control::readRegister). refresh=1 is refused.
static void handleSettings() {
  if (!authorized()) return;
  if (srv->arg("refresh") == "1") {
    srv->send(409, "application/json",
              "{\"ok\":false,\"refused\":true,\"message\":\"refused: reading a setting writes 0 to it\"}\n");
    return;
  }
  String j;
  j.reserve(1024);
  j += "{\"settings\":{";
  bool firstRow = true;
  for (size_t i = 0; const Control::Setting *s = Control::settingAt(i); i++) {
    if (!firstRow) j += ",";
    firstRow = false;
    j += String("\"") + s->key + "\":{\"reg\":" + s->reg + ",\"min\":" + s->min + ",\"max\":" + s->max;
    if (Registers::known(s->reg)) {
      char t[32];
      Registers::text(s->reg, t, sizeof(t));
      j += String(",\"value\":") + (int)(int8_t)Registers::value(s->reg) + ",\"raw\":" + Registers::value(s->reg) +
           ",\"text\":\"" + t + "\",\"age_s\":" + Registers::ageSeconds(s->reg, millis());
    } else {
      j += ",\"value\":null,\"text\":\"?\"";
    }
    j += "}";
  }
  j += "}}\n";
  srv->send(200, "application/json", j);
}

static void handleSet() {
  if (!controlWrite()) return;
  String by;
  if (!byTag(by)) return;
  const Control::Setting *s = Control::findSetting(srv->arg("k").c_str());
  if (!s) { srv->send(400, "application/json", "{\"ok\":false,\"message\":\"unknown k, see GET /api/settings\"}\n"); return; }
  String v = srv->arg("v");
  char *end = nullptr;
  long n = strtol(v.c_str(), &end, 10);
  if (v.length() == 0 || *end != '\0') { srv->send(400, "application/json", "{\"ok\":false,\"message\":\"integer v required\"}\n"); return; }
  if (n < -128 || n > 127) n = 1000;          // out of byte range: setSetting reports it
  char num[8];
  snprintf(num, sizeof(num), "%d", (int)n);
  sendResult(Commands::run(Commands::SRC_HTTP, byOrNull(by), s->key, num));
}

// GET /api/errors: current and last error decoded, and the whole error code table of the service
// manual (16.4). GET /api/errors?code=H76: one row (404 if the code is not in the table).
static void handleErrors() {
  if (!authorized()) return;
  Errors::Row row;
  if (srv->hasArg("code")) {
    String code = srv->arg("code");
    if (!Errors::find(code.c_str(), row)) {
      srv->send(404, "application/json", "{\"ok\":false,\"message\":\"unknown error code, see GET /api/errors\"}\n");
      return;
    }
    String j = "{";
    appendErrorInfo(j, row.info, Errors::rawFor(row.info.code));
    j += "}\n";
    srv->send(200, "application/json", j);
    return;
  }
  // ~7 KB in all: sent in chunks, one table row at a time, servicing the bus in between
  srv->setContentLength(CONTENT_LENGTH_UNKNOWN);
  srv->send(200, "application/json", "");
  String j = "{";
  appendErrorRegs(j);
  j += ",\"table\":[";
  srv->sendContent(j);
  for (size_t i = 0; Errors::at(i, row); i++) {
    j = i ? ",{" : "{";
    appendErrorInfo(j, row.info, Errors::rawFor(row.info.code));
    j += "}";
    srv->sendContent(j);
    Sniffer::poll();
  }
  srv->sendContent("]}\n");
  srv->sendContent("");     // end of the chunked body
}

// GET /api/sync: the resync option and what it is doing. POST /api/sync?on=1|0: enable/disable
// (kept in flash). See resync.h.
static void handleSync() {
  if (srv->method() == HTTP_POST) {
    if (!controlWrite()) return;        // a change: token and X-Aquarea
    String by;
    if (!byTag(by)) return;
    if (!srv->hasArg("on") || (srv->arg("on") != "0" && srv->arg("on") != "1")) {
      srv->send(400, "application/json", "{\"ok\":false,\"message\":\"on=1 or on=0 required\"}\n");
      return;
    }
    Commands::run(Commands::SRC_HTTP, byOrNull(by), "sync", srv->arg("on").c_str());
  } else if (!authorized()) {
    return;                             // a read: the token only
  }
  String j = "{\"ok\":true,\"sync\":";
  appendSync(j);
  j += "}\n";
  srv->send(200, "application/json", j);
}

static void handleResetError() {
  if (!controlWrite()) return;
  String by;
  if (!byTag(by)) return;
  sendResult(Commands::run(Commands::SRC_HTTP, byOrNull(by), "reset_error", ""));
}

void begin(ESP8266WebServer &server) {
  srv = &server;
  server.on("/api/state", handleState);
  server.on("/metrics", handleMetrics);
  server.on("/api/read", handleRead);
  server.on("/api/power", handlePower);
  server.on("/api/mode", handleMode);
  server.on("/api/quiet", handleQuiet);
  server.on("/api/heater", handleHeater);
  server.on("/api/settings", handleSettings);
  server.on("/api/set", handleSet);
  server.on("/api/reset_error", handleResetError);
  server.on("/api/errors", handleErrors);
  server.on("/api/sync", handleSync);
}

}  // namespace Api
