#include <Arduino.h>
#include <EEPROM.h>
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include "ota.h"
#include <string.h>
#include "sniffer.h"
#include "telnet_log.h"
#include "api.h"
#include "auth.h"
#include "control.h"
#include "loop_stat.h"
#include "mqtt.h"
#include "registers.h"
#include "resync.h"
#include "settings.h"
#include "setup_page.h"
#include "wifi.h"
#include "config.h"

// Settings (Wi-Fi, passwords, token, MQTT) live in flash: see settings.h. The old Wi-Fi bytes
// at EEPROM 0..113 are no longer written; Settings upgrades from them once.
ESP8266WebServer server(80);

// Status LED (active LOW on ESP-07 GPIO2)
const uint8_t LED_PIN = 2;  // LED_BUILTIN is GPIO1 (UART TX) on this board, so use GPIO2 explicitly
const unsigned long LED_PERIOD_MS = 10000;  // one short "alive" flash per period
const unsigned long LED_FLASH_MS = 50;      // how long the LED stays lit
unsigned long ledCycleStart = 0UL - LED_PERIOD_MS;  // so the first flash comes right after boot
bool ledLit = false;

// Forward declarations
void setUpWebServer();
void setUpOverTheAirProgramming();
void blinkLed();

void setup() {
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);  // off
  Serial.begin(9600);
  Serial.println("Booting...");
  // Give flash and WiFi stack a moment to settle before touching EEPROM.
  delay(100);

  EEPROM.begin(Settings::EEPROM_SIZE);
  Settings::begin();             // device settings kept in flash
  Registers::restore();          // settings kept in flash and RTC memory
  Resync::begin();               // resync option kept in flash
  Sniffer::begin();

  Wifi::begin();                 // does not wait: the web server, OTA and telnet start regardless
  Mqtt::begin();                 // after Wifi::begin(): takes Wifi::onConnected; connects from loop()
  SetupPage::onMqttConfig = Mqtt::configChanged;
  SetupPage::mqttConnected = Mqtt::connected;
  setUpWebServer();
  setUpOverTheAirProgramming();
  TelnetLog::begin();
}

void setUpWebServer() {
  SetupPage::begin(server);
  Api::begin(server);
  Auth::begin(server);   // before begin(): collects the Authorization header
  server.begin();
}

void setUpOverTheAirProgramming() {
  Ota::begin(Auth::token());
}

// Non-blocking: a short flash every LED_PERIOD_MS (LED is active LOW).
void blinkLed() {
  unsigned long now = millis();
  if (!ledLit && now - ledCycleStart >= LED_PERIOD_MS) {
    ledLit = true;
    ledCycleStart = now;
    digitalWrite(LED_PIN, LOW);
  } else if (ledLit && now - ledCycleStart >= LED_FLASH_MS) {
    ledLit = false;
    digitalWrite(LED_PIN, HIGH);
  }
}

// Time of one loop section, without Control's bus-servicing waits inside it (see LoopStat).
static uint32_t secStart, secWaited;
static void sectionBegin() { secStart = millis(); secWaited = Control::waitedMs(); }
static void sectionEnd(LoopStat::Section s) {
  uint32_t took = millis() - secStart, waited = Control::waitedMs() - secWaited;
  LoopStat::addSection(s, took > waited ? took - waited : 0, secStart);
}

void loop() {
  uint32_t t0 = millis();
  Control::resetWaited();
  sectionBegin(); Ota::handle();          sectionEnd(LoopStat::OTA);
  sectionBegin(); server.handleClient();  sectionEnd(LoopStat::HTTP);
  sectionBegin(); Sniffer::poll();        sectionEnd(LoopStat::BUS);
  sectionBegin(); Wifi::poll();           sectionEnd(LoopStat::WIFI);
  sectionBegin(); SetupPage::poll();      sectionEnd(LoopStat::SETUP);
  sectionBegin(); TelnetLog::poll();      sectionEnd(LoopStat::TELNET);
  sectionBegin(); Registers::persist();   sectionEnd(LoopStat::PERSIST);
  sectionBegin(); Settings::poll();       sectionEnd(LoopStat::SETTINGS);
  sectionBegin(); Resync::poll();         sectionEnd(LoopStat::RESYNC);
  sectionBegin(); Mqtt::poll();           sectionEnd(LoopStat::MQTT);   // its command waits count as Control waits

  blinkLed();

  // Control's wait loop services the bus itself, so it does not count as a slow pass
  uint32_t took = millis() - t0, waited = Control::waitedMs();
  LoopStat::add(took > waited ? took - waited : 0, t0);
}
