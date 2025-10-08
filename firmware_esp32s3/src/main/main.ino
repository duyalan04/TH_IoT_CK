#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>

// =============================================================================
// CONFIGURATION
// =============================================================================
const char* WIFI_SSID = "Iphone 16 Pro";
const char* WIFI_PASSWORD = "01062004";

const char* MQTT_HOST = "broker.emqx.io";
const int MQTT_PORT = 1883;

const char* DEVICE_ID = "esp32c3_demo_001";
const char* FIRMWARE_VERSION = "demo-c3-1.0.0";
const char* TOPIC_NS = "lab/room1";

// GPIO CONFIGURATION (⚡ ESP32-C3)
#define LIGHT_RELAY_PIN 4
#define FAN_RELAY_PIN   5
#define LED_PIN         2   // LED GPIO2

// Timing
const unsigned long SENSOR_PUBLISH_INTERVAL = 3000;
const unsigned long HEARTBEAT_INTERVAL = 15000;
const unsigned long WIFI_RECONNECT_INTERVAL = 5000;
const unsigned long MQTT_RECONNECT_INTERVAL = 5000;
const unsigned long COMMAND_DEBOUNCE_DELAY = 500;

// =============================================================================
// GLOBAL VARIABLES
// =============================================================================
WiFiClient espClient;
PubSubClient mqttClient(espClient);

bool lightState = false;
bool fanState = false;
bool ledState = false;

unsigned long lastSensorPublish = 0;
unsigned long lastHeartbeat = 0;
unsigned long lastWifiCheck = 0;
unsigned long lastMqttCheck = 0;
unsigned long lastCommandTime = 0;

// MQTT Topics
String topicSensorState;
String topicDeviceState;
String topicDeviceCmd;
String topicSysOnline;

// LED topics (riêng biệt)
String topicSubLed;
String topicPubLed;

// =============================================================================
// SETUP
// =============================================================================
void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n=== ESP32-C3 IoT LED Integration Demo ===");

  initGPIO();
  initTopics();
  initWiFi();
  initMQTT();

  Serial.println("=== Setup Complete ===\n");
}

// =============================================================================
// LOOP
// =============================================================================
void loop() {
  unsigned long currentTime = millis();

  checkWiFi(currentTime);
  checkMQTT(currentTime);

  if (mqttClient.connected()) {
    mqttClient.loop();

    if (currentTime - lastSensorPublish >= SENSOR_PUBLISH_INTERVAL) {
      publishSensorData();
      lastSensorPublish = currentTime;
    }

    if (currentTime - lastHeartbeat >= HEARTBEAT_INTERVAL) {
      publishDeviceState();
      lastHeartbeat = currentTime;
    }
  }

  delay(100);
}

// =============================================================================
// INITIALIZATION
// =============================================================================
void initGPIO() {
  Serial.println("Initializing GPIO pins...");
  pinMode(LIGHT_RELAY_PIN, OUTPUT);
  pinMode(FAN_RELAY_PIN, OUTPUT);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LIGHT_RELAY_PIN, LOW);
  digitalWrite(FAN_RELAY_PIN, LOW);
  digitalWrite(LED_PIN, LOW);
}

void initTopics() {
  topicSensorState = String(TOPIC_NS) + "/sensor/state";
  topicDeviceState = String(TOPIC_NS) + "/device/state";
  topicDeviceCmd   = String(TOPIC_NS) + "/device/cmd";
  topicSysOnline   = String(TOPIC_NS) + "/sys/online";

  // LED topic riêng biệt
  topicSubLed = String(TOPIC_NS) + "/led/cmd";
  topicPubLed = String(TOPIC_NS) + "/led/state";
}

void initWiFi() {
  Serial.printf("Connecting to WiFi: %s\n", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    Serial.print(".");
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("\n✅ WiFi connected! IP: %s\n", WiFi.localIP().toString().c_str());
  } else {
    Serial.println("\n❌ WiFi connection failed!");
  }
}

void initMQTT() {
  mqttClient.setServer(MQTT_HOST, MQTT_PORT);
  mqttClient.setCallback(onMqttMessage);
  connectMQTT();
}

// =============================================================================
// WIFI + MQTT HANDLING
// =============================================================================
void checkWiFi(unsigned long currentTime) {
  if (currentTime - lastWifiCheck < WIFI_RECONNECT_INTERVAL) return;
  lastWifiCheck = currentTime;

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi disconnected. Reconnecting...");
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  }
}

void checkMQTT(unsigned long currentTime) {
  if (currentTime - lastMqttCheck < MQTT_RECONNECT_INTERVAL) return;
  lastMqttCheck = currentTime;

  if (WiFi.status() == WL_CONNECTED && !mqttClient.connected()) {
    Serial.println("MQTT disconnected. Reconnecting...");
    connectMQTT();
  }
}

void connectMQTT() {
  if (WiFi.status() != WL_CONNECTED) return;

  String lwt = "{\"online\":false}";
  bool connected = mqttClient.connect(
    DEVICE_ID,
    nullptr,
    nullptr,
    topicSysOnline.c_str(),
    1,
    true,
    lwt.c_str()
  );

  if (connected) {
    Serial.println("✅ MQTT connected!");
    mqttClient.subscribe(topicDeviceCmd.c_str(), 1);
    mqttClient.subscribe(topicSubLed.c_str(), 1);  // Subscribe riêng cho LED
    publishOnlineStatus(true);
    publishDeviceState();
  } else {
    Serial.printf("❌ MQTT connection failed, state: %d\n", mqttClient.state());
  }
}

// =============================================================================
// MQTT MESSAGE HANDLER
// =============================================================================
void onMqttMessage(char* topic, byte* payload, unsigned int length) {
  String message = "";
  for (int i = 0; i < length; i++) message += (char)payload[i];
  message.trim();

  Serial.printf("📩 Received [%s]: %s\n", topic, message.c_str());

  if (String(topic) == topicDeviceCmd) {
    handleDeviceCommand(message);
  } 
  else if (String(topic) == topicSubLed) {
    // LED control via simple ON/OFF
    if (message.equalsIgnoreCase("ON")) {
      digitalWrite(LED_PIN, HIGH);
      ledState = true;
      mqttClient.publish(topicPubLed.c_str(), "LED ON");
      Serial.println("💡 LED turned ON");
    } else if (message.equalsIgnoreCase("OFF")) {
      digitalWrite(LED_PIN, LOW);
      ledState = false;
      mqttClient.publish(topicPubLed.c_str(), "LED OFF");
      Serial.println("💤 LED turned OFF");
    }
    publishDeviceState(); // cập nhật lại trạng thái tổng
  }
}

// =============================================================================
// DEVICE COMMAND (Dashboard JSON)
// =============================================================================
void handleDeviceCommand(String message) {
  unsigned long currentTime = millis();
  if (currentTime - lastCommandTime < COMMAND_DEBOUNCE_DELAY) return;
  lastCommandTime = currentTime;

  JsonDocument doc;
  if (deserializeJson(doc, message)) return;

  bool stateChanged = false;

  if (doc.containsKey("light")) {
    String cmd = doc["light"];
    lightState = (cmd == "on");
    digitalWrite(LIGHT_RELAY_PIN, lightState);
    stateChanged = true;
  }

  if (doc.containsKey("fan")) {
    String cmd = doc["fan"];
    fanState = (cmd == "on");
    digitalWrite(FAN_RELAY_PIN, fanState);
    stateChanged = true;
  }

  if (doc.containsKey("led")) {
    String cmd = doc["led"];
    ledState = (cmd == "on");
    digitalWrite(LED_PIN, ledState);
    stateChanged = true;
  }

  if (stateChanged) publishDeviceState();
}

// =============================================================================
// PUBLISH FUNCTIONS
// =============================================================================
void publishSensorData() {
  if (!mqttClient.connected()) return;

  float temperature = 25.0 + random(-10, 10) / 10.0;
  float humidity = 50.0 + random(-200, 200) / 10.0;

  JsonDocument doc;
  doc["temp_c"] = temperature;
  doc["hum_pct"] = humidity;
  doc["rssi"] = WiFi.RSSI();

  String payload;
  serializeJson(doc, payload);
  mqttClient.publish(topicSensorState.c_str(), payload.c_str());
}

void publishDeviceState() {
  if (!mqttClient.connected()) return;

  JsonDocument doc;
  doc["light"] = lightState ? "on" : "off";
  doc["fan"] = fanState ? "on" : "off";
  doc["led"] = ledState ? "on" : "off";
  doc["fw"] = FIRMWARE_VERSION;

  String payload;
  serializeJson(doc, payload);
  mqttClient.publish(topicDeviceState.c_str(), payload.c_str(), true);
}

void publishOnlineStatus(bool online) {
  if (!mqttClient.connected()) return;

  JsonDocument doc;
  doc["online"] = online;
  String payload;
  serializeJson(doc, payload);

  mqttClient.publish(topicSysOnline.c_str(), payload.c_str(), true);
}
