/*
 * VoltGuard - ESP32 Hardware Node
 * --------------------------------
 * - Reads temperature/humidity (DHT sensor)
 * - Sends readings to the server:  POST /api/sensors
 * - Listens for cutoff commands over WebSocket: /ws
 * - Turns the relay OFF and sends an ack back to the server
 * - Local protection: cuts power even if the server/WiFi is down
 * - Latched: relay stays OFF after cutoff until the board is reset
 *
 * Required libraries (Arduino IDE -> Library Manager):
 *   1) (no DHT library needed - the sensor is read directly below,
 *      safely while WiFi is on)
 *   2) "WebSockets" by Markus Sattler (links2004)
 *   3) "ArduinoJson" by Benoit Blanchon (v7)
 */

#include <WiFi.h>
#include <HTTPClient.h>
#include <WebSocketsClient.h>
#include <ArduinoJson.h>

// ================== CHANGE THESE ==================
// WiFi name/password and the server IP live in secrets.h (not uploaded to GitHub).
// Copy secrets.example.h -> secrets.h and fill in your own values.
#include "secrets.h"

#define DHT_PIN     4        // DHT data pin
#define DHT_TYPE    11       // 11 = DHT11 (blue), 22 = DHT22 (white)
#define RELAY_PIN   26
#define BUZZER_PIN  14
#define LED_GREEN   25
#define LED_RED     27

// Your relay module turns ON with HIGH (same as your hardware test sketch).
// If it ever behaves the opposite way, change this to true.
const bool RELAY_ACTIVE_LOW = false;   // your relay: HIGH = ON (from your test sketch)

// Prototype threshold (same as server) - NOT a real safety limit
const float TEMP_THRESHOLD = 33.0;

const unsigned long SEND_INTERVAL_MS = 3000;
// ==================================================

WebSocketsClient ws;

bool relayOn = true;          // power currently flowing to the load
bool cutoffLatched = false;   // once cut, stay OFF until reset
bool wsConnected = false;
bool ackPending = false;      // cutoff done but server not yet informed
unsigned long lastSend = 0;
float lastTemp = NAN, lastHum = NAN;

// ---------- Relay / indicators ----------
void setRelay(bool on) {
  relayOn = on;
  if (RELAY_ACTIVE_LOW) digitalWrite(RELAY_PIN, on ? LOW : HIGH);
  else                  digitalWrite(RELAY_PIN, on ? HIGH : LOW);

  digitalWrite(LED_GREEN, on ? HIGH : LOW);
  digitalWrite(LED_RED,   on ? LOW  : HIGH);
}

void beep(int times) {
  for (int i = 0; i < times; i++) {
    digitalWrite(BUZZER_PIN, HIGH); delay(150);
    digitalWrite(BUZZER_PIN, LOW);  delay(100);
  }
}

// ---------- Ack to server ----------
void sendAck() {
  if (!wsConnected) { ackPending = true; return; }

  JsonDocument doc;
  doc["type"] = "ack";
  doc["source"] = "hardware";
  doc["action"] = "cutoff";
  doc["relayStatus"] = relayOn ? "ON" : "OFF";

  String out;
  serializeJson(doc, out);
  ws.sendTXT(out);
  ackPending = false;
  Serial.println("[WS] Ack sent: " + out);
}

// ---------- Cutoff (used by server command AND local protection) ----------
void doCutoff(const char* reason) {
  if (!cutoffLatched) {
    setRelay(false);
    cutoffLatched = true;
    Serial.printf("[CUTOFF] Relay OFF - reason: %s\n", reason);
    beep(3);
  }
  sendAck();
}

// ---------- WebSocket events ----------
void onWsEvent(WStype_t type, uint8_t* payload, size_t length) {
  switch (type) {
    case WStype_CONNECTED:
      wsConnected = true;
      Serial.println("[WS] Connected to server");
      if (ackPending) sendAck();   // report a local cutoff that happened offline
      break;

    case WStype_DISCONNECTED:
      wsConnected = false;
      Serial.println("[WS] Disconnected");
      break;

    case WStype_TEXT: {
      JsonDocument doc;
      if (deserializeJson(doc, payload, length)) {
        Serial.println("[WS] Bad JSON");
        return;
      }
      const char* msgType = doc["type"] | "";
      const char* action  = doc["action"] | "";

      if (strcmp(msgType, "command") == 0 && strcmp(action, "cutoff") == 0) {
        const char* reason = doc["reason"] | "Server command";
        Serial.printf("[WS] Cutoff command received (%s)\n", reason);
        doCutoff(reason);
      }
      // "status" messages from the server are ignored here
      break;
    }
    default:
      break;
  }
}

// ---------- Send readings over REST ----------
void postSensors(float t, float h) {
  if (WiFi.status() != WL_CONNECTED) return;

  HTTPClient http;
  String url = String("http://") + SERVER_IP + ":" + SERVER_PORT + "/api/sensors";
  http.begin(url);
  http.addHeader("Content-Type", "application/json");

  JsonDocument doc;
  doc["temperature"] = t;
  doc["humidity"] = h;
  String body;
  serializeJson(doc, body);

  int code = http.POST(body);
  Serial.printf("[HTTP] POST %s -> %d\n", body.c_str(), code);
  http.end();
}

// ---------- WiFi ----------
const char* wifiReason(wl_status_t st) {
  switch (st) {
    case WL_NO_SSID_AVAIL:   return "network not found -> name wrong, or it is 5GHz only";
    case WL_CONNECT_FAILED:  return "connect failed -> check the password";
    case WL_CONNECTION_LOST: return "connection lost";
    case WL_DISCONNECTED:    return "not connected yet (if it stays like this: wrong password)";
    case WL_IDLE_STATUS:     return "idle";
    default:                 return "unknown";
  }
}

void scanForMyNetwork() {
  Serial.println("[WiFi] Scanning nearby 2.4GHz networks...");
  int n = WiFi.scanNetworks();
  bool found = false;
  for (int i = 0; i < n; i++) {
    bool mine = (WiFi.SSID(i) == WIFI_SSID);
    if (mine) found = true;
    Serial.printf("   %s %-28s  signal %d dBm  ch %d\n", mine ? ">>" : "  ",
                  WiFi.SSID(i).c_str(), WiFi.RSSI(i), WiFi.channel(i));
  }
  if (!found)
    Serial.printf("[WiFi] '%s' NOT visible -> check the exact name, or the router gives it on 5GHz only\n", WIFI_SSID);
  else
    Serial.printf("[WiFi] '%s' found\n", WIFI_SSID);
  WiFi.scanDelete();
}

void connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(true);
  delay(200);
  scanForMyNetwork();
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.printf("[WiFi] Connecting to '%s'", WIFI_SSID);
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(500); Serial.print(".");
  }
  if (WiFi.status() == WL_CONNECTED)
    Serial.printf("\n[WiFi] Connected, ESP32 IP: %s\n", WiFi.localIP().toString().c_str());
  else
    Serial.printf("\n[WiFi] Failed: %s  (local protection still active)\n", wifiReason(WiFi.status()));
}

// ---------- DHT11/DHT22 reader (WiFi-safe) ----------
// WiFi interrupts break the sensor's microsecond timing, so the 40 data bits
// are read inside a short critical section (~5 ms) where nothing can interrupt.
portMUX_TYPE dhtMux = portMUX_INITIALIZER_UNLOCKED;

static bool waitWhile(int level, uint32_t timeoutUs, uint32_t &elapsed) {
  uint32_t t0 = micros();
  while (digitalRead(DHT_PIN) == level) {
    if (micros() - t0 > timeoutUs) return false;
  }
  elapsed = micros() - t0;
  return true;
}

bool readDHTOnce(float &t, float &h) {
  uint8_t d[5] = {0, 0, 0, 0, 0};
  uint32_t us;
  bool ok = true;

  // start signal: pull LOW (DHT11 needs >=18 ms, DHT22 >=1 ms)
  pinMode(DHT_PIN, OUTPUT);
  digitalWrite(DHT_PIN, LOW);
  delay(DHT_TYPE == 11 ? 20 : 2);
  pinMode(DHT_PIN, INPUT_PULLUP);

  portENTER_CRITICAL(&dhtMux);
  // sensor answers: ~80us LOW then ~80us HIGH
  if (!waitWhile(HIGH, 200, us)) ok = false;
  if (ok && !waitWhile(LOW, 200, us)) ok = false;
  if (ok && !waitWhile(HIGH, 200, us)) ok = false;
  // 40 bits: ~50us LOW, then HIGH ~26us (0) or ~70us (1)
  for (int i = 0; ok && i < 40; i++) {
    if (!waitWhile(LOW, 150, us)) { ok = false; break; }
    if (!waitWhile(HIGH, 150, us)) { ok = false; break; }
    d[i / 8] <<= 1;
    if (us > 45) d[i / 8] |= 1;
  }
  portEXIT_CRITICAL(&dhtMux);

  if (!ok) return false;
  if ((uint8_t)(d[0] + d[1] + d[2] + d[3]) != d[4]) return false;   // checksum

  if (DHT_TYPE == 11) {
    h = d[0] + d[1] * 0.1f;
    t = d[2] + (d[3] & 0x7F) * 0.1f;
    if (d[3] & 0x80) t = -t;
  } else {
    h = ((d[0] << 8) | d[1]) * 0.1f;
    t = (((d[2] & 0x7F) << 8) | d[3]) * 0.1f;
    if (d[2] & 0x80) t = -t;
  }
  return h >= 0 && h <= 100 && t > -40 && t < 85;
}

bool readSensor(float &t, float &h) {
  for (int i = 0; i < 3; i++) {
    if (readDHTOnce(t, h)) return true;
    delay(1100);   // DHT11 needs ~1s between reads
    ws.loop();
  }
  return false;
}

void setup() {
  Serial.begin(115200);
  pinMode(RELAY_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(LED_GREEN, OUTPUT);
  pinMode(LED_RED, OUTPUT);
  setRelay(true);
  beep(1);   // startup beep: board is alive
  Serial.println("\nVoltGuard ESP32 starting...");

  pinMode(DHT_PIN, INPUT_PULLUP);
  connectWiFi();

  ws.begin(SERVER_IP, SERVER_PORT, "/ws");
  ws.onEvent(onWsEvent);
  ws.setReconnectInterval(3000);   // auto-reconnect
}

void loop() {
  ws.loop();

  // WiFi watchdog: report the reason, restart the attempt every 30s
  static unsigned long lastWifiMsg = 0, lastWifiRetry = 0;
  if (WiFi.status() != WL_CONNECTED) {
    if (millis() - lastWifiMsg > 10000) {
      lastWifiMsg = millis();
      Serial.printf("[WiFi] Not connected: %s\n", wifiReason(WiFi.status()));
    }
    if (millis() - lastWifiRetry > 30000) {
      lastWifiRetry = millis();
      WiFi.disconnect();
      WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    }
  }

  if (millis() - lastSend >= SEND_INTERVAL_MS) {
    lastSend = millis();

    float t, h;
    if (!readSensor(t, h)) {
      Serial.println("[DHT] Read failed - check the DATA wire on GPIO 4 and 3.3V/GND");
      return;
    }
    lastTemp = t; lastHum = h;
    Serial.printf("[DHT] %.1f C, %.1f %%\n", t, h);

    // Local protection - works even without server
    if (t >= TEMP_THRESHOLD) doCutoff("Local: High Temperature");

    postSensors(t, h);
  }
}
