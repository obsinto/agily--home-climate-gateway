#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <PubSubClient.h>
#include "ATC_MiThermometer.h"

#if __has_include("secrets.h")
#include "secrets.h"
#endif

#ifndef WIFI_SSID
#error "Configure WIFI_SSID em src/secrets.h. Copie src/secrets.example.h para src/secrets.h."
#endif

#ifndef WIFI_PASS
#error "Configure WIFI_PASS em src/secrets.h. Copie src/secrets.example.h para src/secrets.h."
#endif

#ifndef MQTT_HOST
#error "Configure MQTT_HOST em src/secrets.h. Copie src/secrets.example.h para src/secrets.h."
#endif

#ifndef MQTT_PORT
#define MQTT_PORT 1883
#endif

#ifndef MQTT_USER
#error "Configure MQTT_USER em src/secrets.h. Copie src/secrets.example.h para src/secrets.h."
#endif

#ifndef MQTT_PASS
#error "Configure MQTT_PASS em src/secrets.h. Copie src/secrets.example.h para src/secrets.h."
#endif

// MACs dos termômetros em minúsculo
#define STUDIO_MAC  "a4:c1:38:4b:a3:fe"
#define BEDROOM_MAC "a4:c1:38:8c:91:2f"

// Tópicos MQTT
#define MQTT_BASE_TOPIC "agily/gateway-itagi"

#define STUDIO_TOPIC_BASE  MQTT_BASE_TOPIC "/studio"
#define BEDROOM_TOPIC_BASE MQTT_BASE_TOPIC "/bedroom"

#define MQTT_STATUS_TOPIC MQTT_BASE_TOPIC "/status"
#define STUDIO_AVAILABILITY_TOPIC  STUDIO_TOPIC_BASE "/availability"
#define BEDROOM_AVAILABILITY_TOPIC BEDROOM_TOPIC_BASE "/availability"

// Tópicos Switch Virtual Bedroom
#define MQTT_BEDROOM_HUMIDITY_HIGH_STATE_TOPIC MQTT_BASE_TOPIC "/bedroom/humidity_high/state"
#define MQTT_BEDROOM_HUMIDITY_HIGH_SET_TOPIC   MQTT_BASE_TOPIC "/bedroom/humidity_high/set"
#define MQTT_BEDROOM_TEMPERATURE_HIGH_STATE_TOPIC MQTT_BASE_TOPIC "/bedroom/temperature_high/state"
#define MQTT_BEDROOM_TEMPERATURE_HIGH_SET_TOPIC   MQTT_BASE_TOPIC "/bedroom/temperature_high/set"
#define MQTT_BEDROOM_TEMPERATURE_LOW_STATE_TOPIC  MQTT_BASE_TOPIC "/bedroom/temperature_low/state"
#define MQTT_BEDROOM_TEMPERATURE_LOW_SET_TOPIC    MQTT_BASE_TOPIC "/bedroom/temperature_low/set"

// Tópicos Switch Virtual Studio
#define MQTT_STUDIO_HUMIDITY_HIGH_STATE_TOPIC  MQTT_BASE_TOPIC "/studio/humidity_high/state"
#define MQTT_STUDIO_HUMIDITY_HIGH_SET_TOPIC    MQTT_BASE_TOPIC "/studio/humidity_high/set"
#define MQTT_STUDIO_TEMPERATURE_HIGH_STATE_TOPIC MQTT_BASE_TOPIC "/studio/temperature_high/state"
#define MQTT_STUDIO_TEMPERATURE_HIGH_SET_TOPIC   MQTT_BASE_TOPIC "/studio/temperature_high/set"
#define MQTT_STUDIO_TEMPERATURE_LOW_STATE_TOPIC  MQTT_BASE_TOPIC "/studio/temperature_low/state"
#define MQTT_STUDIO_TEMPERATURE_LOW_SET_TOPIC    MQTT_BASE_TOPIC "/studio/temperature_low/set"

std::vector<std::string> knownBLEAddresses = {
  STUDIO_MAC,
  BEDROOM_MAC
};

ATC_MiThermometer miThermometer(knownBLEAddresses);

// Servidor web local na porta 80
WebServer server(80);

// Cliente MQTT
WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);

// Tempo de scan BLE em segundos
const int scanTime = 15;

// Intervalo entre ciclos de leitura/envio
const unsigned long sendInterval = 60 * 1000;

// Força envio dos sensores mesmo sem mudança depois desse tempo
const unsigned long forceSendInterval = 10 * 60 * 1000;

// Considera a leitura indisponível depois de ciclos seguidos sem encontrar o sensor.
const unsigned long sensorStaleInterval = 3 * sendInterval;

// Mudança mínima para considerar que vale enviar novamente ao MQTT
const float minTemperatureChange = 0.2;
const float minHumidityChange = 1.0;

// Regras dos switches virtuais de umidade alta
const float bedroomHumidityHighOn = 60.0;
const float bedroomHumidityHighOff = 55.0;

const float studioHumidityHighOn = 60.0;
const float studioHumidityHighOff = 55.0;

// Regras dos switches virtuais de temperatura para automação do ar-condicionado
// Alta: liga acima do limite On e só desliga abaixo do limite Off.
// Baixa: liga abaixo do limite On e só desliga acima do limite Off.
const float bedroomTemperatureHighOn = 27.5;
const float bedroomTemperatureHighOff = 25.5;
const float bedroomTemperatureLowOn = 22.0;
const float bedroomTemperatureLowOff = 23.0;

const float studioTemperatureHighOn = 27.5;
const float studioTemperatureHighOff = 25.5;
const float studioTemperatureLowOn = 22.0;
const float studioTemperatureLowOff = 23.0;

unsigned long lastSend = 0;

// Estado atual dos alertas virtuais
bool bedroomHumidityHighState = false;
bool studioHumidityHighState = false;
bool bedroomTemperatureHighState = false;
bool bedroomTemperatureLowState = false;
bool studioTemperatureHighState = false;
bool studioTemperatureLowState = false;

String lastStudioSendStatus = "Ainda não enviado";
String lastBedroomSendStatus = "Ainda não enviado";

String lastBedroomHumiditySwitchStatus = "Ainda não atualizado";
String lastStudioHumiditySwitchStatus = "Ainda não atualizado";
String lastBedroomTemperatureHighSwitchStatus = "Ainda não atualizado";
String lastBedroomTemperatureLowSwitchStatus = "Ainda não atualizado";
String lastStudioTemperatureHighSwitchStatus = "Ainda não atualizado";
String lastStudioTemperatureLowSwitchStatus = "Ainda não atualizado";

String lastBleStatus = "Ainda não escaneado";
String lastMqttStatus = "Ainda não conectado";

struct ThermometerData {
  float temperature = NAN;
  float humidity = NAN;
  int battery = -1;
  int rssi = 0;
  bool valid = false;
  bool online = false;
  unsigned long lastReadMillis = 0;

  float lastSentTemperature = NAN;
  float lastSentHumidity = NAN;
  unsigned long lastSentMillis = 0;
  String lastPublishedAvailability = "";
};

ThermometerData studio;
ThermometerData bedroom;

bool publishMqtt(const char *topic, const String &payload, bool retained);

String formatFloat(float value, int decimals = 1) {
  if (isnan(value)) {
    return "--";
  }

  return String(value, decimals);
}

String formatLastTime(unsigned long timestampMillis) {
  if (timestampMillis == 0) {
    return "Nunca";
  }

  unsigned long secondsAgo = (millis() - timestampMillis) / 1000;

  if (secondsAgo < 60) {
    return String(secondsAgo) + "s atrás";
  }

  unsigned long minutesAgo = secondsAgo / 60;

  if (minutesAgo < 60) {
    return String(minutesAgo) + "min atrás";
  }

  unsigned long hoursAgo = minutesAgo / 60;
  return String(hoursAgo) + "h atrás";
}

bool shouldSendToMqtt(ThermometerData &data) {
  if (!data.online || !data.valid || isnan(data.temperature) || isnan(data.humidity)) {
    return false;
  }

  if (isnan(data.lastSentTemperature) || isnan(data.lastSentHumidity)) {
    return true;
  }

  float temperatureDiff = abs(data.temperature - data.lastSentTemperature);
  float humidityDiff = abs(data.humidity - data.lastSentHumidity);

  if (temperatureDiff >= minTemperatureChange) {
    return true;
  }

  if (humidityDiff >= minHumidityChange) {
    return true;
  }

  if (millis() - data.lastSentMillis >= forceSendInterval) {
    return true;
  }

  return false;
}

bool isSensorStale(const ThermometerData &data) {
  if (!data.valid || data.lastReadMillis == 0) {
    return true;
  }

  return millis() - data.lastReadMillis > sensorStaleInterval;
}

void refreshSensorOnlineState(ThermometerData &data) {
  data.online = !isSensorStale(data);
}

bool publishSensorAvailability(const char *availabilityTopic, ThermometerData &data, bool online) {
  const String availability = online ? "online" : "offline";

  if (data.lastPublishedAvailability == availability) {
    return true;
  }

  bool success = publishMqtt(availabilityTopic, availability, true);

  if (success) {
    data.lastPublishedAvailability = availability;
  }

  return success;
}

void holdSwitchForUnavailableSensor(
  const char *label,
  bool state,
  const char *measurementLabel,
  float lastValue,
  bool hasLastValue,
  String &status
) {
  // Alertas são derivados do sensor. Sem leitura recente, não publique OFF.
  status = hasLastValue
    ? "Sensor sem leitura recente; mantendo " + String(state ? "ON" : "OFF")
    : "Sem leitura válida; mantendo " + String(state ? "ON" : "OFF");

  if (hasLastValue) {
    status += " (última " + String(measurementLabel) + ": " + String(lastValue, 1) + ")";
  }

  Serial.printf(
    hasLastValue
      ? "[Alerta %s] Sensor sem leitura recente. Mantendo %s sem publicar novo estado"
      : "[Alerta %s] Sem leitura válida. Mantendo %s sem publicar novo estado",
    label,
    state ? "ON" : "OFF"
  );

  if (hasLastValue) {
    Serial.printf("; última %s %.1f", measurementLabel, lastValue);
  }

  Serial.println(".");
}

bool publishMqtt(const char *topic, const String &payload, bool retained = true) {
  if (!mqttClient.connected()) {
    return false;
  }

  Serial.printf("[MQTT] Publicando em %s: %s\n", topic, payload.c_str());

  bool success = mqttClient.publish(topic, payload.c_str(), retained);

  if (!success) {
    Serial.printf("[MQTT] Falha ao publicar em %s\n", topic);
  }

  return success;
}

void handleAutomaticSwitchSetCommand(
  const String &topic,
  const char *setTopic,
  String &status,
  const String &label,
  const String &message
) {
  if (topic != String(setTopic)) {
    return;
  }

  // Estes switches são alertas automáticos; comandos /set não podem sobrescrever o sensor.
  status = "Comando manual ignorado; alerta calculado pelo sensor";
  Serial.printf(
    "[Switch %s] Comando manual ignorado (%s). Estado calculado pelo sensor.\n",
    label.c_str(),
    message.c_str()
  );
}

void mqttCallback(char *topic, byte *payload, unsigned int length) {
  String message = "";

  for (unsigned int i = 0; i < length; i++) {
    message += (char)payload[i];
  }

  message.trim();
  message.toUpperCase();

  Serial.printf("[MQTT] Mensagem recebida em %s: %s\n", topic, message.c_str());

  String receivedTopic = String(topic);

  handleAutomaticSwitchSetCommand(receivedTopic, MQTT_BEDROOM_HUMIDITY_HIGH_SET_TOPIC, lastBedroomHumiditySwitchStatus, "Umidade Alta Bedroom", message);
  handleAutomaticSwitchSetCommand(receivedTopic, MQTT_BEDROOM_TEMPERATURE_HIGH_SET_TOPIC, lastBedroomTemperatureHighSwitchStatus, "Temperatura Alta Bedroom", message);
  handleAutomaticSwitchSetCommand(receivedTopic, MQTT_BEDROOM_TEMPERATURE_LOW_SET_TOPIC, lastBedroomTemperatureLowSwitchStatus, "Temperatura Baixa Bedroom", message);

  handleAutomaticSwitchSetCommand(receivedTopic, MQTT_STUDIO_HUMIDITY_HIGH_SET_TOPIC, lastStudioHumiditySwitchStatus, "Umidade Alta Studio", message);
  handleAutomaticSwitchSetCommand(receivedTopic, MQTT_STUDIO_TEMPERATURE_HIGH_SET_TOPIC, lastStudioTemperatureHighSwitchStatus, "Temperatura Alta Studio", message);
  handleAutomaticSwitchSetCommand(receivedTopic, MQTT_STUDIO_TEMPERATURE_LOW_SET_TOPIC, lastStudioTemperatureLowSwitchStatus, "Temperatura Baixa Studio", message);
}

bool reconnectMqtt() {
  if (mqttClient.connected()) {
    return true;
  }

  Serial.print("[MQTT] Conectando ao broker ");

  Serial.print(MQTT_HOST);
  Serial.print(":");
  Serial.println(MQTT_PORT);

  String clientId = "esp32-gateway-itagi-";
  clientId += String((uint32_t)ESP.getEfuseMac(), HEX);

  bool connected = mqttClient.connect(
    clientId.c_str(),
    MQTT_USER,
    MQTT_PASS,
    MQTT_STATUS_TOPIC,
    1,
    true,
    "offline"
  );

  if (connected) {
    Serial.println("[MQTT] Conectado");

    lastMqttStatus = "Conectado";

    publishMqtt(MQTT_STATUS_TOPIC, "online", true);

    mqttClient.subscribe(MQTT_BEDROOM_HUMIDITY_HIGH_SET_TOPIC);
    mqttClient.subscribe(MQTT_BEDROOM_TEMPERATURE_HIGH_SET_TOPIC);
    mqttClient.subscribe(MQTT_BEDROOM_TEMPERATURE_LOW_SET_TOPIC);

    mqttClient.subscribe(MQTT_STUDIO_HUMIDITY_HIGH_SET_TOPIC);
    mqttClient.subscribe(MQTT_STUDIO_TEMPERATURE_HIGH_SET_TOPIC);
    mqttClient.subscribe(MQTT_STUDIO_TEMPERATURE_LOW_SET_TOPIC);

    Serial.println("[MQTT] Inscrito nos tópicos de comando dos switches virtuais (SET).");

    return true;
  }

  Serial.print("[MQTT] Falha ao conectar. Código: ");
  Serial.println(mqttClient.state());

  lastMqttStatus = "Falha ao conectar. Código: " + String(mqttClient.state());

  return false;
}

String renderSensorCard(const String &title, const ThermometerData &data, const String &sendStatus) {
  String html = "";

  html += "<div class='card'>";
  html += "<h2>" + title + "</h2>";

  if (data.valid) {
    html += "<p><strong>Temperatura:</strong> " + formatFloat(data.temperature, 1) + " °C</p>";
    html += "<p><strong>Umidade:</strong> " + formatFloat(data.humidity, 1) + " %</p>";
    html += "<p><strong>Bateria:</strong> " + String(data.battery) + " %</p>";
    html += "<p><strong>RSSI:</strong> " + String(data.rssi) + " dBm</p>";
    html += "<p><strong>Última leitura:</strong> " + formatLastTime(data.lastReadMillis) + "</p>";
    html += "<p><strong>Último envio aceito:</strong> " + formatLastTime(data.lastSentMillis) + "</p>";
  } else {
    html += "<p class='warn'>Sem leitura válida ainda.</p>";
  }

  html += "<p><strong>Status do último envio:</strong> " + sendStatus + "</p>";
  html += "</div>";

  return html;
}

void handleRoot() {
  String html = "";

  html += "<!DOCTYPE html>";
  html += "<html lang='pt-BR'>";
  html += "<head>";
  html += "<meta charset='UTF-8'>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<meta http-equiv='refresh' content='10'>";
  html += "<title>Gateway Itagi</title>";

  html += "<style>";
  html += "body{font-family:Arial,sans-serif;background:#111;color:#eee;margin:0;padding:20px;}";
  html += "h1{font-size:26px;margin-bottom:8px;}";
  html += ".subtitle{color:#aaa;margin-bottom:20px;}";
  html += ".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(260px,1fr));gap:16px;}";
  html += ".card{background:#1c1c1c;border:1px solid #333;border-radius:14px;padding:16px;box-shadow:0 4px 14px rgba(0,0,0,.35);}";
  html += ".card h2{margin-top:0;color:#fff;}";
  html += "p{font-size:16px;line-height:1.45;margin-bottom:8px;}";
  html += ".ok{color:#78ff9a;}";
  html += ".bad{color:#ff7777;}";
  html += ".warn{color:#ffd166;}";
  html += ".footer{margin-top:20px;color:#777;font-size:13px;}";
  html += ".divider{border-top:1px solid #333;margin: 16px 0;}";
  html += "</style>";

  html += "</head>";
  html += "<body>";

  html += "<h1>Gateway Itagi</h1>";
  html += "<div class='subtitle'>ESP32 + Termômetros BLE + MQTT</div>";

  html += "<div class='card'>";
  html += "<p><strong>Wi-Fi:</strong> ";
  html += WiFi.status() == WL_CONNECTED ? "<span class='ok'>conectado</span>" : "<span class='bad'>desconectado</span>";
  html += "</p>";

  html += "<p><strong>IP:</strong> " + WiFi.localIP().toString() + "</p>";

  html += "<p><strong>MQTT:</strong> ";
  html += mqttClient.connected() ? "<span class='ok'>conectado</span>" : "<span class='bad'>desconectado</span>";
  html += "</p>";

  html += "<p><strong>Broker MQTT:</strong> ";
  html += String(MQTT_HOST) + ":" + String(MQTT_PORT);
  html += "</p>";

  html += "<p><strong>Status MQTT:</strong> " + lastMqttStatus + "</p>";
  html += "<p><strong>BLE:</strong> " + lastBleStatus + "</p>";
  
  html += "<div class='divider'></div>";

  // Alerta Quarto
  html += "<p><strong>Umidade Alta Bedroom:</strong> ";
  html += bedroomHumidityHighState ? "<span class='bad'>ON</span>" : "<span class='ok'>OFF</span>";
  html += "</p>";
  html += "<p><strong>Status do alerta (Bedroom):</strong> " + lastBedroomHumiditySwitchStatus + "</p>";

  html += "<p><strong>Temperatura Alta Bedroom:</strong> ";
  html += bedroomTemperatureHighState ? "<span class='bad'>ON</span>" : "<span class='ok'>OFF</span>";
  html += "</p>";
  html += "<p><strong>Status temp. alta (Bedroom):</strong> " + lastBedroomTemperatureHighSwitchStatus + "</p>";

  html += "<p><strong>Temperatura Baixa Bedroom:</strong> ";
  html += bedroomTemperatureLowState ? "<span class='warn'>ON</span>" : "<span class='ok'>OFF</span>";
  html += "</p>";
  html += "<p><strong>Status temp. baixa (Bedroom):</strong> " + lastBedroomTemperatureLowSwitchStatus + "</p>";

  html += "<br>";

  // Alerta Estúdio
  html += "<p><strong>Umidade Alta Studio:</strong> ";
  html += studioHumidityHighState ? "<span class='bad'>ON</span>" : "<span class='ok'>OFF</span>";
  html += "</p>";
  html += "<p><strong>Status do alerta (Studio):</strong> " + lastStudioHumiditySwitchStatus + "</p>";

  html += "<p><strong>Temperatura Alta Studio:</strong> ";
  html += studioTemperatureHighState ? "<span class='bad'>ON</span>" : "<span class='ok'>OFF</span>";
  html += "</p>";
  html += "<p><strong>Status temp. alta (Studio):</strong> " + lastStudioTemperatureHighSwitchStatus + "</p>";

  html += "<p><strong>Temperatura Baixa Studio:</strong> ";
  html += studioTemperatureLowState ? "<span class='warn'>ON</span>" : "<span class='ok'>OFF</span>";
  html += "</p>";
  html += "<p><strong>Status temp. baixa (Studio):</strong> " + lastStudioTemperatureLowSwitchStatus + "</p>";

  html += "<div class='divider'></div>";

  html += "<p><strong>Próximo ciclo de leitura:</strong> ";
  unsigned long elapsed = millis() - lastSend;
  if (elapsed >= sendInterval) {
    html += "agora";
  } else {
    html += String((sendInterval - elapsed) / 1000) + "s";
  }
  html += "</p>";
  html += "</div>";

  html += "<br>";

  html += "<div class='grid'>";
  html += renderSensorCard("Studio", studio, lastStudioSendStatus);
  html += renderSensorCard("Bedroom", bedroom, lastBedroomSendStatus);
  html += "</div>";

  html += "<div class='footer'>";
  html += "A página atualiza automaticamente a cada 10 segundos.";
  html += "</div>";

  html += "</body>";
  html += "</html>";

  server.send(200, "text/html", html);
}

void setupWebServer() {
  server.on("/", handleRoot);
  server.begin();

  Serial.print("[Web] Servidor iniciado em: http://");
  Serial.println(WiFi.localIP());
}

void setupWiFi() {
  Serial.print("[WiFi] Conectando");

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  while (WiFi.status() != WL_CONNECTED) {
    Serial.print(".");
    delay(500);
  }

  Serial.println();
  Serial.print("[WiFi] Conectado. IP: ");
  Serial.println(WiFi.localIP());
}

void setupMqtt() {
  mqttClient.setServer(MQTT_HOST, MQTT_PORT);
  mqttClient.setCallback(mqttCallback);
  mqttClient.setKeepAlive(60);
  mqttClient.setSocketTimeout(15);

  reconnectMqtt();
}

bool readThermometers() {
  Serial.println("[BLE] Procurando termômetros...");

  miThermometer.resetData();

  unsigned found = miThermometer.getData(scanTime);

  Serial.print("[BLE] Dispositivos encontrados: ");
  Serial.println(found);

  lastBleStatus = "Dispositivos encontrados: " + String(found);

  bool gotAnyValidData = false;

  for (int i = 0; i < miThermometer.data.size(); i++) {
    if (!miThermometer.data[i].valid) {
      continue;
    }

    float temperature = miThermometer.data[i].temperature / 100.0;
    float humidity = miThermometer.data[i].humidity / 100.0;
    int battery = miThermometer.data[i].batt_level;
    int rssi = miThermometer.data[i].rssi;

    Serial.println();
    Serial.printf("[BLE] Sensor %d: %s\n", i, knownBLEAddresses[i].c_str());
    Serial.printf("[BLE] Temperatura: %.2f °C\n", temperature);
    Serial.printf("[BLE] Umidade: %.2f %%\n", humidity);
    Serial.printf("[BLE] Bateria: %d %%\n", battery);
    Serial.printf("[BLE] RSSI: %d dBm\n", rssi);
    Serial.println();

    if (knownBLEAddresses[i] == STUDIO_MAC) {
      studio.temperature = temperature;
      studio.humidity = humidity;
      studio.battery = battery;
      studio.rssi = rssi;
      studio.valid = true;
      studio.online = true;
      studio.lastReadMillis = millis();
      gotAnyValidData = true;
    }

    if (knownBLEAddresses[i] == BEDROOM_MAC) {
      bedroom.temperature = temperature;
      bedroom.humidity = humidity;
      bedroom.battery = battery;
      bedroom.rssi = rssi;
      bedroom.valid = true;
      bedroom.online = true;
      bedroom.lastReadMillis = millis();
      gotAnyValidData = true;
    }
  }

  miThermometer.clearScanResults();

  if (!gotAnyValidData) {
    Serial.println("[BLE] Nenhum dado válido dos termômetros.");
    lastBleStatus = "Nenhum dado válido no último scan";
  }

  return gotAnyValidData;
}

bool publishSensorData(const char *label, const char *baseTopic, const char *availabilityTopic, ThermometerData &data) {
  if (!mqttClient.connected()) {
    Serial.printf("[MQTT] Não conectado. Não vou enviar %s agora.\n", label);
    return false;
  }

  refreshSensorOnlineState(data);

  if (!data.online) {
    Serial.printf("[MQTT] Sensor %s offline ou sem leitura recente.\n", label);
    return publishSensorAvailability(availabilityTopic, data, false);
  }

  if (!data.valid || isnan(data.temperature) || isnan(data.humidity)) {
    Serial.printf("[MQTT] Sem leitura válida para %s.\n", label);
    return publishSensorAvailability(availabilityTopic, data, false);
  }

  if (!shouldSendToMqtt(data)) {
    Serial.printf(
      "[MQTT] %s sem mudança relevante. Não vou enviar agora.\n",
      label
    );

    return publishSensorAvailability(availabilityTopic, data, true);
  }

  Serial.printf(
    "[MQTT] Enviando %s: %.1f °C / %.1f %%\n",
    label,
    data.temperature,
    data.humidity
  );

  bool ok = true;

  ok &= publishMqtt((String(baseTopic) + "/temperature").c_str(), String(data.temperature, 1), true);
  ok &= publishMqtt((String(baseTopic) + "/humidity").c_str(), String(data.humidity, 1), true);
  ok &= publishMqtt((String(baseTopic) + "/battery").c_str(), String(data.battery), true);
  ok &= publishMqtt((String(baseTopic) + "/rssi").c_str(), String(data.rssi), true);
  ok &= publishMqtt((String(baseTopic) + "/last_seen_ms").c_str(), String(millis()), true);
  ok &= publishSensorAvailability(availabilityTopic, data, true);

  if (ok) {
    data.lastSentTemperature = data.temperature;
    data.lastSentHumidity = data.humidity;
    data.lastSentMillis = millis();

    Serial.printf("[MQTT] %s enviado com sucesso.\n", label);
  } else {
    Serial.printf("[MQTT] Falha ao enviar %s.\n", label);
  }

  return ok;
}

void updateBedroomHumiditySwitch() {
  if (!mqttClient.connected()) {
    Serial.println("[Alerta Bedroom] MQTT desconectado. Não vou atualizar alerta agora.");
    return;
  }

  refreshSensorOnlineState(bedroom);

  if (!bedroom.valid || isnan(bedroom.humidity)) {
    holdSwitchForUnavailableSensor(
      "Umidade Alta Bedroom",
      bedroomHumidityHighState,
      "umidade",
      bedroom.humidity,
      false,
      lastBedroomHumiditySwitchStatus
    );
    return;
  }

  if (!bedroom.online) {
    holdSwitchForUnavailableSensor(
      "Umidade Alta Bedroom",
      bedroomHumidityHighState,
      "umidade",
      bedroom.humidity,
      true,
      lastBedroomHumiditySwitchStatus
    );
    return;
  }

  bool newState = bedroomHumidityHighState;

  // Liga quando passar de 60%
  if (!bedroomHumidityHighState && bedroom.humidity > bedroomHumidityHighOn) {
    newState = true;
  }

  // Desliga quando cair abaixo de 55%
  if (bedroomHumidityHighState && bedroom.humidity < bedroomHumidityHighOff) {
    newState = false;
  }

  if (newState == bedroomHumidityHighState) {
    Serial.printf(
      "[Alerta Bedroom] Umidade %.1f%%. Estado mantido: %s\n",
      bedroom.humidity,
      bedroomHumidityHighState ? "ON" : "OFF"
    );

    lastBedroomHumiditySwitchStatus = bedroomHumidityHighState
      ? "Mantido ON"
      : "Mantido OFF";

    publishMqtt(
      MQTT_BEDROOM_HUMIDITY_HIGH_STATE_TOPIC,
      bedroomHumidityHighState ? "ON" : "OFF",
      true
    );

    return;
  }

  bedroomHumidityHighState = newState;

  Serial.printf(
    "[Alerta Bedroom] Umidade %.1f%%. Alterando alerta para %s...\n",
    bedroom.humidity,
    bedroomHumidityHighState ? "ON" : "OFF"
  );

  bool success = publishMqtt(
    MQTT_BEDROOM_HUMIDITY_HIGH_STATE_TOPIC,
    bedroomHumidityHighState ? "ON" : "OFF",
    true
  );

  if (success) {
    lastBedroomHumiditySwitchStatus = bedroomHumidityHighState
      ? "Ligado por umidade acima de 60%"
      : "Desligado por umidade abaixo de 55%";

    Serial.printf(
      "[Alerta Bedroom] Atualizado com sucesso: %s\n",
      bedroomHumidityHighState ? "ON" : "OFF"
    );
  } else {
    lastBedroomHumiditySwitchStatus = "Falha ao atualizar alerta";
    Serial.println("[Alerta Bedroom] Falha ao atualizar via MQTT.");
  }
}

void updateStudioHumiditySwitch() {
  if (!mqttClient.connected()) {
    Serial.println("[Alerta Studio] MQTT desconectado. Não vou atualizar alerta agora.");
    return;
  }

  refreshSensorOnlineState(studio);

  if (!studio.valid || isnan(studio.humidity)) {
    holdSwitchForUnavailableSensor(
      "Umidade Alta Studio",
      studioHumidityHighState,
      "umidade",
      studio.humidity,
      false,
      lastStudioHumiditySwitchStatus
    );
    return;
  }

  if (!studio.online) {
    holdSwitchForUnavailableSensor(
      "Umidade Alta Studio",
      studioHumidityHighState,
      "umidade",
      studio.humidity,
      true,
      lastStudioHumiditySwitchStatus
    );
    return;
  }

  bool newState = studioHumidityHighState;

  // Liga quando passar do limite superior (60%)
  if (!studioHumidityHighState && studio.humidity > studioHumidityHighOn) {
    newState = true;
  }

  // Desliga quando cair abaixo do limite inferior (55%)
  if (studioHumidityHighState && studio.humidity < studioHumidityHighOff) {
    newState = false;
  }

  if (newState == studioHumidityHighState) {
    Serial.printf(
      "[Alerta Studio] Umidade %.1f%%. Estado mantido: %s\n",
      studio.humidity,
      studioHumidityHighState ? "ON" : "OFF"
    );

    lastStudioHumiditySwitchStatus = studioHumidityHighState
      ? "Mantido ON"
      : "Mantido OFF";

    publishMqtt(
      MQTT_STUDIO_HUMIDITY_HIGH_STATE_TOPIC,
      studioHumidityHighState ? "ON" : "OFF",
      true
    );

    return;
  }

  studioHumidityHighState = newState;

  Serial.printf(
    "[Alerta Studio] Umidade %.1f%%. Alterando alerta para %s...\n",
    studio.humidity,
    studioHumidityHighState ? "ON" : "OFF"
  );

  bool success = publishMqtt(
    MQTT_STUDIO_HUMIDITY_HIGH_STATE_TOPIC,
    studioHumidityHighState ? "ON" : "OFF",
    true
  );

  if (success) {
    lastStudioHumiditySwitchStatus = studioHumidityHighState
      ? "Ligado por umidade acima de 60%"
      : "Desligado por umidade abaixo de 55%";

    Serial.printf(
      "[Alerta Studio] Atualizado com sucesso: %s\n",
      studioHumidityHighState ? "ON" : "OFF"
    );
  } else {
    lastStudioHumiditySwitchStatus = "Falha ao atualizar alerta";
    Serial.println("[Alerta Studio] Falha ao atualizar via MQTT.");
  }
}


void updateTemperatureHighSwitch(
  const char *label,
  ThermometerData &data,
  bool &state,
  float onThreshold,
  float offThreshold,
  const char *stateTopic,
  String &status
) {
  if (!mqttClient.connected()) {
    Serial.printf("[Alerta %s] MQTT desconectado. Não vou atualizar alerta agora.\n", label);
    return;
  }

  refreshSensorOnlineState(data);

  if (!data.valid || isnan(data.temperature)) {
    holdSwitchForUnavailableSensor(label, state, "temperatura", data.temperature, false, status);
    return;
  }

  if (!data.online) {
    holdSwitchForUnavailableSensor(label, state, "temperatura", data.temperature, true, status);
    return;
  }

  bool newState = state;

  if (!state && data.temperature > onThreshold) {
    newState = true;
  }

  if (state && data.temperature < offThreshold) {
    newState = false;
  }

  if (newState == state) {
    Serial.printf(
      "[Alerta %s] Temperatura %.1f °C. Estado mantido: %s\n",
      label,
      data.temperature,
      state ? "ON" : "OFF"
    );

    status = state ? "Mantido ON" : "Mantido OFF";
    publishMqtt(stateTopic, state ? "ON" : "OFF", true);
    return;
  }

  state = newState;

  bool success = publishMqtt(stateTopic, state ? "ON" : "OFF", true);

  if (success) {
    status = state
      ? "Ligado por temperatura acima de " + String(onThreshold, 1) + " °C"
      : "Desligado por temperatura abaixo de " + String(offThreshold, 1) + " °C";

    Serial.printf("[Alerta %s] Atualizado com sucesso: %s\n", label, state ? "ON" : "OFF");
  } else {
    status = "Falha ao atualizar alerta";
    Serial.printf("[Alerta %s] Falha ao atualizar via MQTT.\n", label);
  }
}

void updateTemperatureLowSwitch(
  const char *label,
  ThermometerData &data,
  bool &state,
  float onThreshold,
  float offThreshold,
  const char *stateTopic,
  String &status
) {
  if (!mqttClient.connected()) {
    Serial.printf("[Alerta %s] MQTT desconectado. Não vou atualizar alerta agora.\n", label);
    return;
  }

  refreshSensorOnlineState(data);

  if (!data.valid || isnan(data.temperature)) {
    holdSwitchForUnavailableSensor(label, state, "temperatura", data.temperature, false, status);
    return;
  }

  if (!data.online) {
    holdSwitchForUnavailableSensor(label, state, "temperatura", data.temperature, true, status);
    return;
  }

  bool newState = state;

  if (!state && data.temperature < onThreshold) {
    newState = true;
  }

  if (state && data.temperature > offThreshold) {
    newState = false;
  }

  if (newState == state) {
    Serial.printf(
      "[Alerta %s] Temperatura %.1f °C. Estado mantido: %s\n",
      label,
      data.temperature,
      state ? "ON" : "OFF"
    );

    status = state ? "Mantido ON" : "Mantido OFF";
    publishMqtt(stateTopic, state ? "ON" : "OFF", true);
    return;
  }

  state = newState;

  bool success = publishMqtt(stateTopic, state ? "ON" : "OFF", true);

  if (success) {
    status = state
      ? "Ligado por temperatura abaixo de " + String(onThreshold, 1) + " °C"
      : "Desligado por temperatura acima de " + String(offThreshold, 1) + " °C";

    Serial.printf("[Alerta %s] Atualizado com sucesso: %s\n", label, state ? "ON" : "OFF");
  } else {
    status = "Falha ao atualizar alerta";
    Serial.printf("[Alerta %s] Falha ao atualizar via MQTT.\n", label);
  }
}

void updateTemperatureSwitches() {
  updateTemperatureHighSwitch(
    "Bedroom Temperatura Alta",
    bedroom,
    bedroomTemperatureHighState,
    bedroomTemperatureHighOn,
    bedroomTemperatureHighOff,
    MQTT_BEDROOM_TEMPERATURE_HIGH_STATE_TOPIC,
    lastBedroomTemperatureHighSwitchStatus
  );

  updateTemperatureLowSwitch(
    "Bedroom Temperatura Baixa",
    bedroom,
    bedroomTemperatureLowState,
    bedroomTemperatureLowOn,
    bedroomTemperatureLowOff,
    MQTT_BEDROOM_TEMPERATURE_LOW_STATE_TOPIC,
    lastBedroomTemperatureLowSwitchStatus
  );

  updateTemperatureHighSwitch(
    "Studio Temperatura Alta",
    studio,
    studioTemperatureHighState,
    studioTemperatureHighOn,
    studioTemperatureHighOff,
    MQTT_STUDIO_TEMPERATURE_HIGH_STATE_TOPIC,
    lastStudioTemperatureHighSwitchStatus
  );

  updateTemperatureLowSwitch(
    "Studio Temperatura Baixa",
    studio,
    studioTemperatureLowState,
    studioTemperatureLowOn,
    studioTemperatureLowOff,
    MQTT_STUDIO_TEMPERATURE_LOW_STATE_TOPIC,
    lastStudioTemperatureLowSwitchStatus
  );
}


void setup() {
  Serial.begin(115200);
  delay(3000);

  Serial.println();
  Serial.println("=== ESP32 INICIOU ===");

  setupWiFi();
  setupWebServer();
  setupMqtt();

  Serial.println("[BLE] Inicializando Bluetooth...");
  miThermometer.begin();
}

void loop() {
  server.handleClient();

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[WiFi] Desconectado. Tentando reconectar...");
    WiFi.reconnect();
    delay(1000);
    return;
  }

  if (!mqttClient.connected()) {
    reconnectMqtt();
  }

  mqttClient.loop();

  if (millis() - lastSend >= sendInterval) {
    lastSend = millis();

    bool readOk = readThermometers();

    mqttClient.loop();
    server.handleClient();

    if (!readOk) {
      Serial.println("[Sistema] Leitura BLE falhou. Vou tentar de novo no próximo ciclo.");
    }

    bool studioOk = publishSensorData("Studio", STUDIO_TOPIC_BASE, STUDIO_AVAILABILITY_TOPIC, studio);
    lastStudioSendStatus = studioOk ? "Sucesso, sem mudança ou offline publicado" : "Falha";

    mqttClient.loop();
    server.handleClient();
    delay(500);

    bool bedroomOk = publishSensorData("Bedroom", BEDROOM_TOPIC_BASE, BEDROOM_AVAILABILITY_TOPIC, bedroom);
    lastBedroomSendStatus = bedroomOk ? "Sucesso, sem mudança ou offline publicado" : "Falha";

    mqttClient.loop();
    server.handleClient();
    delay(500);

    updateBedroomHumiditySwitch();
    updateStudioHumiditySwitch();
    updateTemperatureSwitches();

    mqttClient.loop();
    server.handleClient();
  }
}
