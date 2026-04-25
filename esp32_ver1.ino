/*
 * MLX90614ESF IR Temperature Sensor Firmware
 * Board: ESP32-C3-Zero
 * SDA: GPIO0  |  SCL: GPIO1
 * Features: WiFi + MQTT + JSON payload
 * Libraries needed:
 *   - Adafruit MLX90614
 *   - PubSubClient
 *   - ArduinoJson
 */

#include <Wire.h>
#include <Adafruit_MLX90614.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>

// ─────────────────────────────────────────
//  USER CONFIG — edit these
// ─────────────────────────────────────────

// WiFi
#define WIFI_SSID       "SriHome"
#define WIFI_PASSWORD   "SrVaddadi"

// MQTT Broker
#define MQTT_BROKER     "192.168.68.100"   // IP or hostname of your broker
#define MQTT_PORT       1883
#define MQTT_USER       ""                // leave blank if no auth
#define MQTT_PASSWORD   ""                // leave blank if no auth
#define MQTT_CLIENT_ID  "esp32c3_mlx90614"

// MQTT Topics
#define TOPIC_DATA      "sensors/mlx90614/temperature"
#define TOPIC_STATUS    "sensors/mlx90614/status"

// I2C pins
#define I2C_SDA         0
#define I2C_SCL         1

// MLX90614 I2C address
#define MLX90614_ADDR   0x5A

// How often to read and publish (ms)
#define READ_INTERVAL_MS  2000

// Reconnect retry interval (ms)
#define RECONNECT_INTERVAL_MS  5000

// ─────────────────────────────────────────
//  GLOBALS
// ─────────────────────────────────────────

Adafruit_MLX90614 mlx;
WiFiClient        wifiClient;
PubSubClient      mqttClient(wifiClient);

unsigned long lastReadTime      = 0;
unsigned long lastReconnectTime = 0;
uint32_t      messageCount      = 0;

// ─────────────────────────────────────────
//  WIFI
// ─────────────────────────────────────────

void connectWiFi() {
  Serial.printf("\n[WiFi] Connecting to %s", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  uint8_t attempts = 0;
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
    if (++attempts >= 40) {
      Serial.println("\n[WiFi] Failed to connect. Restarting...");
      ESP.restart();
    }
  }

  Serial.println("\n[WiFi] Connected!");
  Serial.printf("[WiFi] IP Address : %s\n", WiFi.localIP().toString().c_str());
  Serial.printf("[WiFi] RSSI       : %d dBm\n", WiFi.RSSI());
}

// ─────────────────────────────────────────
//  MQTT
// ─────────────────────────────────────────

void publishStatus(const char* status) {
  // Small JSON for status messages
  StaticJsonDocument<128> doc;
  doc["client_id"] = MQTT_CLIENT_ID;
  doc["status"]    = status;
  doc["ip"]        = WiFi.localIP().toString();

  char buf[128];
  serializeJson(doc, buf);
  mqttClient.publish(TOPIC_STATUS, buf, true); // retained = true
}

bool connectMQTT() {
  Serial.printf("[MQTT] Connecting to broker %s:%d ...\n", MQTT_BROKER, MQTT_PORT);

  bool connected = (strlen(MQTT_USER) > 0)
    ? mqttClient.connect(MQTT_CLIENT_ID, MQTT_USER, MQTT_PASSWORD,
                         TOPIC_STATUS, 1, true, "{\"status\":\"offline\"}")
    : mqttClient.connect(MQTT_CLIENT_ID,
                         nullptr, nullptr,
                         TOPIC_STATUS, 1, true, "{\"status\":\"offline\"}");

  if (connected) {
    Serial.println("[MQTT] Connected!");
    publishStatus("online");
    return true;
  }

  Serial.printf("[MQTT] Failed. RC=%d — retrying in %ds\n",
                mqttClient.state(), RECONNECT_INTERVAL_MS / 1000);
  return false;
}

void ensureMQTT() {
  if (mqttClient.connected()) return;

  unsigned long now = millis();
  if (now - lastReconnectTime >= RECONNECT_INTERVAL_MS) {
    lastReconnectTime = now;
    connectMQTT();
  }
}

// ─────────────────────────────────────────
//  SENSOR READ + PUBLISH
// ─────────────────────────────────────────

void readAndPublish() {
  float ambientC = mlx.readAmbientTempC();
  float objectC  = mlx.readObjectTempC();
  float objectF  = mlx.readObjectTempF();
  float ambientF = (ambientC * 9.0 / 5.0) + 32.0;

  if (isnan(ambientC) || isnan(objectC)) {
    Serial.println("[WARN] Sensor read failed, skipping publish.");
    return;
  }

  // Build JSON payload
  StaticJsonDocument<256> doc;

  doc["device_id"]    = MQTT_CLIENT_ID;
  doc["message_id"]   = ++messageCount;
  doc["uptime_ms"]    = millis();
  doc["wifi_rssi"]    = WiFi.RSSI();

  JsonObject ambient  = doc.createNestedObject("ambient");
  ambient["celsius"]  = serialized(String(ambientC, 2));
  ambient["fahrenheit"] = serialized(String(ambientF, 2));

  JsonObject object   = doc.createNestedObject("object");
  object["celsius"]   = serialized(String(objectC, 2));
  object["fahrenheit"] = serialized(String(objectF, 2));

  char payload[256];
  size_t len = serializeJson(doc, payload);

  // Publish
  if (mqttClient.publish(TOPIC_DATA, payload, len)) {
    Serial.printf("[MQTT] Published → %s\n", TOPIC_DATA);
    Serial.printf("       Payload   : %s\n", payload);
  } else {
    Serial.println("[MQTT] Publish failed.");
  }
}

// ─────────────────────────────────────────
//  SETUP
// ─────────────────────────────────────────

void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println("=========================================");
  Serial.println("  MLX90614 + MQTT Firmware");
  Serial.println("  ESP32-C3-Zero");
  Serial.println("=========================================");

  // Init I2C + sensor
  Wire.begin(I2C_SDA, I2C_SCL);
  if (!mlx.begin(MLX90614_ADDR, &Wire)) {
    Serial.println("[ERROR] MLX90614 not found! Check wiring. Halting.");
    while (1) delay(1000);
  }
  Serial.println("[OK] MLX90614 detected.");
  Serial.printf("[INFO] Emissivity: %.2f\n", mlx.readEmissivity());

  // Connect WiFi
  connectWiFi();

  // Setup MQTT
  mqttClient.setServer(MQTT_BROKER, MQTT_PORT);
  mqttClient.setBufferSize(256);  // match payload size
  connectMQTT();
}

// ─────────────────────────────────────────
//  LOOP
// ─────────────────────────────────────────

void loop() {
  // Keep WiFi alive
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[WiFi] Lost connection. Reconnecting...");
    connectWiFi();
  }

  // Keep MQTT alive
  ensureMQTT();
  mqttClient.loop();

  // Read and publish on interval
  unsigned long now = millis();
  if (now - lastReadTime >= READ_INTERVAL_MS) {
    lastReadTime = now;
    if (mqttClient.connected()) {
      readAndPublish();
    } else {
      Serial.println("[WARN] MQTT not connected, skipping read.");
    }
  }
}