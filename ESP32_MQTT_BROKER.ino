#include <Arduino.h>
#include <WiFi.h>
#include <PicoMQTT.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// ================== WLAN ==================
const char* WIFI_SSID     = "SSID";
const char* WIFI_PASSWORD = "WLANPASS";

IPAddress local_IP(192, 168, 0, 60);
IPAddress gateway (192, 168, 0, 1);
IPAddress subnet  (255, 255, 255, 0);
IPAddress dns1    (192, 168, 0, 1);
IPAddress dns2    (8, 8, 8, 8);

// ================== Globale Statuswerte ==================
int    g_clientCount = 0;
String lastTopic     = "";
String lastPayload   = "";

// ================== OLED ==================
#define SCREEN_WIDTH  128
#define SCREEN_HEIGHT 64
#define OLED_RESET    -1
#define OLED_ADDR     0x3C

// I2C-Pins für ESP32-S3 (ggf. anpassen)
#define I2C_SDA_PIN   8
#define I2C_SCL_PIN   9

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// ================== LED ==================
const int LED_PIN = 2;
bool ledState = false;

// ================== Eigene MQTT-Server-Klasse ==================
class MyMQTTServer : public PicoMQTT::Server {
public:
  // Wird von der Library aufgerufen, wenn ein Client connected
  void on_connected(const char *client_id) override {
    g_clientCount++;
    Serial.print(F("[MQTT] Client connected: "));
    Serial.println(client_id ? client_id : "(null)");
    Serial.print(F("  Total: "));
    Serial.println(g_clientCount);
  }

  // Wird von der Library aufgerufen, wenn ein Client disconnected
  void on_disconnected(const char *client_id) override {
    if (g_clientCount > 0) g_clientCount--;
    Serial.print(F("[MQTT] Client disconnected: "));
    Serial.println(client_id ? client_id : "(null)");
    Serial.print(F("  Total: "));
    Serial.println(g_clientCount);
  }
};

// Unsere Broker-Instanz
MyMQTTServer mqtt;

// ================== Helpers ==================
String shortenForDisplay(const String &s, uint8_t maxLen) {
  if (s.length() <= maxLen) return s;
  return s.substring(0, maxLen - 3) + "...";
}

void initDisplay() {
  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN);

  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR)) {
    Serial.println(F("OLED init failed"));
    return;
  }

  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  display.println(F("ESP32-S3 MQTT"));
  display.println(F("Booting..."));
  display.display();
}

void connectWiFi() {
  Serial.println();
  Serial.println(F("WiFi: connecting..."));

  display.clearDisplay();
  display.setCursor(0, 0);
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.println(F("WiFi connecting"));
  display.println(WIFI_SSID);
  display.display();

  WiFi.mode(WIFI_STA);
  if (!WiFi.config(local_IP, gateway, subnet, dns1, dns2)) {
    Serial.println(F("WiFi.config failed"));
  }

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  uint8_t retries = 0;
  while (WiFi.status() != WL_CONNECTED && retries < 40) {
    delay(500);
    Serial.print('.');

    String dots = ".";
    for (uint8_t i = 0; i < (retries % 4); i++) dots += ".";

    display.clearDisplay();
    display.setCursor(0, 0);
    display.println(F("WiFi connecting"));
    display.println(WIFI_SSID);
    display.println(dots);
    display.display();

    retries++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println();
    Serial.println(F("WiFi: connected"));
    Serial.print(F("IP: "));
    Serial.println(WiFi.localIP());

    display.clearDisplay();
    display.setCursor(0, 0);
    display.println(F("WiFi connected"));
    display.print(F("IP: "));
    display.println(WiFi.localIP());
    display.display();
  } else {
    Serial.println();
    Serial.println(F("WiFi: FAILED, restart"));
    display.clearDisplay();
    display.setCursor(0, 0);
    display.println(F("WiFi FAILED"));
    display.println(F("Restarting..."));
    display.display();
    delay(2000);
    ESP.restart();
  }
}

void updateOledMainScreen() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);

  display.println(F("MQTT Broker OK"));
  display.print(F("IP: "));
  display.println(WiFi.localIP());

  long rssi = WiFi.RSSI();
  display.print(F("Clients: "));
  display.print(g_clientCount);
  display.print(F("  RSSI: "));
  display.print(rssi);
  display.println(F(" dBm"));

  String t = shortenForDisplay(lastTopic,   20);
  String p = shortenForDisplay(lastPayload, 20);

  display.print(F("T: "));
  display.println(t);
  display.print(F("P: "));
  display.println(p);

  display.display();
}

// ================== SETUP ==================
void setup() {
  Serial.begin(115200);
  delay(500);

  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  Serial.println();
  Serial.println(F("ESP32-S3 MQTT Broker start"));

  initDisplay();
  connectWiFi();

  // Alle Topics für Logging + Anzeige
  mqtt.subscribe("#", [](const char *topic, const char *payload) {
    lastTopic   = String(topic);
    lastPayload = String(payload);

    Serial.print(F("[MQTT] Topic: "));
    Serial.print(topic);
    Serial.print(F("  Payload: "));
    Serial.println(payload);
  });

  // Broker starten
  mqtt.begin();
  Serial.println(F("MQTT Broker on port 1883"));
  Serial.print(F("Broker IP: "));
  Serial.println(WiFi.localIP());

  updateOledMainScreen();

  // LED-Blink zum Start
  for (int i = 0; i < 3; i++) {
    digitalWrite(LED_PIN, HIGH);
    delay(150);
    digitalWrite(LED_PIN, LOW);
    delay(150);
  }
}

// ================== LOOP ==================
void loop() {
  mqtt.loop();

  unsigned long now = millis();

  // Heartbeat-LED
  static unsigned long lastHeartbeat = 0;
  if (now - lastHeartbeat > 2000) {
    lastHeartbeat = now;
    ledState = !ledState;
    digitalWrite(LED_PIN, ledState);
  }

  // OLED alle 500 ms aktualisieren
  static unsigned long lastOledUpdate = 0;
  if (now - lastOledUpdate > 500) {
    lastOledUpdate = now;
    updateOledMainScreen();
  }

  delay(1);
}
