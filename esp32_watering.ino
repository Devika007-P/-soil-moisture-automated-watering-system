#include <WiFi.h>
#include <PubSubClient.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>

const char* WIFI_SSID = "Galaxy A16 5G 2655";
const char* WIFI_PASS = "s77nwtf9h9svyaf";
const char* BROKER    = "broker.hivemq.com";
const char* PREFIX    = "auto@123";            
const int  SENSOR_PIN = 36;      
const int  RELAY_PIN  = 26;
const bool RELAY_ACTIVE_LOW = false;   

const int AIR_VALUE   = 2500;    
const int WATER_VALUE =950;    
const int LOW_PCT  = 32;        
const int HIGH_PCT = 71;        

const unsigned long MAX_RUN_MS = 2UL * 60 * 1000;    
const unsigned long REST_MS    = 5000U;   


const char* SHEETS_URL = "https://script.google.com/macros/s/AKfycbxD65w1QHc3lZMkRJzPsw93mZ8Cxc3p5QGEphulLZVVkbz8eacWqiWsiKh25xiZRqpSgQ/exec";  
const char* SHEETS_KEY = "abcd";    
const unsigned long LOG_MS = 5UL * 60 * 1000;   


WiFiClient net;
PubSubClient mqtt(net);

int moisture = 0, rawVal = 0;
bool autoMode = true, pumpOn = false;
unsigned long pumpStart = 0, pumpStop = 0, lastRead = 0, lastPub = 0, lastTry = 0, lastWifi = 0, lastLog = 0;
bool logNow = true;

String topic(const char* s) { return String(PREFIX) + "/" + s; }

void publishState() {
  char buf[100];
  snprintf(buf, sizeof buf, "{\"m\":%d,\"raw\":%d,\"pump\":%d,\"auto\":%d,\"lo\":%d,\"hi\":%d}",
           moisture, rawVal, pumpOn, autoMode, LOW_PCT, HIGH_PCT);
  mqtt.publish(topic("telemetry").c_str(), buf, true);
  lastPub = millis();
}

void setPump(bool on) {
  if (on == pumpOn) return;
  pumpOn = on;
  if (RELAY_ACTIVE_LOW) {
    if (on) {
      pinMode(RELAY_PIN, OUTPUT);
      digitalWrite(RELAY_PIN, LOW);   
    } else {
      digitalWrite(RELAY_PIN, LOW);   
      pinMode(RELAY_PIN, INPUT);     
    }
  } else {
    pinMode(RELAY_PIN, OUTPUT);
    digitalWrite(RELAY_PIN, on ? HIGH : LOW);
  }
  if (on) pumpStart = millis(); else pumpStop = millis();
  Serial.println(on ? "Pump ON" : "Pump OFF");
  logNow = true;
  if (mqtt.connected()) publishState();
}

void onMessage(char* t, byte* p, unsigned int len) {
  String top = t, v;
  for (unsigned int i = 0; i < len; i++) v += (char)p[i];
  Serial.println("MQTT " + top + " = " + v);
  if (top == topic("cmd/mode")) {
    autoMode = (v == "AUTO");
    setPump(false);             
    publishState();
  } else if (top == topic("cmd/pump") && !autoMode) {
    setPump(v == "ON");
  }
}

int readMoisture() {
  long sum = 0;
  for (int i = 0; i < 10; i++) { sum += analogRead(SENSOR_PIN); delay(5); }
  rawVal = sum / 10;
  return constrain(map(rawVal, AIR_VALUE, WATER_VALUE, 0, 100), 0, 100);
}

void keepWifi() {
  if (WiFi.status() == WL_CONNECTED || millis() - lastWifi < 15000) return;
  lastWifi = millis();
  Serial.println("Connecting to WiFi...");
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASS);
}

void keepMqtt() {
  if (WiFi.status() != WL_CONNECTED || mqtt.connected() || millis() - lastTry < 5000) return;
  lastTry = millis();
  String id = "esp32-" + String((uint32_t)ESP.getEfuseMac(), HEX);
  // last-will message marks the device offline on the dashboard if it drops
  if (mqtt.connect(id.c_str(), nullptr, nullptr, topic("status").c_str(), 0, true, "offline")) {
    Serial.println("MQTT connected");
    mqtt.publish(topic("status").c_str(), "online", true);
    mqtt.subscribe(topic("cmd/#").c_str());
    publishState();
  } else {
    Serial.printf("MQTT failed, rc=%d\n", mqtt.state());
  }
}

void logToSheet() {
  lastLog = millis(); logNow = false;
  if (strlen(SHEETS_URL) == 0) return;
  WiFiClientSecure client;
  client.setInsecure();                          
  HTTPClient http;
  http.setTimeout(3000);
  http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);  
  String url = String(SHEETS_URL) + "?key=" + SHEETS_KEY + "&m=" + moisture + "&raw=" + rawVal +
               "&pump=" + (pumpOn ? 1 : 0) + "&auto=" + (autoMode ? 1 : 0);
  if (http.begin(client, url)) {
    int code = http.GET();
    Serial.printf("Sheets log: HTTP %d\n", code);
    http.end();
  }
}

void setup() {
  Serial.begin(115200);
  if (RELAY_ACTIVE_LOW) {
    digitalWrite(RELAY_PIN, LOW);    
    pinMode(RELAY_PIN, INPUT);        
  } else {
    pinMode(RELAY_PIN, OUTPUT);
    digitalWrite(RELAY_PIN, LOW);
  }
  analogReadResolution(12);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  mqtt.setServer(BROKER, 1883);
  mqtt.setCallback(onMessage);
  moisture = readMoisture();
}

void loop() {
  keepWifi();
  keepMqtt();
  mqtt.loop();

  if (millis() - lastRead > 2000) {
    lastRead = millis();
    moisture = readMoisture();
    Serial.printf("raw=%d moisture=%d%% mode=%s pump=%s\n", rawVal, moisture,
                  autoMode ? "auto" : "manual", pumpOn ? "on" : "off");

    if (autoMode) {
      if (!pumpOn && moisture < LOW_PCT && (pumpStop == 0 || millis() - pumpStop > REST_MS)) setPump(true);
      if (pumpOn && moisture >= HIGH_PCT) setPump(false);
    }
    if (pumpOn && millis() - pumpStart > MAX_RUN_MS) setPump(false);   
  }

  if (mqtt.connected() && millis() - lastPub > 5000) publishState();

  if (WiFi.status() == WL_CONNECTED && (logNow || millis() - lastLog > LOG_MS)) logToSheet();
}
