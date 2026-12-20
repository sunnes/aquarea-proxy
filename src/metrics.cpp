#include "metrics.h"
#include <stdarg.h>
#include "progmem_compat.h"
#include "errors.h"
#include "registers.h"
#include "resync.h"
#include "sniffer.h"

namespace Metrics {

namespace {

struct Out {
  char buf[1100];
  size_t len;
  Sink sink;
  void *ctx;

  void flush() {
    if (len) sink(buf, len, ctx);
    len = 0;
  }

  // fmt is in flash (PSTR); the %s arguments are in RAM
  void line(PGM_P fmt, ...) __attribute__((format(printf, 2, 3))) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf_P(buf + len, sizeof(buf) - len, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n >= sizeof(buf) - len) {      // did not fit: send what we have, retry on an empty buffer
      flush();
      va_start(ap, fmt);
      n = vsnprintf_P(buf, sizeof(buf), fmt, ap);
      va_end(ap);
      if (n < 0 || (size_t)n >= sizeof(buf)) return;
    }
    len += n;
  }

  // a string in flash, as is
  void put(PGM_P s) {
    size_t l = strlen_P(s);
    if (l >= sizeof(buf) - len) flush();
    if (l >= sizeof(buf)) return;
    memcpy_P(buf + len, s, l);
    len += l;
  }

  // "# HELP <name> <help>\n# TYPE <name> <type>\n", all three in flash
  void head(PGM_P name, PGM_P type, PGM_P help) {
    put(PSTR("# HELP ")); put(name); put(PSTR(" ")); put(help);
    put(PSTR("\n# TYPE ")); put(name); put(PSTR(" ")); put(type); put(PSTR("\n"));
  }
};

// label values: escape backslash, double quote and newline
void esc(const char *in, char *out, size_t n) {
  size_t o = 0;
  for (; *in && o + 2 < n; in++) {
    if (*in == '\\' || *in == '"') out[o++] = '\\';
    if (*in == '\n') { out[o++] = '\\'; out[o++] = 'n'; continue; }
    out[o++] = *in;
  }
  out[o] = '\0';
}

bool reg(uint8_t r, uint8_t &v) {
  if (!Registers::known(r)) return false;
  v = Registers::value(r);
  return true;
}

// a gauge for one register; temperatures are signed bytes
void gauge(Out &o, PGM_P name, PGM_P help, uint8_t r, bool isSigned, int div = 1) {
  uint8_t v;
  if (!reg(r, v)) return;
  o.head(name, PSTR("gauge"), help);
  o.put(name);
  o.line(PSTR(" %d\n"), (isSigned ? (int)(int8_t)v : (int)v) / div);
}

}  // namespace

void render(const Env &e, Sink sink, void *ctx) {
  static Out o;
  o.len = 0; o.sink = sink; o.ctx = ctx;
  uint8_t v;

  // ---- the proxy itself ----
  o.head(PSTR("aquarea_uptime_seconds"), PSTR("gauge"), PSTR("Seconds since the proxy booted."));
  o.line(PSTR("aquarea_uptime_seconds %lu\n"), (unsigned long)(e.nowMs / 1000));
  o.head(PSTR("aquarea_free_heap_bytes"), PSTR("gauge"), PSTR("Free heap of the ESP8266."));
  o.line(PSTR("aquarea_free_heap_bytes %lu\n"), (unsigned long)e.freeHeap);
  if (e.rssi != 0) {
    o.head(PSTR("aquarea_wifi_rssi_dbm"), PSTR("gauge"), PSTR("Wi-Fi signal strength."));
    o.line(PSTR("aquarea_wifi_rssi_dbm %d\n"), e.rssi);
  }
  o.head(PSTR("aquarea_wifi_connected"), PSTR("gauge"), PSTR("1 if the proxy is connected to the Wi-Fi network."));
  o.line(PSTR("aquarea_wifi_connected %d\n"), e.wifiConnected ? 1 : 0);
  o.head(PSTR("aquarea_wifi_ap_open"), PSTR("gauge"), PSTR("1 if the setup access point is open (the network was not reachable)."));
  o.line(PSTR("aquarea_wifi_ap_open %d\n"), e.apOpen ? 1 : 0);
  o.head(PSTR("aquarea_wifi_reconnects_total"), PSTR("counter"), PSTR("Reconnections to the Wi-Fi network since boot (not counting the first connection)."));
  o.line(PSTR("aquarea_wifi_reconnects_total %lu\n"), (unsigned long)e.wifiReconnects);
  o.head(PSTR("aquarea_wifi_channel"), PSTR("gauge"), PSTR("Wi-Fi channel in use (station when connected, access point when open), 0 = none."));
  o.line(PSTR("aquarea_wifi_channel %u\n"), (unsigned)e.wifiChannel);
  o.head(PSTR("aquarea_loop_max_ms"), PSTR("gauge"), PSTR("Longest main loop pass in the last 1-2 minutes, without the time Control waits while servicing the bus."));
  o.line(PSTR("aquarea_loop_max_ms %lu\n"), (unsigned long)e.loopMaxMs);
  o.head(PSTR("aquarea_loop_section_max_ms"), PSTR("gauge"),
         PSTR("Longest time of one main loop section in the last 1-2 minutes, without the time Control waits while servicing the bus."));
  for (int i = 0; i < LoopStat::SECTIONS; i++)
    o.line(PSTR("aquarea_loop_section_max_ms{section=\"%s\"} %lu\n"), LoopStat::sectionName(i), (unsigned long)e.loopSectionMs[i]);
  if (e.mqttEnabled) {   // left out while MQTT is off, so AquareaMqttDown does not fire for an unused broker
    o.head(PSTR("aquarea_mqtt_connected"), PSTR("gauge"), PSTR("1 if the proxy is connected to the MQTT broker."));
    o.line(PSTR("aquarea_mqtt_connected %d\n"), e.mqttConnected ? 1 : 0);
    o.head(PSTR("aquarea_mqtt_reconnects_total"), PSTR("counter"),
           PSTR("Connections to the MQTT broker since boot, not counting the first one."));
    o.line(PSTR("aquarea_mqtt_reconnects_total %lu\n"), (unsigned long)e.mqttReconnects);
    o.head(PSTR("aquarea_mqtt_commands_total"), PSTR("counter"),
           PSTR("MQTT commands by result (busy: dropped without running, the queue was full or the connection was lost; rejected: malformed or retained, nothing sent)."));
    static const char *const RESULTS[] = {"ok", "refused", "failed", "busy", "rejected"};
    for (size_t i = 0; i < 5; i++)
      o.line(PSTR("aquarea_mqtt_commands_total{result=\"%s\"} %lu\n"), RESULTS[i], (unsigned long)e.mqttCommands[i]);
  }
  o.head(PSTR("aquarea_forwarding_enabled"), PSTR("gauge"), PSTR("1 if the proxy forwards traffic between panel and heat pump."));
  o.line(PSTR("aquarea_forwarding_enabled %d\n"), Sniffer::forwarding() ? 1 : 0);
  if (Registers::known(18)) {
    o.head(PSTR("aquarea_data_age_seconds"), PSTR("gauge"), PSTR("Age of the freshest polled value (outdoor temperature). Large = no traffic."));
    o.line(PSTR("aquarea_data_age_seconds %lu\n"), (unsigned long)Registers::ageSeconds(18, e.nowMs));
  }

  // ---- heat pump state ----
  if (reg(27, v)) {
    o.head(PSTR("aquarea_power_on"), PSTR("gauge"), PSTR("1 if the heat pump is switched on (status flags bit 0)."));
    o.line(PSTR("aquarea_power_on %d\n"), v & 1);
    o.head(PSTR("aquarea_quiet_on"), PSTR("gauge"), PSTR("1 if quiet mode is on (status flags bit 64)."));
    o.line(PSTR("aquarea_quiet_on %d\n"), (v & 64) ? 1 : 0);
    o.head(PSTR("aquarea_status_flags"), PSTR("gauge"), PSTR("Raw status flags (register 27)."));
    o.line(PSTR("aquarea_status_flags %u\n"), v);
  }
  {
    Resync::Status rs = Resync::status();
    o.head(PSTR("aquarea_resync_enabled"), PSTR("gauge"), PSTR("1 if the resync to the last command is enabled."));
    o.line(PSTR("aquarea_resync_enabled %d\n"), Resync::enabled() ? 1 : 0);
    o.head(PSTR("aquarea_resync_mismatch"), PSTR("gauge"), PSTR("1 while the status flags differ from the last command (resync enabled)."));
    o.line(PSTR("aquarea_resync_mismatch %d\n"), (rs.state == Resync::RS_MISMATCH || rs.state == Resync::RS_GAVE_UP) ? 1 : 0);
    o.head(PSTR("aquarea_resync_gave_up"), PSTR("gauge"), PSTR("1 if the resync stopped after its attempts did not help."));
    o.line(PSTR("aquarea_resync_gave_up %d\n"), rs.state == Resync::RS_GAVE_UP ? 1 : 0);
    o.head(PSTR("aquarea_resync_sent_total"), PSTR("counter"), PSTR("Commands re-sent by the resync since boot."));
    o.line(PSTR("aquarea_resync_sent_total %lu\n"), (unsigned long)rs.total);
  }
  if (reg(144, v)) {     // last power/mode command; every write passes through the proxy
    o.head(PSTR("aquarea_heater_switch_on"), PSTR("gauge"), PSTR("1 if the backup heater is allowed (heater switch, command register 144 bit 128)."));
    o.line(PSTR("aquarea_heater_switch_on %d\n"), (v & 128) ? 1 : 0);
  }
  char mode[24], modeEsc[48];
  Registers::mode(mode, sizeof(mode));
  esc(mode, modeEsc, sizeof(modeEsc));
  o.head(PSTR("aquarea_mode_info"), PSTR("gauge"), PSTR("Operating mode, as a label (heat, cool, auto, tank and combinations)."));
  o.line(PSTR("aquarea_mode_info{mode=\"%s\"} 1\n"), modeEsc);

  gauge(o, PSTR("aquarea_outdoor_temperature_celsius"), PSTR("Outdoor temperature."), 18, true);
  gauge(o, PSTR("aquarea_flow_temperature_celsius"), PSTR("Water flow (outlet) temperature."), 19, true);
  gauge(o, PSTR("aquarea_return_temperature_celsius"), PSTR("Water return temperature."), 21, true);
  gauge(o, PSTR("aquarea_tank_temperature_celsius"), PSTR("Hot water tank temperature."), 22, true);
  gauge(o, PSTR("aquarea_compressor_frequency_hertz"), PSTR("Compressor frequency."), 23, false);
  if (reg(35, v)) {
    o.head(PSTR("aquarea_pump_speed_level"), PSTR("gauge"), PSTR("Water pump speed level (raw value / 16)."));
    o.line(PSTR("aquarea_pump_speed_level %u\n"), v >> 4);
  }
  if (reg(17, v)) {
    o.head(PSTR("aquarea_defrost_active"), PSTR("gauge"), PSTR("1 while the heat pump is defrosting."));
    o.line(PSTR("aquarea_defrost_active %d\n"), v == 64 ? 1 : 0);
  }

  // power draw: low byte + high byte registers, in watts
  static const struct { uint8_t lo, hi; const char *circuit; } power[] = {
    {29, 30, "heating"}, {31, 32, "cooling"}, {33, 34, "tank"},
  };
  bool powerHead = false;
  for (const auto &p : power) {
    if (!Registers::known(p.lo) && !Registers::known(p.hi)) continue;
    if (!powerHead) {
      o.head(PSTR("aquarea_power_watts"), PSTR("gauge"), PSTR("Electric power drawn, by circuit."));
      powerHead = true;
    }
    o.line(PSTR("aquarea_power_watts{circuit=\"%s\"} %u\n"), p.circuit,
           (unsigned)Registers::value(p.hi) * 256u + Registers::value(p.lo));
  }

  bool errHead = false;
  static const struct { uint8_t reg; const char *kind; } errs[] = {{20, "current"}, {24, "last"}};
  for (const auto &er : errs) {
    if (!reg(er.reg, v)) continue;
    if (!errHead) {
      o.head(PSTR("aquarea_error_code"), PSTR("gauge"), PSTR("Heat pump error code, raw byte (0 = none; 156 = H76, 38 = H72; see aquarea_error_info)."));
      errHead = true;
    }
    o.line(PSTR("aquarea_error_code{kind=\"%s\"} %u\n"), er.kind, v);
  }
  // the same errors decoded, as labels (service manual 16.4); code "unknown" for a raw value not mapped yet
  bool infoHead = false;
  for (const auto &er : errs) {
    if (!reg(er.reg, v)) continue;
    if (!infoHead) {
      o.head(PSTR("aquarea_error_info"), PSTR("gauge"), PSTR("Heat pump error decoded: code and title from the service manual (always 1)."));
      infoHead = true;
    }
    Errors::Row row;
    const char *code = Errors::rawToCode(v);
    bool found = code && Errors::find(code, row);
    o.line(PSTR("aquarea_error_info{kind=\"%s\",code=\"%s\",title=\"%s\"} 1\n"), er.kind,
           found ? row.info.code : "unknown", found ? row.info.title : "unknown error code");
  }

  // settings stored in the heat pump (read by the panel at startup)
  static const struct { uint8_t reg; const char *name; } settings[] = {
    {130, "low_outdoor_temp"}, {131, "high_outdoor_temp"}, {132, "flow_at_low_outdoor"},
    {133, "flow_at_high_outdoor"}, {134, "heating_off_outdoor_temp"}, {135, "backup_heater_on_temp"},
    {136, "cool_set"}, {137, "tank_target"}, {196, "disinfect_temp"},
  };
  bool setHead = false;
  for (const auto &s : settings) {
    if (!reg(s.reg, v)) continue;
    if (!setHead) {
      o.head(PSTR("aquarea_setting_celsius"), PSTR("gauge"), PSTR("Temperature settings stored in the heat pump."));
      setHead = true;
    }
    o.line(PSTR("aquarea_setting_celsius{setting=\"%s\"} %d\n"), s.name, (int)(int8_t)v);
  }

  // every register seen so far, raw (also the way to watch the still-unknown ones)
  bool rawHead = false;
  for (int r = 0; r < 256; r++) {
    if (!Registers::known(r)) continue;
    if (!rawHead) {
      o.head(PSTR("aquarea_register_raw"), PSTR("gauge"), PSTR("Last raw value of every register seen on the bus."));
      rawHead = true;
    }
    char name[48];
    esc(Registers::name(r), name, sizeof(name));
    o.line(PSTR("aquarea_register_raw{register=\"%d\",name=\"%s\"} %u\n"), r, name, Registers::value(r));
  }

  // ---- bus health (counters since boot) ----
  const Sniffer::Stats &s = Sniffer::stats();
  const Registers::Stats &rs = Registers::stats();
  o.head(PSTR("aquarea_bus_bytes_total"), PSTR("counter"), PSTR("Bytes received per side."));
  o.line(PSTR("aquarea_bus_bytes_total{side=\"panel\"} %lu\naquarea_bus_bytes_total{side=\"heatpump\"} %lu\n"),
         (unsigned long)s.bytes[0], (unsigned long)s.bytes[1]);
  o.head(PSTR("aquarea_bus_valid_frames_total"), PSTR("counter"), PSTR("Frames with a valid start byte and checksum, per side."));
  o.line(PSTR("aquarea_bus_valid_frames_total{side=\"panel\"} %lu\naquarea_bus_valid_frames_total{side=\"heatpump\"} %lu\n"),
         (unsigned long)s.valid[0], (unsigned long)s.valid[1]);
  o.head(PSTR("aquarea_bus_forwarded_bytes_total"), PSTR("counter"), PSTR("Bytes forwarded between panel and heat pump."));
  o.line(PSTR("aquarea_bus_forwarded_bytes_total{direction=\"panel_to_heatpump\"} %lu\n"
         "aquarea_bus_forwarded_bytes_total{direction=\"heatpump_to_panel\"} %lu\n"),
         (unsigned long)s.fwd[0], (unsigned long)s.fwd[1]);
  o.head(PSTR("aquarea_bus_serial_overflow_total"), PSTR("counter"), PSTR("Software serial buffer overflows, per side."));
  o.line(PSTR("aquarea_bus_serial_overflow_total{side=\"panel\"} %lu\naquarea_bus_serial_overflow_total{side=\"heatpump\"} %lu\n"),
         (unsigned long)s.overflow[0], (unsigned long)s.overflow[1]);
  o.head(PSTR("aquarea_bus_dropped_frames_total"), PSTR("counter"), PSTR("Frames lost because the internal ring was full."));
  o.line(PSTR("aquarea_bus_dropped_frames_total %lu\n"), (unsigned long)s.dropped);
  o.head(PSTR("aquarea_bus_transactions_total"), PSTR("counter"), PSTR("Completed request/reply pairs."));
  o.line(PSTR("aquarea_bus_transactions_total %lu\n"), (unsigned long)rs.txn);
  o.head(PSTR("aquarea_bus_sets_total"), PSTR("counter"), PSTR("Write commands acknowledged by the heat pump (panel and proxy)."));
  o.line(PSTR("aquarea_bus_sets_total %lu\n"), (unsigned long)rs.sets);
  o.head(PSTR("aquarea_bus_naks_total"), PSTR("counter"), PSTR("No-data replies (55 FF 00) from the heat pump."));
  o.line(PSTR("aquarea_bus_naks_total %lu\n"), (unsigned long)rs.naks);
  o.head(PSTR("aquarea_bus_noreply_total"), PSTR("counter"), PSTR("Requests that never got a reply."));
  o.line(PSTR("aquarea_bus_noreply_total %lu\n"), (unsigned long)rs.noreply);
  o.head(PSTR("aquarea_bus_unmatched_total"), PSTR("counter"), PSTR("Replies that did not match the pending request."));
  o.line(PSTR("aquarea_bus_unmatched_total %lu\n"), (unsigned long)rs.unmatched);

  o.flush();
}

}  // namespace Metrics
