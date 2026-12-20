#include "setup_page.h"
#include <string.h>
#include "auth.h"
#include "config_apply.h"
#include "settings.h"
#include "telnet_log.h"
#include "wifi.h"

namespace SetupPage {

void (*onMqttConfig)() = nullptr;
bool (*mqttConnected)() = nullptr;

static ESP8266WebServer *srv;
static const uint32_t WIFI_DELAY_MS = 500;
static bool wifiPending = false;
static uint32_t wifiAt = 0;
static bool mqttPending = false;
static bool tokenPending = false;
static char pendingToken[65];

static const char PAGE[] PROGMEM = R"HTML(<!DOCTYPE html><meta name=viewport content="width=device-width"><title>Aquarea setup</title>
<style>body{font:15px sans-serif;max-width:30em;margin:1em auto;padding:0 1em}fieldset{margin:1em 0}label{display:block;margin:.4em 0}input[type=text],input[type=password]{width:100%;box-sizing:border-box}small{color:#666}#m{position:sticky;bottom:0;background:#ffd;padding:.5em}#m:empty{display:none}</style>
<h2>Aquarea setup</h2><div id=s>Loading...</div><div id=m></div>
<form action=wifi><fieldset><legend>Wi-Fi network</legend>
<label>SSID <input type=text name=ssid id=ssid></label>
<label>Password <input type=password name=password autocomplete=new-password></label><small>leave empty to keep (same SSID only)</small>
<label><input type=checkbox name=open value=1> open network (no password)</label>
<button>Save</button> <small>connects at once; falls back to the access point after 1 minute</small></fieldset></form>
<form action=ap_password><fieldset><legend>Access point password</legend>
<label>Password (8-63) <input type=password name=password autocomplete=new-password></label>
<button>Save</button> <small>used the next time the access point opens</small></fieldset></form>
<form action=token><fieldset><legend>Access token</legend>
<label>New token (16-64, no spaces) <input type=password name=token autocomplete=new-password></label>
<button>Save</button> <small>the old token stops working at once</small></fieldset></form>
<form action=mqtt><fieldset><legend>MQTT</legend>
<label>Broker IP <input type=text name=host id=host></label><small>empty = MQTT off</small>
<label>Port <input type=text name=port id=port></label>
<label>User <input type=text name=user id=user></label>
<label>Password <input type=password name=password autocomplete=new-password></label><small>leave empty to keep</small>
<button>Save</button></fieldset></form>
<script>
var m=document.getElementById('m'),s=document.getElementById('s');
function v(i,x){document.getElementById(i).value=x}
function L(){fetch('/api/config').then(r=>r.json()).then(c=>{v('ssid',c.wifi.ssid);v('host',c.mqtt.host);v('port',c.mqtt.port);v('user',c.mqtt.user);
s.textContent='Wi-Fi '+(c.wifi.connected?'connected':c.wifi.ap_open?'access point open':'down')+', channel '+c.wifi.channel+'; AP password '+(c.ap_password_set?'set':'not set')+'; MQTT '+(c.mqtt.on?(c.mqtt.connected?'connected':'on'):'off')+(c.mqtt.password_set?', password set':'')}).catch(e=>s.textContent='Cannot load settings')}
L();
document.querySelectorAll('form').forEach(f=>f.onsubmit=e=>{e.preventDefault();
fetch('/api/config/'+f.getAttribute('action'),{method:'POST',headers:{'X-Aquarea':'1'},body:new URLSearchParams(new FormData(f))}).then(r=>r.json()).then(j=>{f.reset();L();m.textContent=j.message}).catch(e=>m.textContent='Request failed (the device may be restarting its network)')});
</script>
)HTML";

// Appends s as a JSON string body (escapes quotes, backslashes and control characters).
static void jsonStr(String &j, const char *s) {
  for (; *s; s++) {
    unsigned char c = (unsigned char)*s;
    if (c == '"' || c == '\\') { j += '\\'; j += (char)c; }
    else if (c < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", c); j += b; }
    else j += (char)c;
  }
}

static void sendJson(int code, bool ok, const char *msg) {
  String j = String("{\"ok\":") + (ok ? "true" : "false") + ",\"message\":\"";
  jsonStr(j, msg);
  j += "\"}\n";
  srv->sendHeader("X-Frame-Options", "DENY");
  srv->send(code, "application/json", j);
}

// Common checks of every write: token, POST. Returns true when the handler may go on.
static bool writeAllowed() {
  if (!Auth::check(*srv)) return false;   // 401 first: without the current token the X-Aquarea check below is never reached
  if (srv->method() != HTTP_POST) { sendJson(405, false, "use POST"); return false; }
  if (srv->header("X-Aquarea") != "1") { sendJson(403, false, "missing X-Aquarea header"); return false; }
  return true;
}

static void handleGet() {
  if (!Auth::check(*srv)) return;
  if (srv->method() != HTTP_GET) { sendJson(405, false, "use GET"); return; }
  const SettingsBlock &s = Settings::get();
  String j = "{\"wifi\":{\"ssid\":\"";
  jsonStr(j, s.ssid);
  j += String("\",\"channel\":") + Wifi::channel() + ",\"connected\":" + (Wifi::connected() ? "true" : "false") +
       ",\"ap_open\":" + (Wifi::apOpen() ? "true" : "false") + "},\"ap_password_set\":" + (s.apPass[0] ? "true" : "false") +
       ",\"mqtt\":{\"on\":" + (s.mqttOn ? "true" : "false") + ",\"host\":\"";
  if (s.mqttOn) j += String(s.mqttIp[0]) + "." + s.mqttIp[1] + "." + s.mqttIp[2] + "." + s.mqttIp[3];
  j += String("\",\"port\":") + s.mqttPort + ",\"user\":\"";
  jsonStr(j, s.mqttUser);
  j += String("\",\"password_set\":") + (s.mqttPass[0] ? "true" : "false") + ",\"connected\":" +
       (mqttConnected && mqttConnected() ? "true" : "false") + "}}\n";
  srv->sendHeader("X-Frame-Options", "DENY");
  srv->send(200, "application/json", j);
}

static void handleWifi() {
  if (!writeAllowed()) return;
  SettingsBlock nb = Settings::get();
  ConfigApply::Result r = ConfigApply::wifi(nb, srv->arg("ssid").c_str(), srv->arg("password").c_str(), srv->arg("open") == "1");
  if (!r.ok) { sendJson(400, false, r.msg); return; }
  if (!Settings::save(nb)) { sendJson(500, false, "could not save"); return; }
  char line[64];
  char ss[33];
  strcpy(ss, nb.ssid);
  for (char *p = ss; *p; p++) if ((unsigned char)*p < 0x20 || *p == 0x7F) *p = '?';
  snprintf(line, sizeof(line), "config: wifi ssid=%s", ss);
  TelnetLog::note(line);
  sendJson(200, true, "saved; connecting now, the access point opens in 1 minute if it fails");
  wifiPending = true;
  wifiAt = millis();
}

// GET: reveals the saved access point password to the current token (never logged, never cached).
static void sendApPassword() {
  if (!Auth::check(*srv)) return;
  String j = "{\"password\":\"";
  jsonStr(j, Settings::get().apPass);
  j += "\"}\n";
  srv->sendHeader("Cache-Control", "no-store");
  srv->sendHeader("X-Frame-Options", "DENY");
  srv->send(200, "application/json", j);
}

static void handleApPassword() {
  if (srv->method() == HTTP_GET) { sendApPassword(); return; }
  if (!writeAllowed()) return;
  SettingsBlock nb = Settings::get();
  ConfigApply::Result r = ConfigApply::apPassword(nb, srv->arg("password").c_str());
  if (!r.ok) { sendJson(400, false, r.msg); return; }
  if (!Settings::save(nb)) { sendJson(500, false, "could not save"); return; }
  TelnetLog::note("config: access point password changed");
  sendJson(200, true, "saved; it applies the next time the access point opens");
}

static void handleToken() {
  if (!writeAllowed()) return;
  String t = srv->arg("token");
  ConfigApply::Result r = ConfigApply::token(t.c_str());
  if (!r.ok) { sendJson(400, false, r.msg); return; }
  strncpy(pendingToken, t.c_str(), sizeof(pendingToken) - 1);
  pendingToken[sizeof(pendingToken) - 1] = 0;
  TelnetLog::note("config: token changed");
  sendJson(200, true, "token changed; the old token no longer works");
  tokenPending = true;   // applied from poll(), after the answer is out
}

static void handleMqtt() {
  if (!writeAllowed()) return;
  SettingsBlock nb = Settings::get();
  ConfigApply::Result r = ConfigApply::mqtt(nb, srv->arg("host").c_str(), srv->arg("port").c_str(),
                                            srv->arg("user").c_str(), srv->arg("password").c_str());
  if (!r.ok) { sendJson(400, false, r.msg); return; }
  if (!Settings::save(nb)) { sendJson(500, false, "could not save"); return; }
  char line[64];
  snprintf(line, sizeof(line), nb.mqttOn ? "config: mqtt on port=%u" : "config: mqtt off", nb.mqttPort);
  TelnetLog::note(line);
  sendJson(200, true, nb.mqttOn ? "saved; MQTT reconnects now" : "saved; MQTT is off");
  mqttPending = true;   // hook runs from poll(), after the answer is out
}

static void handlePage() {
  if (!Auth::check(*srv)) return;
  srv->sendHeader("X-Frame-Options", "DENY");
  srv->send_P(200, "text/html", PAGE);
}

void begin(ESP8266WebServer &s) {
  srv = &s;
  s.on("/setup", handlePage);
  s.on("/api/config", handleGet);
  s.on("/api/config/wifi", handleWifi);
  s.on("/api/config/ap_password", handleApPassword);
  s.on("/api/config/token", handleToken);
  s.on("/api/config/mqtt", handleMqtt);
}

void poll() {
  if (mqttPending) {
    mqttPending = false;
    if (onMqttConfig) onMqttConfig();
  }
  if (tokenPending) {
    tokenPending = false;
    Auth::setToken(pendingToken);
    memset(pendingToken, 0, sizeof(pendingToken));
  }
  if (wifiPending && millis() - wifiAt >= WIFI_DELAY_MS) {
    wifiPending = false;
    Wifi::networkChanged();
  }
}

}  // namespace SetupPage
