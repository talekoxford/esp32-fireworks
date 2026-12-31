// Fireworks igniter controller - ESP32 DevKit V1
// 10 channel relays + 1 master (series safety) relay, web UI served from flash.
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <Preferences.h>
#include "driver/gpio.h"
#include "esp_wifi.h"
#include "page.h"

#define FW_VERSION "1.0.0"

// Relay polarity: most cheap relay boards are active-LOW.
#define RELAY_ACTIVE_LOW 1
#if RELAY_ACTIVE_LOW
  #define LEVEL_ON  0
  #define LEVEL_OFF 1
#else
  #define LEVEL_ON  1
  #define LEVEL_OFF 0
#endif

static const int NUM_CH = 10;
static const uint8_t CH_PINS[NUM_CH] = {16, 17, 18, 19, 21, 22, 23, 25, 27, 32};
static const uint8_t MASTER_PIN = 26;

static const char* AP_SSID = "Fireworks-Ctrl";
static const char* AP_PASS = "20272027";
static const char* HOSTNAME = "fireworks";

#ifndef ARM_PIN
#define ARM_PIN "2027"
#endif

static const uint32_t PULSE_DEFAULT_MS = 1500;
static const uint32_t PULSE_MIN_MS = 200;
static const uint32_t PULSE_MAX_MS = 5000;
static const uint32_t AUTO_DISARM_MS = 5UL * 60UL * 1000UL;
static const uint32_t HEARTBEAT_TIMEOUT_MS = 10000UL;
static const uint32_t MASTER_SETTLE_MS = 50;

WebServer server(80);
Preferences prefs;

static bool armed = false;
static bool fired[NUM_CH] = {false};
static int firingCh = -1;           // 0-based, -1 = none
static uint32_t fireStart = 0;
static uint32_t pulseMs = PULSE_DEFAULT_MS;
static uint32_t lastActivity = 0;
static uint32_t lastHeartbeat = 0;
static bool staConnected = false;
static uint32_t lastStaAttempt = 0;
static char staSsid[33] = {0};
static char staPass[65] = {0};

static inline void writeRelay(uint8_t pin, bool on) {
  gpio_set_level((gpio_num_t)pin, on ? LEVEL_ON : LEVEL_OFF);
}

static void allChannelsOff() {
  for (int i = 0; i < NUM_CH; i++) writeRelay(CH_PINS[i], false);
  firingCh = -1;
}

static void disarm(const char* why) {
  allChannelsOff();
  writeRelay(MASTER_PIN, false);
  if (armed) Serial.printf("DISARM: %s\n", why);
  armed = false;
}

static void outputsInitEarly() {
  // Very first thing: preload OFF level into the output register, then enable the driver,
  // so no relay sees a glitch at boot.
  for (int i = 0; i < NUM_CH; i++) {
    gpio_num_t p = (gpio_num_t)CH_PINS[i];
    gpio_set_level(p, LEVEL_OFF);
    gpio_set_direction(p, GPIO_MODE_OUTPUT);
    gpio_set_level(p, LEVEL_OFF);
  }
  gpio_set_level((gpio_num_t)MASTER_PIN, LEVEL_OFF);
  gpio_set_direction((gpio_num_t)MASTER_PIN, GPIO_MODE_OUTPUT);
  gpio_set_level((gpio_num_t)MASTER_PIN, LEVEL_OFF);
}

static String jsonEscape(const char* s) {
  String o;
  for (; *s; s++) { if (*s == '"' || *s == '\\') o += '\\'; o += *s; }
  return o;
}

static String stateJson() {
  uint32_t now = millis();
  String j = "{";
  j += "\"armed\":" + String(armed ? "true" : "false");
  j += ",\"master\":" + String(armed ? "true" : "false");
  j += ",\"firing\":" + String(firingCh >= 0 ? firingCh + 1 : 0);
  j += ",\"pulse_ms\":" + String(pulseMs);
  uint32_t left = 0;
  if (armed) {
    uint32_t idle = now - lastActivity;
    left = idle >= AUTO_DISARM_MS ? 0 : (AUTO_DISARM_MS - idle) / 1000;
  }
  j += ",\"disarm_in_s\":" + String(left);
  j += ",\"hb_timeout_s\":" + String(HEARTBEAT_TIMEOUT_MS / 1000);
  j += ",\"channels\":[";
  for (int i = 0; i < NUM_CH; i++) {
    if (i) j += ",";
    j += "{\"n\":" + String(i + 1) + ",\"gpio\":" + String(CH_PINS[i]) + ",\"on\":" + String(firingCh == i ? "true" : "false") + ",\"fired\":" + String(fired[i] ? "true" : "false") + "}";
  }
  j += "]";
  bool sta = WiFi.status() == WL_CONNECTED;
  j += ",\"sta_connected\":" + String(sta ? "true" : "false");
  j += ",\"rssi\":" + String(sta ? WiFi.RSSI() : 0);
  j += ",\"ssid\":\"" + jsonEscape(staSsid) + "\"";
  j += ",\"sta_ip\":\"" + (sta ? WiFi.localIP().toString() : String("")) + "\"";
  j += ",\"ap_clients\":" + String(WiFi.softAPgetStationNum());
  j += ",\"ap_ip\":\"" + WiFi.softAPIP().toString() + "\"";
  j += ",\"uptime_s\":" + String(now / 1000);
  j += ",\"active_low\":" + String(RELAY_ACTIVE_LOW ? "true" : "false");
  j += ",\"fw\":\"" FW_VERSION "\"";
  j += "}";
  return j;
}

static void sendJson(int code, bool ok, const char* err) {
  String j = "{\"ok\":" + String(ok ? "true" : "false");
  if (err) j += ",\"error\":\"" + String(err) + "\"";
  j += ",\"state\":" + stateJson() + "}";
  server.sendHeader("Cache-Control", "no-store");
  server.send(code, "application/json", j);
}

static bool argIs(const char* name, const char* val) {
  return server.hasArg(name) && server.arg(name) == val;
}

static void handleState() {
  lastHeartbeat = millis();
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", stateJson());
}

static void handlePin() {
  if (server.hasArg("pin") && server.arg("pin") == ARM_PIN) sendJson(200, true, nullptr);
  else sendJson(403, false, "Wrong PIN");
}

static void handleArm() {
  lastHeartbeat = millis();
  if (!argIs("confirm", "1")) { sendJson(400, false, "Arm requires confirm=1"); return; }
  if (!server.hasArg("pin") || server.arg("pin") != ARM_PIN) { sendJson(403, false, "Wrong or missing PIN"); return; }
  allChannelsOff();
  writeRelay(MASTER_PIN, true);
  armed = true;
  lastActivity = millis();
  Serial.println("ARMED");
  sendJson(200, true, nullptr);
}

static void handleDisarm() {
  disarm("user");
  sendJson(200, true, nullptr);
}

static void handleFire() {
  lastHeartbeat = millis();
  if (!server.hasArg("ch")) { sendJson(400, false, "Missing ch"); return; }
  int ch = server.arg("ch").toInt();
  if (ch < 1 || ch > NUM_CH) { sendJson(400, false, "ch must be 1-10"); return; }
  if (!armed) { sendJson(403, false, "Disarmed: fire rejected"); return; }
  if (firingCh >= 0) { sendJson(409, false, "Another channel is firing"); return; }
  if (fired[ch - 1] && !argIs("confirm", "1")) { sendJson(409, false, "Channel already fired: confirm required"); return; }
  firingCh = ch - 1;
  fireStart = millis();
  writeRelay(CH_PINS[firingCh], true);
  fired[firingCh] = true;
  lastActivity = fireStart;
  Serial.printf("FIRE ch %d for %u ms\n", ch, pulseMs);
  sendJson(200, true, nullptr);
}

static void handleReset() {
  for (int i = 0; i < NUM_CH; i++) fired[i] = false;
  if (armed) lastActivity = millis();
  lastHeartbeat = millis();
  sendJson(200, true, nullptr);
}

static void handleConfig() {
  lastHeartbeat = millis();
  if (server.hasArg("pulse")) {
    long v = server.arg("pulse").toInt();
    if (v < (long)PULSE_MIN_MS || v > (long)PULSE_MAX_MS) { sendJson(400, false, "pulse must be 200-5000 ms"); return; }
    pulseMs = (uint32_t)v;
    prefs.putUInt("pulse", pulseMs);
  }
  if (armed) lastActivity = millis();
  sendJson(200, true, nullptr);
}

static void handleRoot() {
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html", INDEX_HTML);
}

static void loadStaCreds() {
  prefs.begin("fw", false);
  String s = prefs.getString("ssid", "");
  String p = prefs.getString("pass", "");
#ifdef WIFI_SSID_BUILD
  if (s.length() == 0 && strlen(WIFI_SSID_BUILD) > 0) {
    s = WIFI_SSID_BUILD;
    p = WIFI_PASS_BUILD;
    prefs.putString("ssid", s);
    prefs.putString("pass", p);
  }
#endif
  strlcpy(staSsid, s.c_str(), sizeof(staSsid));
  strlcpy(staPass, p.c_str(), sizeof(staPass));
  pulseMs = prefs.getUInt("pulse", PULSE_DEFAULT_MS);
  if (pulseMs < PULSE_MIN_MS || pulseMs > PULSE_MAX_MS) pulseMs = PULSE_DEFAULT_MS;
}

void setup() {
  outputsInitEarly();
  Serial.begin(115200);
  loadStaCreds();

  WiFi.persistent(false);
  WiFi.mode(WIFI_AP_STA);
  WiFi.setHostname(HOSTNAME);
  WiFi.softAP(AP_SSID, AP_PASS, 1);
  if (strlen(staSsid) > 0) {
    WiFi.begin(staSsid, staPass);
    lastStaAttempt = millis();
  }

  MDNS.begin(HOSTNAME);
  MDNS.addService("http", "tcp", 80);

  ArduinoOTA.setHostname(HOSTNAME);
#ifdef OTA_PASSWORD
  if (strlen(OTA_PASSWORD) > 0) ArduinoOTA.setPassword(OTA_PASSWORD);
#endif
  ArduinoOTA.onStart([]() { disarm("OTA start"); });
  ArduinoOTA.begin();

  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/state", HTTP_GET, handleState);
  server.on("/api/pin", HTTP_POST, handlePin);
  server.on("/api/arm", HTTP_POST, handleArm);
  server.on("/api/disarm", HTTP_POST, handleDisarm);
  server.on("/api/fire", HTTP_POST, handleFire);
  server.on("/api/reset", HTTP_POST, handleReset);
  server.on("/api/config", HTTP_POST, handleConfig);
  server.onNotFound([]() {
    // Captive-portal style redirect for clients on the AP
    server.sendHeader("Location", "/", true);
    server.send(302, "text/plain", "");
  });
  server.begin();
  Serial.println("Fireworks controller ready (DISARMED)");
}

void loop() {
  uint32_t now = millis();

  // Pulse auto-off
  if (firingCh >= 0 && now - fireStart >= pulseMs) {
    writeRelay(CH_PINS[firingCh], false);
    Serial.printf("ch %d off\n", firingCh + 1);
    firingCh = -1;
  }

  // Safety timeouts
  if (armed) {
    if (now - lastHeartbeat >= HEARTBEAT_TIMEOUT_MS) disarm("client heartbeat lost");
    else if (now - lastActivity >= AUTO_DISARM_MS) disarm("idle timeout");
  }

  // STA reconnect
  bool sta = WiFi.status() == WL_CONNECTED;
  if (sta != staConnected) {
    staConnected = sta;
    if (sta) Serial.printf("STA connected: %s\n", WiFi.localIP().toString().c_str());
  }
  // Field mode: if home Wi-Fi isn't found within 15 s of boot, drop STA for good so
  // its channel scans can't knock phones off the Fireworks-Ctrl AP.
  static bool staGaveUp = false;
  static bool staEverUp = false;
  if (sta) staEverUp = true;
  if (!sta && !staGaveUp && !staEverUp && strlen(staSsid) > 0 && now > 15000) {
    staGaveUp = true;
    WiFi.disconnect(true);
    WiFi.mode(WIFI_AP);
    Serial.println("Home Wi-Fi not found: AP-only field mode");
  }
  if (!sta && !staGaveUp && staEverUp && WiFi.softAPgetStationNum() == 0 && now - lastStaAttempt > 20000) {
    lastStaAttempt = now;
    WiFi.disconnect();
    WiFi.begin(staSsid, staPass);
  }

  ArduinoOTA.handle();
  server.handleClient();
}
