/*
 * ESP32-C3 Super Mini + Adafruit MCP9808
 * Robuste Low-Power-Version:
 *  - Static IP
 *  - Begrenzte WLAN-/MQTT-Retries
 *  - Deep-Sleep 12 s
 *  - WLAN vor Sleep sauber aus
 *  - Optional: Sensor-Power-Pin für MCP9808
 *  - Mehrere Versuche beim Sensorlesen
 *  - Kurz warten nach MQTT-Publish
 */

#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <Adafruit_MCP9808.h>
#include <esp_sleep.h>

// ------------------ Debug-Schalter ------------------ //
// 0 = komplett aus, 1 = Debug via Serial einschalten
#define DEBUG 0

#if DEBUG
  #define DBG_BEGIN(x)     Serial.begin(x)
  #define DBG_PRINT(x)     Serial.print(x)
  #define DBG_PRINTLN(x)   Serial.println(x)
#else
  #define DBG_BEGIN(x)
  #define DBG_PRINT(x)
  #define DBG_PRINTLN(x)
#endif

// ------------------ MCP9808 / I2C ------------------ //
const int MCP_SDA_PIN = 6;
const int MCP_SCL_PIN = 7;
Adafruit_MCP9808 mcp = Adafruit_MCP9808();
const uint8_t MCP_I2C_ADDR = 0x18;   // Standard-Adresse MCP9808

// Optional: Sensor-Versorgung über GPIO (z.B. VCC oder SHDN des Breakouts)
const int SENSOR_POWER_PIN = 5;      // Sensor an diesen Pin hängen (oder ignorieren)

// ------------------ WLAN ------------------ //
const char* ssid     = "SSID";
const char* password = "WLANPASS";

// Static IP-Konfiguration
IPAddress local_IP(192, 168, 0, 65);
IPAddress gateway(192, 168, 0, 1);
IPAddress subnet(255, 255, 255, 0);
IPAddress dns(192, 168, 0, 1);

// ------------------ MQTT ------------------ //
const char* mqtt_server   = "192.168.0.60";
const uint16_t mqtt_port  = 1883;
const char* mqtt_user     = "sara";
const char* mqtt_password = "sara";

// Datei als UTF-8 speichern, damit "ä" korrekt ist
const char* mqtt_topic    = "außenbereich/temperatur";

// ------------------ Deep-Sleep ------------------ //
const uint64_t uS_TO_S_FACTOR      = 1000000ULL;
const uint64_t SLEEP_INTERVAL_SEC  = 3;   // 12 Sekunden

// ------------------ Retry-Grenzen ------------------ //
const uint8_t WIFI_MAX_RETRIES = 30;  // 25 * 400 ms ≈ 10 s
const uint8_t MQTT_MAX_RETRIES = 12;   // 8 * 300 ms ≈ 2.4 s
const uint8_t SENSOR_MAX_RETRIES = 25;

// ------------------ Globale Objekte ------------------ //
WiFiClient espClient;
PubSubClient mqttClient(espClient);

// ------------------ Hilfsfunktionen ------------------ //

void powerSensorOn() {
  pinMode(SENSOR_POWER_PIN, OUTPUT);
  digitalWrite(SENSOR_POWER_PIN, HIGH);  // Sensor mit Spannung versorgen
  delay(20);  // etwas länger, damit er wirklich stabil ist
}

void powerSensorOff() {
  digitalWrite(SENSOR_POWER_PIN, LOW);   // Sensor stromlos
}

bool initMCP9808() {
  // I2C auf den gewünschten Pins starten
  Wire.begin(MCP_SDA_PIN, MCP_SCL_PIN);
  delay(10); // Bus stabilisieren

  if (!mcp.begin(MCP_I2C_ADDR)) {
    DBG_PRINTLN(F("MCP9808 nicht gefunden."));
    return false;
  }

  // Höchste Auflösung
  mcp.setResolution(3);
  DBG_PRINTLN(F("MCP9808 initialisiert."));
  return true;
}

bool readTemperature(float &tempC) {
  bool success = false;

  for (uint8_t i = 0; i < SENSOR_MAX_RETRIES; i++) {
    mcp.wake();
    delay(15);  // etwas mehr Zeit für die Messung

    tempC = mcp.readTempC();

    mcp.shutdown_wake(1);

    if (!isnan(tempC)) {
      success = true;
      break;
    }
    DBG_PRINTLN(F("Temp-Read NaN, neuer Versuch ..."));
    delay(10);
  }

  return success;
}

bool setupWifiLimited() {
  WiFi.mode(WIFI_STA);

  // maximale Sendeleistung
  WiFi.setTxPower(WIFI_POWER_19_5dBm);

  // Static IP setzen (falls nicht möglich, geht es mit DHCP weiter)
  WiFi.config(local_IP, gateway, subnet, dns);

  WiFi.begin(ssid, password);

  uint8_t retry = 0;
  while (WiFi.status() != WL_CONNECTED && retry < WIFI_MAX_RETRIES) {
    delay(400);
    retry++;
  }

  bool ok = (WiFi.status() == WL_CONNECTED);
  DBG_PRINT(F("WLAN: "));
  DBG_PRINTLN(ok ? F("verbunden") : F("NICHT verbunden"));
  return ok;
}

bool reconnectMqttLimited() {
  uint8_t retry = 0;
  bool ok = false;

  while (!mqttClient.connected() && retry < MQTT_MAX_RETRIES) {
    retry++;

    String clientId = "ESP32C3_MCP9808_";
    clientId += String((uint32_t)ESP.getEfuseMac(), HEX);

    if (mqttClient.connect(clientId.c_str(), mqtt_user, mqtt_password)) {
      ok = true;
      break;
    }
    DBG_PRINT(F("MQTT-Connect-Versuch "));
    DBG_PRINT(retry);
    DBG_PRINTLN(F(" fehlgeschlagen"));
    delay(300);
  }

  DBG_PRINT(F("MQTT: "));
  DBG_PRINTLN(ok ? F("verbunden") : F("NICHT verbunden"));
  return ok;
}

void goToDeepSleep() {
  DBG_PRINTLN(F("Gehe in Deep-Sleep ..."));

  // WLAN sauber deaktivieren
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);

  // Sensor stromlos machen (falls angeschlossen)
  powerSensorOff();

  esp_sleep_enable_timer_wakeup(SLEEP_INTERVAL_SEC * uS_TO_S_FACTOR);

  DBG_PRINT(F("Schlafe "));
  DBG_PRINT(SLEEP_INTERVAL_SEC);
  DBG_PRINTLN(F(" Sekunden."));

  DBG_PRINTLN(F("Deep-Sleep start"));
  delay(20);
  esp_deep_sleep_start();
}

// ------------------ SETUP & LOOP ------------------ //

void setup() {
  DBG_BEGIN(115200);
  delay(100);
  DBG_PRINTLN();
  DBG_PRINTLN(F("Start ESP32-C3 MCP9808 MQTT (robust + Low Power)"));

  // Sensor mit Strom versorgen (optional, je nach Verdrahtung)
  powerSensorOn();

  bool sensorOk = initMCP9808();


  // WLAN versuchen
  bool wifiOk = setupWifiLimited();
  delay(80);
  if (wifiOk) {
    mqttClient.setServer(mqtt_server, mqtt_port);
    bool mqttOk = reconnectMqttLimited();

    if (mqttOk && sensorOk) {
      float tempC;
      if (readTemperature(tempC)) {
        String payload = String(tempC, 2);

        DBG_PRINT(F("Sende Payload: "));
        DBG_PRINTLN(payload);

        bool pubOk = mqttClient.publish(mqtt_topic, payload.c_str());

        // WICHTIG: kurz loop() und warten, damit das Paket sicher rausgeht
        mqttClient.loop();
        delay(900);

        DBG_PRINT(F("Publish: "));
        DBG_PRINTLN(pubOk ? F("OK") : F("FEHLER"));
      } else {
        DBG_PRINTLN(F("Konnte Temperatur nicht lesen (alle Versuche fehlgeschlagen)."));
      }
    } else {
      DBG_PRINTLN(F("MQTT oder Sensor nicht verfügbar, kein Publish in diesem Zyklus."));
    }
  } else {
    DBG_PRINTLN(F("WLAN nicht verfügbar, kein Publish in diesem Zyklus."));
  }

  // Danach direkt ab in den Tiefschlaf
  goToDeepSleep();
}

void loop() {
  // wird nicht verwendet, da nach setup() immer Deep-Sleep kommt
}
