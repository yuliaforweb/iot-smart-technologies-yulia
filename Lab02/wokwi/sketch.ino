// ВЕРСІЯ ДЛЯ СИМУЛЯТОРА WOKWI. Оригінал: Lab02/firmware/greenhouse/greenhouse.ino (логіка не змінена).
// Що відрізняється, простими словами:
//  1) Wokwi не бачить домашню мережу, тому тут WiFi "Wokwi-GUEST" без пароля, а брокер
//     MQTT відкритий в інтернеті (test.mosquitto.org, порт 1883, без шифрування).
//  2) Файли config.h і secrets.h вшито сюди, щоб проєкт Wokwi складався з одного скетча.
//  3) У Wokwi нема датчиків MQ-135, тиску, струму і вікна, тому на цих входах стоять потенціометри.
//  3б) Додано один рядок Serial.printf, який пише в Serial Monitor, чи вдалося підключитися до брокера.
//  4) У Wokwi нема датчика BH1750, тому скетч пише "Device is not configured" і не публікує освітленість.
//     Це штатна реакція коду на несправний датчик, логіку я не чіпала.
#define WIFI_SSID "Wokwi-GUEST"
#define WIFI_PASS ""
#define MQTT_USER NULL
#define MQTT_PASS NULL
static const char MQTT_CA_PEM[] = "";   // у цій версії шифрування вимкнено, сертифікат не потрібен
/*
  ПР2. Теплиця на ESP32 з MQTT.
  Датчики: DHT22, ємнісний датчик ґрунту, BH1750, MQ-135, DS18B20.
  Виконавці: насос, вентилятор (PWM), фітолампа (PWM), вікно (серво), нагрівач.
  Вузол лише публікує дані і приймає команди; рішення про клімат ухвалює OpenHAB.
  Єдиний виняток: захисні умови і автономний режим, коли брокер зник.

  Бібліотеки: PubSubClient, DHT sensor library, BH1750 (claws), OneWire,
  DallasTemperature, ESP32Servo.
*/
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <DHT.h>
#include <BH1750.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <ESP32Servo.h>
// ---- config.h (вшито) ----
// Налаштування мережі та брокера. Реальні паролі сюди не комітимо:
// скопіюйте secrets.h.example у secrets.h і впишіть свої значення.

#define USE_TLS 0                       // Wokwi: без шифрування, див. пояснення вгорі
#define MQTT_HOST "test.mosquitto.org"   // відкритий брокер, бо до 192.168.1.50 з Wokwi не дістатися
#define MQTT_PORT_TLS 8883
#define MQTT_PORT_PLAIN 1883
#define DEVICE_ID "wokwi-gh01-yulia"                // ідентифікатор вузла, потрапляє в топіки

// Піни ESP32 DevKit
#define PIN_DHT        4
#define PIN_DS18B20    5
#define PIN_SOIL       34   // лише вхід, АЦП1
#define PIN_MQ135      35
#define PIN_CURRENT    32   // датчик струму (ACS712 або потенціометр у симуляції)
#define PIN_PRESSURE   36   // тиск у лінії поливу
#define PIN_WIN_FB     39   // зворотний зв'язок положення вікна
#define PIN_PUMP       26   // реле насоса
#define PIN_HEATER     33   // реле нагрівача
#define PIN_FAN        27   // PWM вентилятора
#define PIN_LIGHT      25   // PWM фітолампи
#define PIN_SERVO      13   // сервопривід вікна
// BH1750 на I2C: SDA 21, SCL 22

// Межі безпеки
#define PUMP_MAX_MS        120000UL     // насос не працює довше 2 хв поспіль
#define PUMP_MIN_PRESSURE  300          // сирі значення АЦП, нижче - сухий хід
#define CURRENT_LIMIT_MA   4500         // загальний струм виконавців
#define HEATER_MAX_C       35.0f
#define OFFLINE_FAILSAFE_MS 300000UL    // 5 хв без брокера - автономний режим
// ---- кінець config.h ----

// ---------- об'єкти ----------
#if USE_TLS
WiFiClientSecure netClient;
#else
WiFiClient netClient;
#endif
PubSubClient mqtt(netClient);
DHT dht(PIN_DHT, DHT22);
BH1750 lux;
OneWire oneWire(PIN_DS18B20);
DallasTemperature ds(&oneWire);
Servo windowServo;

// ---------- топіки ----------
// greenhouse/<id>/sensors/<name>      - вимірювання (retained)
// greenhouse/<id>/actuators/<n>/set   - команда
// greenhouse/<id>/actuators/<n>/state - фактичний стан (retained)
// greenhouse/<id>/status/online       - online/offline, offline ставить брокер (LWT)
// greenhouse/<id>/status/diag         - JSON діагностики
static String topic(const char *tail) {
  return String("greenhouse/") + DEVICE_ID + "/" + tail;
}

// ---------- стан ----------
struct Sensors {
  float airT = NAN, airH = NAN, soilT = NAN;
  float soilPct = NAN, lightLux = NAN, co2ppm = NAN;
  int pressureRaw = 0, currentMa = 0, windowFb = 0;
} s;

struct Actuators {
  bool pump = false, heater = false;
  uint8_t fanPct = 0, lightPct = 0, windowPct = 0;
  bool fault = false;
  String faultReason = "";
} a;

// калібрування
float mq135R0 = 0;            // опір у чистому повітрі, рахується на старті
int soilDry = 3200, soilWet = 1400;   // сирі значення АЦП: сухо/мокро (уточнюються командою calibrate)
float dsOffset = 0;           // поправка DS18B20 відносно DHT22

// діагностика: лічильники помилок по датчиках
struct Diag { uint16_t dhtFail = 0, luxFail = 0, dsFail = 0, rangeFail = 0, reconnects = 0; } diag;

unsigned long lastSample = 0, lastPublish = 0, lastDiag = 0;
unsigned long pumpStarted = 0, lastBrokerOk = 0;
unsigned long sampleEveryMs = 5000;
bool autonomous = false;
int backoffMs = 1000;

// ---------- допоміжне ----------
float movingAvg(float prev, float x, float k = 0.3f) {
  if (isnan(prev)) return x;
  return prev + k * (x - prev);   // експоненційне згладжування
}

bool inRange(float v, float lo, float hi) { return !isnan(v) && v >= lo && v <= hi; }

int readAdcAvg(int pin, int n = 16) {
  long sum = 0;
  for (int i = 0; i < n; i++) { sum += analogRead(pin); delayMicroseconds(200); }
  return sum / n;
}

// MQ-135: ppm CO2 за степеневою залежністю з поширеної бібліотеки MQ135
// (a = 116.6020682, b = -2.769034857). Це наближення, а не лабораторний вимір.
float mq135Rs(int raw) {
  if (raw < 1) raw = 1;
  const float RL = 10.0f;                      // навантажувальний опір, кОм
  return (4095.0f - raw) * RL / raw;
}
float mq135Ppm(int raw) {
  if (mq135R0 <= 0) return NAN;
  float ratio = mq135Rs(raw) / mq135R0;
  return 116.6020682f * powf(ratio, -2.769034857f);
}

// ---------- калібрування при старті ----------
void calibrate() {
  Serial.println("Калібрування...");
  // MQ-135: беремо середнє за ~10 с як опір у чистому повітрі (прогрів окремо, нижче)
  float sum = 0;
  for (int i = 0; i < 20; i++) { sum += mq135Rs(readAdcAvg(PIN_MQ135)); delay(500); }
  // нормуємо так, щоб у чистому повітрі виходило близько 420 ppm
  float rs = sum / 20.0f;
  mq135R0 = rs / powf(420.0f / 116.6020682f, -1.0f / 2.769034857f);

  // поправка DS18B20: порівняння з DHT22 лише коли показання правдоподібні
  ds.requestTemperatures();
  float t1 = ds.getTempCByIndex(0), t2 = dht.readTemperature();
  if (inRange(t1, -20, 60) && inRange(t2, -20, 60) && fabsf(t1 - t2) < 3.0f) {
    dsOffset = t2 - t1;
  }
  Serial.printf("R0=%.1f, поправка DS18B20=%.2f\n", mq135R0, dsOffset);
}

// ---------- зчитування і валідація ----------
void sampleSensors() {
  float t = dht.readTemperature(), h = dht.readHumidity();
  if (isnan(t) || isnan(h)) diag.dhtFail++;
  else if (!inRange(t, -20, 60) || !inRange(h, 0, 100)) diag.rangeFail++;
  else { s.airT = movingAvg(s.airT, t); s.airH = movingAvg(s.airH, h); }

  ds.requestTemperatures();
  float st = ds.getTempCByIndex(0);
  if (st == DEVICE_DISCONNECTED_C) diag.dsFail++;
  else if (inRange(st + dsOffset, -10, 60)) s.soilT = movingAvg(s.soilT, st + dsOffset);
  else diag.rangeFail++;

  float l = lux.readLightLevel();
  if (l < 0) diag.luxFail++; else s.lightLux = movingAvg(s.lightLux, l);

  int raw = readAdcAvg(PIN_SOIL);
  float pct = 100.0f * (soilDry - raw) / (float)(soilDry - soilWet);
  s.soilPct = constrain(pct, 0.0f, 100.0f);

  float ppm = mq135Ppm(readAdcAvg(PIN_MQ135));
  if (inRange(ppm, 300, 5000)) s.co2ppm = movingAvg(s.co2ppm, ppm);

  s.pressureRaw = readAdcAvg(PIN_PRESSURE);
  // перерахунок АЦП у мА залежить від датчика; для ACS712-5A: ~185 мВ/А, середина 2.5 В.
  // У симуляції тут стоїть потенціометр, тому це приблизна шкала.
  int cRaw = readAdcAvg(PIN_CURRENT);
  s.currentMa = (int)(fabsf((cRaw - 2048) * (3300.0f / 4095.0f) / 0.185f));
  s.windowFb = readAdcAvg(PIN_WIN_FB);
}

// ---------- виконавці ----------
void publishActuator(const char *name, const String &val) {
  mqtt.publish(topic((String("actuators/") + name + "/state").c_str()).c_str(), val.c_str(), true);
}

void setPump(bool on) {
  if (on && a.fault) return;
  a.pump = on;
  digitalWrite(PIN_PUMP, on ? HIGH : LOW);
  if (on) pumpStarted = millis();
  publishActuator("pump", on ? "ON" : "OFF");
}
void setHeater(bool on) {
  if (on && (a.fault || (!isnan(s.airT) && s.airT >= HEATER_MAX_C))) on = false;
  a.heater = on;
  digitalWrite(PIN_HEATER, on ? HIGH : LOW);
  publishActuator("heater", on ? "ON" : "OFF");
}
void setFan(uint8_t pct) {
  a.fanPct = constrain(pct, 0, 100);
  ledcWrite(PIN_FAN, map(a.fanPct, 0, 100, 0, 255));
  publishActuator("fan", String(a.fanPct));
}
void setLight(uint8_t pct) {
  a.lightPct = constrain(pct, 0, 100);
  ledcWrite(PIN_LIGHT, map(a.lightPct, 0, 100, 0, 255));
  publishActuator("light", String(a.lightPct));
}
void setWindow(uint8_t pct) {
  a.windowPct = constrain(pct, 0, 100);
  windowServo.write(map(a.windowPct, 0, 100, 0, 90));   // 0 - закрито, 90 - відкрито
  publishActuator("window", String(a.windowPct));
}

void safeState(const char *reason) {
  // аварійне відключення: усе, що гріє або качає, вимикається; вікно відкривається при перегріві
  setPump(false);
  setHeater(false);
  setLight(0);
  a.fault = true;
  a.faultReason = reason;
  mqtt.publish(topic("status/fault").c_str(), reason, true);
  Serial.printf("АВАРІЯ: %s\n", reason);
}

void protectionChecks() {
  unsigned long now = millis();
  if (a.pump) {
    if (now - pumpStarted > PUMP_MAX_MS) { setPump(false); mqtt.publish(topic("status/warn").c_str(), "pump_timeout"); }
    // після 3 с роботи тиск має підрости, інакше сухий хід
    else if (now - pumpStarted > 3000 && s.pressureRaw < PUMP_MIN_PRESSURE) safeState("pump_dry_run");
  }
  if (s.currentMa > CURRENT_LIMIT_MA) safeState("overcurrent");
  if (a.heater && !isnan(s.airT) && s.airT >= HEATER_MAX_C) { setHeater(false); mqtt.publish(topic("status/warn").c_str(), "heater_overtemp"); }
  // положення вікна: якщо команда й зворотний зв'язок сильно розходяться, серво, ймовірно, заклинило
  int expected = map(a.windowPct, 0, 100, 0, 4095);
  static unsigned long mismatchSince = 0;
  if (abs(expected - s.windowFb) > 1200) {
    if (mismatchSince == 0) mismatchSince = now;
    else if (now - mismatchSince > 10000) { mqtt.publish(topic("status/warn").c_str(), "window_stuck"); mismatchSince = now; }
  } else mismatchSince = 0;
}

// Автономний режим, коли брокера нема понад OFFLINE_FAILSAFE_MS: прості пороги без OpenHAB
void autonomousControl() {
  if (isnan(s.airT)) return;
  if (s.airT > 30) { setWindow(100); setFan(100); }
  else if (s.airT < 24) { setWindow(0); setFan(0); }
  setHeater(s.airT < 12);
}

// ---------- MQTT ----------
void onMessage(char *tp, byte *payload, unsigned int len) {
  String t = tp, v;
  for (unsigned int i = 0; i < len; i++) v += (char)payload[i];
  v.trim();
  String base = topic("actuators/");
  if (t.startsWith(base) && t.endsWith("/set")) {
    String name = t.substring(base.length(), t.length() - 4);
    if (a.fault && name != "reset") return;
    if (name == "pump") setPump(v == "ON");
    else if (name == "heater") setHeater(v == "ON");
    else if (name == "fan") setFan(v.toInt());
    else if (name == "light") setLight(v.toInt());
    else if (name == "window") setWindow(v.toInt());
    else if (name == "reset" && v == "ON") {   // скидання аварії вручну
      a.fault = false; a.faultReason = "";
      mqtt.publish(topic("status/fault").c_str(), "none", true);
    }
  } else if (t == topic("config/interval")) {
    long ms = v.toInt();
    if (ms >= 1000 && ms <= 600000) sampleEveryMs = ms;
  } else if (t == topic("config/calibrate")) {
    if (v == "soil_dry") soilDry = readAdcAvg(PIN_SOIL, 64);
    else if (v == "soil_wet") soilWet = readAdcAvg(PIN_SOIL, 64);
  }
}

bool mqttConnect() {
  String clientId = String("esp32-") + DEVICE_ID;
  String lwt = topic("status/online");
  // LWT: якщо вузол зникне без відключення, брокер сам напише offline
  bool ok = mqtt.connect(clientId.c_str(), MQTT_USER, MQTT_PASS, lwt.c_str(), 1, true, "offline");
  Serial.printf("MQTT: %s (код %d)\n", ok ? "підключено до брокера" : "не вдалося підключитися", mqtt.state());   // Wokwi: рядок додано, щоб це було видно в Serial Monitor
  if (ok) {
    mqtt.publish(lwt.c_str(), "online", true);
    mqtt.subscribe(topic("actuators/+/set").c_str(), 1);
    mqtt.subscribe(topic("config/+").c_str(), 1);
    lastBrokerOk = millis();
    backoffMs = 1000;
    autonomous = false;
  }
  return ok;
}

void ensureConnection() {
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    delay(500);
    return;
  }
  if (mqtt.connected()) { lastBrokerOk = millis(); return; }
  static unsigned long nextTry = 0;
  if (millis() < nextTry) return;
  diag.reconnects++;
  if (!mqttConnect()) {
    nextTry = millis() + backoffMs;
    backoffMs = min(backoffMs * 2, 60000);   // 1, 2, 4 ... 60 с
  }
  if (millis() - lastBrokerOk > OFFLINE_FAILSAFE_MS) autonomous = true;
}

void publishSensors() {
  auto pub = [&](const char *name, float v, int dec) {
    if (isnan(v)) return;
    mqtt.publish(topic((String("sensors/") + name).c_str()).c_str(), String(v, dec).c_str(), true);
  };
  pub("air_temp", s.airT, 1);
  pub("air_humidity", s.airH, 1);
  pub("soil_temp", s.soilT, 1);
  pub("soil_moisture", s.soilPct, 0);
  pub("light", s.lightLux, 0);
  pub("co2", s.co2ppm, 0);
  pub("current_ma", s.currentMa, 0);
}

void publishDiag() {
  char buf[200];
  snprintf(buf, sizeof(buf),
    "{\"uptime_s\":%lu,\"rssi\":%d,\"heap\":%u,\"dht_fail\":%u,\"lux_fail\":%u,\"ds_fail\":%u,\"range_fail\":%u,\"reconnects\":%u,\"fault\":\"%s\"}",
    millis() / 1000, WiFi.RSSI(), ESP.getFreeHeap(), diag.dhtFail, diag.luxFail, diag.dsFail,
    diag.rangeFail, diag.reconnects, a.fault ? a.faultReason.c_str() : "none");
  mqtt.publish(topic("status/diag").c_str(), buf);
}

// ---------- setup / loop ----------
void setup() {
  Serial.begin(115200);
  pinMode(PIN_PUMP, OUTPUT); digitalWrite(PIN_PUMP, LOW);       // безпечний початковий стан
  pinMode(PIN_HEATER, OUTPUT); digitalWrite(PIN_HEATER, LOW);
  ledcAttach(PIN_FAN, 25000, 8);
  ledcAttach(PIN_LIGHT, 5000, 8);
  windowServo.attach(PIN_SERVO);
  windowServo.write(0);
  analogReadResolution(12);

  Wire.begin(21, 22);
  dht.begin();
  lux.begin();
  ds.begin();

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
#if USE_TLS
  netClient.setCACert(MQTT_CA_PEM);
  mqtt.setServer(MQTT_HOST, MQTT_PORT_TLS);
#else
  mqtt.setServer(MQTT_HOST, MQTT_PORT_PLAIN);
#endif
  mqtt.setKeepAlive(30);
  mqtt.setCallback(onMessage);
  delay(2000);          // DHT22 потребує часу після подачі живлення
  calibrate();
}

void loop() {
  ensureConnection();
  mqtt.loop();
  unsigned long now = millis();
  if (now - lastSample >= sampleEveryMs) {
    lastSample = now;
    sampleSensors();
    protectionChecks();
    if (autonomous) autonomousControl();
    if (mqtt.connected()) publishSensors();
  }
  if (now - lastDiag >= 60000 && mqtt.connected()) { lastDiag = now; publishDiag(); }
}
