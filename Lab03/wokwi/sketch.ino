// ВЕРСІЯ ДЛЯ СИМУЛЯТОРА WOKWI. Оригінал: Lab03/firmware/weather_station/weather_station.ino.
// Що відрізняється, простими словами:
//  1) WiFi "Wokwi-GUEST" без пароля; брокер MQTT відкритий в інтернеті (test.mosquitto.org).
//  2) secrets.h і web_ui.h вшито сюди, щоб проєкт складався з одного скетча.
//  3) Wokwi не вміє Bluetooth LE, тому виклики setupBle() і bleUpdate() вимкнено. Решта логіки та сама.
//  4) Додано рядки Serial.println, щоб у вікні Serial Monitor було видно роботу станції.
//  5) Датчика BH1750 у Wokwi нема, тому освітленість не вимірюється, а скетч це переносить спокійно.
//  6) Вебсервер (REST) у Wokwi піднімається, але з браузера до нього без платного тарифу не дістатися.
#define WIFI_SSID "Wokwi-GUEST"
#define WIFI_PASS ""
#define MQTT_HOST "test.mosquitto.org"
#define MQTT_PORT 1883
#define MQTT_USER ""
#define MQTT_PASS ""
#define BLE_PIN 123456
/*
  ПР3. Метеостанція з трьома протоколами: MQTT, HTTP REST, BLE.
  Датчики: BME280 (T, RH, P), BH1750, MQ-135, анемометр (потенціометр на GPIO34).

  Усі три протоколи беруть дані з одного місця (структура store + кільцевий буфер історії)
  і змінюють налаштування через одну функцію applyConfig(), тому конфігурація
  між протоколами не розходиться.

  Бібліотеки: Adafruit BME280 (+ Adafruit Unified Sensor), BH1750 (claws),
  MQTT (Joel Gaehwiler, 256dpi), ArduinoJson 7. WebServer, WiFi, BLE входять в ядро
  Arduino-ESP32 3.x.
*/
#include <WiFi.h>
#include <WebServer.h>
#include <uri/UriBraces.h>
#include <Wire.h>
#include <Adafruit_BME280.h>
#include <BH1750.h>
#include <MQTT.h>
#include <ArduinoJson.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
// ---- web_ui.h (вшито) ----
// Сторінка дашборда лежить у флеші. Без зовнішніх бібліотек, графік малюється на canvas.
const char WEB_UI[] PROGMEM = R"HTML(<!doctype html>
<html lang="uk"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Метеостанція</title>
<style>
body{font-family:sans-serif;margin:1rem;max-width:760px}
.row{display:flex;gap:.6rem;flex-wrap:wrap}
.card{border:1px solid #bbb;border-radius:6px;padding:.5rem .8rem;min-width:120px}
.card b{font-size:1.4rem}
.ok{color:#2a7a2a}.bad{color:#b02020}
canvas{border:1px solid #bbb;width:100%;height:160px}
label{display:block;margin:.3rem 0}
</style></head><body>
<h1>Метеостанція</h1>
<p>Стан: <span id="st">...</span></p>
<div class="row" id="cards"></div>
<h3>Історія за годину: <select id="sel"></select></h3>
<canvas id="cv" width="720" height="160"></canvas>
<h3>Налаштування</h3>
<form id="f">
<label>Інтервал вимірювань, с <input name="interval" type="number" min="1" max="3600"></label>
<label>Локація <input name="location" maxlength="40"></label>
<button>Зберегти</button> <span id="msg"></span>
</form>
<p><a href="/api/docs">Документація API</a></p>
<script>
const names={temperature:"Температура, °C",humidity:"Вологість, %",pressure:"Тиск, гПа",light:"Світло, лк",air_quality:"Якість повітря",wind:"Вітер, м/с"};
const sel=document.getElementById('sel');
for(const k in names){sel.add(new Option(names[k],k))}
async function j(u,o){const r=await fetch(u,o);return r.json()}
async function tick(){
 try{
  const s=await j('/api/sensors');
  document.getElementById('cards').innerHTML=Object.keys(names).map(k=>`<div class="card">${names[k]}<br><b>${s[k]===undefined?'-':s[k]}</b></div>`).join('');
  const st=await j('/api/status');
  document.getElementById('st').innerHTML=`<span class="${st.mqtt?'ok':'bad'}">MQTT ${st.mqtt?'так':'ні'}</span>, BLE клієнтів: ${st.ble_clients}, аптайм ${st.uptime_s} с`;
  const h=await j('/api/history');
  draw(h.points.map(p=>p[sel.value]).filter(v=>v!==null&&v!==undefined));
 }catch(e){document.getElementById('st').textContent='нема зв\'язку'}
}
function draw(v){
 const c=document.getElementById('cv'),x=c.getContext('2d');x.clearRect(0,0,c.width,c.height);
 if(v.length<2)return;
 const mn=Math.min(...v),mx=Math.max(...v),d=(mx-mn)||1;
 x.beginPath();v.forEach((y,i)=>{const px=i*(c.width/(v.length-1)),py=c.height-8-(y-mn)/d*(c.height-16);i?x.lineTo(px,py):x.moveTo(px,py)});x.stroke();
 x.fillText(mx.toFixed(1),4,12);x.fillText(mn.toFixed(1),4,c.height-2);
}
document.getElementById('f').onsubmit=async e=>{
 e.preventDefault();const fd=new FormData(e.target),b={};
 if(fd.get('interval'))b.interval=+fd.get('interval');if(fd.get('location'))b.location=fd.get('location');
 const r=await j('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(b)});
 document.getElementById('msg').textContent=r.ok?'збережено':('помилка: '+(r.error||''));
};
sel.onchange=tick;tick();setInterval(tick,5000);
</script></body></html>)HTML";
// ---- кінець web_ui.h ----

#define PIN_MQ135 35
#define PIN_WIND  34
#define HISTORY_LEN 60          // 60 точок: при кроку 60 с це остання година
#define FW_VERSION "0.3"

// ---------- дані ----------
struct Reading {
  uint32_t t = 0;               // секунди від старту
  float temperature = NAN, humidity = NAN, pressure = NAN;   // °C, %, гПа
  float light = NAN, airQuality = NAN, wind = NAN;           // лк, ppm (наближено), м/с
};

struct Config {
  uint32_t intervalS = 10;      // період вимірювань, с
  char location[41] = "lab";
  float tempOffset = 0.0f;      // калібрування
} cfg;

Reading store;                              // останнє значення
Reading history[HISTORY_LEN];               // кільцевий буфер
int histHead = 0, histCount = 0;
uint32_t lastHistoryAt = 0;

struct Diag {                               // самодіагностика
  bool bmeOk = false, luxOk = false;
  uint16_t bmeFail = 0, luxFail = 0, mqttReconnects = 0;
  uint32_t httpRequests = 0, httpRejected = 0, bleConnects = 0;
} diag;

int bleClients = 0;                         // скільки BLE-клієнтів підключено
float filtered[6] = {NAN, NAN, NAN, NAN, NAN, NAN};   // ковзне середнє по каналах

// ---------- об'єкти ----------
Adafruit_BME280 bme;
BH1750 lux;
WiFiClient net;
MQTTClient mqtt(1024);
WebServer http(80);

// ---------- допоміжне ----------
String T(const char *tail) { return String("weather_station_wokwi_yulia/") + tail; }

float smooth(int ch, float x) {
  if (isnan(x)) return filtered[ch];
  filtered[ch] = isnan(filtered[ch]) ? x : filtered[ch] * 0.7f + x * 0.3f;
  return filtered[ch];
}

// Медіана з 5 вибірок АЦП, щоб прибрати поодинокі викиди
int adcMedian(int pin) {
  int v[5];
  for (int i = 0; i < 5; i++) { v[i] = analogRead(pin); delay(2); }
  for (int i = 0; i < 4; i++) for (int j = i + 1; j < 5; j++) if (v[j] < v[i]) { int tmp = v[i]; v[i] = v[j]; v[j] = tmp; }
  return v[2];
}

String readingJson(const Reading &r, bool withMeta) {
  JsonDocument d;
  d["temperature"] = r.temperature; d["humidity"] = r.humidity; d["pressure"] = r.pressure;
  d["light"] = r.light; d["air_quality"] = r.airQuality; d["wind"] = r.wind;
  if (withMeta) {
    d["t"] = r.t; d["location"] = cfg.location;
    JsonObject u = d["units"].to<JsonObject>();
    u["temperature"] = "C"; u["humidity"] = "%"; u["pressure"] = "hPa";
    u["light"] = "lx"; u["air_quality"] = "ppm"; u["wind"] = "m/s";
  }
  String s; serializeJson(d, s); return s;
}

// ---------- вимірювання ----------
void sampleSensors() {
  Reading r;
  r.t = millis() / 1000;
  float t = bme.readTemperature(), h = bme.readHumidity(), p = bme.readPressure() / 100.0f;
  if (isnan(t) || isnan(h) || t < -40 || t > 85 || h < 0 || h > 100 || p < 300 || p > 1100) {
    diag.bmeFail++; diag.bmeOk = false;
  } else {
    diag.bmeOk = true;
    r.temperature = smooth(0, t + cfg.tempOffset);
    r.humidity = smooth(1, h);
    r.pressure = smooth(2, p);
  }
  float l = lux.readLightLevel();
  if (l < 0) { diag.luxFail++; diag.luxOk = false; } else { diag.luxOk = true; r.light = smooth(3, l); }
  // MQ-135: проста шкала 0..1000 за АЦП, не калібрований CO2
  r.airQuality = smooth(4, adcMedian(PIN_MQ135) * 1000.0f / 4095.0f);
  // анемометр: потенціометр 0..30 м/с
  r.wind = smooth(5, adcMedian(PIN_WIND) * 30.0f / 4095.0f);
  store = r;

  if (r.t - lastHistoryAt >= 60 || histCount == 0) {      // в історію раз на хвилину
    lastHistoryAt = r.t;
    history[histHead] = r;
    histHead = (histHead + 1) % HISTORY_LEN;
    if (histCount < HISTORY_LEN) histCount++;
  }
}

// ---------- центральне застосування конфігурації ----------
String sourceOfLastChange = "boot";
void bleSyncConfig();     // нижче
void applyConfig(uint32_t intervalS, const char *loc, const char *source) {
  bool changed = false;
  if (intervalS >= 1 && intervalS <= 3600 && intervalS != cfg.intervalS) { cfg.intervalS = intervalS; changed = true; }
  if (loc && *loc && strncmp(loc, cfg.location, 40) != 0) { strlcpy(cfg.location, loc, sizeof(cfg.location)); changed = true; }
  if (!changed) return;
  sourceOfLastChange = source;
  // повертаємо актуальну конфігурацію в усі канали, щоб клієнти бачили однакове
  if (mqtt.connected()) {
    mqtt.publish(T("config/interval"), String(cfg.intervalS), true, 1);
    mqtt.publish(T("config/location"), cfg.location, true, 1);
  }
  bleSyncConfig();
}

// ---------- MQTT ----------
int backoffMs = 1000;
uint32_t nextMqttTry = 0, lastHeartbeat = 0;

void onMqtt(String &topic, String &payload) {
  if (topic == T("config/interval")) applyConfig(payload.toInt(), nullptr, "mqtt");
  else if (topic == T("config/location")) applyConfig(0, payload.c_str(), "mqtt");
}

void mqttEnsure() {
  if (WiFi.status() != WL_CONNECTED || mqtt.connected()) return;
  if (millis() < nextMqttTry) return;
  diag.mqttReconnects++;
  // Last Will: якщо станція зникне без прощання, брокер сам напише "false" у status/online
  mqtt.setWill(T("status/online").c_str(), "false", true, 1);
  mqtt.setKeepAlive(30);
  if (mqtt.connect("weather-station-wokwi-yulia", MQTT_USER, MQTT_PASS)) {
    mqtt.publish(T("status/online"), "true", true, 1);
    mqtt.subscribe(T("config/interval"), 1);
    mqtt.subscribe(T("config/location"), 1);
    backoffMs = 1000;
  } else {
    nextMqttTry = millis() + backoffMs;
    backoffMs = min(backoffMs * 2, 60000);      // 1, 2, 4 ... 60 с
  }
}

void mqttPublishAll() {
  if (!mqtt.connected()) return;
  struct { const char *n; float v; } items[] = {
    {"temperature", store.temperature}, {"humidity", store.humidity}, {"pressure", store.pressure},
    {"light", store.light}, {"air_quality", store.airQuality}
  };
  for (auto &it : items) {
    if (isnan(it.v)) continue;
    JsonDocument d;                          // JSON з метаданими: значення, час, одиниці
    d["value"] = it.v; d["t"] = store.t; d["sensor"] = it.n; d["location"] = cfg.location;
    String s; serializeJson(d, s);
    mqtt.publish(T((String("sensors/") + it.n).c_str()), s, true, 1);   // retained + QoS1
  }
}

void mqttPublishStatus() {
  if (!mqtt.connected()) return;
  JsonDocument d;
  d["uptime_s"] = millis() / 1000; d["rssi"] = WiFi.RSSI(); d["heap"] = ESP.getFreeHeap();
  d["bme_ok"] = diag.bmeOk; d["lux_ok"] = diag.luxOk;
  d["bme_fail"] = diag.bmeFail; d["lux_fail"] = diag.luxFail;
  d["mqtt_reconnects"] = diag.mqttReconnects; d["http_requests"] = diag.httpRequests;
  d["fw"] = FW_VERSION; d["last_config_from"] = sourceOfLastChange;
  String s; serializeJson(d, s);
  mqtt.publish(T("status/diagnostics"), s, true, 0);
  mqtt.publish(T("status/battery"), "100", true, 0);   // живлення від USB, заглушка
}

// ---------- REST ----------
// Таблиця маршрутів використовується і для реєстрації, і для автодокументації /api/docs
struct Route { const char *method; const char *path; const char *desc; };
const Route ROUTES[] = {
  {"GET", "/api/sensors", "Усі поточні показання"},
  {"GET", "/api/sensors/{type}", "Один датчик: temperature, humidity, pressure, light, air_quality, wind"},
  {"GET", "/api/history", "Історія за останню годину, точка на хвилину"},
  {"POST", "/api/config", "JSON {interval, location, temp_offset}"},
  {"GET", "/api/status", "Стан системи"},
  {"GET", "/api/diagnostics", "Діагностика датчиків і каналів"},
  {"GET", "/api/docs", "Ця сторінка, генерується з таблиці маршрутів"},
};

// Обмеження частоти: не більше 20 запитів за 10 секунд з усіх клієнтів
uint32_t rlWindowStart = 0; int rlCount = 0;
bool rateOk() {
  uint32_t now = millis();
  if (now - rlWindowStart > 10000) { rlWindowStart = now; rlCount = 0; }
  if (++rlCount > 20) { diag.httpRejected++; return false; }
  return true;
}

void cors() {
  http.sendHeader("Access-Control-Allow-Origin", "*");
  http.sendHeader("Access-Control-Allow-Methods", "GET,POST,OPTIONS");
  http.sendHeader("Access-Control-Allow-Headers", "Content-Type");
}
void reply(int code, const String &json) { cors(); http.send(code, "application/json", json); }
bool guard() {
  diag.httpRequests++;
  if (!rateOk()) { reply(429, "{\"error\":\"too many requests\"}"); return false; }
  return true;
}

String valueOf(const String &type, bool &found) {
  found = true;
  if (type == "temperature") return String(store.temperature, 2);
  if (type == "humidity") return String(store.humidity, 1);
  if (type == "pressure") return String(store.pressure, 1);
  if (type == "light") return String(store.light, 0);
  if (type == "air_quality") return String(store.airQuality, 0);
  if (type == "wind") return String(store.wind, 1);
  found = false; return "";
}

void setupHttp() {
  http.on("/", HTTP_GET, []() { http.send_P(200, "text/html; charset=utf-8", WEB_UI); });
  http.on("/api/sensors", HTTP_GET, []() { if (guard()) reply(200, readingJson(store, true)); });
  http.on(UriBraces("/api/sensors/{}"), HTTP_GET, []() {
    if (!guard()) return;
    bool ok; String type = http.pathArg(0); String v = valueOf(type, ok);
    if (!ok) { reply(404, "{\"error\":\"unknown sensor\"}"); return; }
    reply(200, String("{\"type\":\"") + type + "\",\"value\":" + (v == "nan" ? "null" : v) + "}");
  });
  http.on("/api/history", HTTP_GET, []() {
    if (!guard()) return;
    String out = "{\"step_s\":60,\"points\":[";
    for (int i = 0; i < histCount; i++) {
      int idx = (histHead - histCount + i + HISTORY_LEN * 2) % HISTORY_LEN;
      if (i) out += ",";
      out += readingJson(history[idx], true);
    }
    reply(200, out + "]}");
  });
  http.on("/api/config", HTTP_POST, []() {
    if (!guard()) return;
    JsonDocument d;
    if (deserializeJson(d, http.arg("plain"))) { reply(400, "{\"ok\":false,\"error\":\"bad json\"}"); return; }
    if (d["interval"].is<int>()) {
      int v = d["interval"];
      if (v < 1 || v > 3600) { reply(400, "{\"ok\":false,\"error\":\"interval 1..3600\"}"); return; }
      applyConfig(v, nullptr, "rest");
    }
    if (d["location"].is<const char *>()) applyConfig(0, d["location"], "rest");
    if (d["temp_offset"].is<float>()) cfg.tempOffset = constrain((float)d["temp_offset"], -5.0f, 5.0f);
    reply(200, "{\"ok\":true}");
  });
  http.on("/api/status", HTTP_GET, []() {
    if (!guard()) return;
    JsonDocument d;
    d["uptime_s"] = millis() / 1000; d["mqtt"] = mqtt.connected(); d["wifi_rssi"] = WiFi.RSSI();
    d["interval"] = cfg.intervalS; d["location"] = cfg.location;
    d["ble_clients"] = bleClients;
    String s; serializeJson(d, s); reply(200, s);
  });
  http.on("/api/diagnostics", HTTP_GET, []() {
    if (!guard()) return;
    JsonDocument d;
    d["bme_ok"] = diag.bmeOk; d["lux_ok"] = diag.luxOk; d["bme_fail"] = diag.bmeFail; d["lux_fail"] = diag.luxFail;
    d["mqtt_reconnects"] = diag.mqttReconnects; d["http_requests"] = diag.httpRequests;
    d["http_rejected"] = diag.httpRejected; d["ble_connects"] = diag.bleConnects;
    d["heap"] = ESP.getFreeHeap(); d["last_config_from"] = sourceOfLastChange;
    String s; serializeJson(d, s); reply(200, s);
  });
  http.on("/api/docs", HTTP_GET, []() {
    String h = "<!doctype html><meta charset=utf-8><title>API</title><h1>API метеостанції</h1><table border=1 cellpadding=4>";
    for (const Route &r : ROUTES) h += String("<tr><td>") + r.method + "<td>" + r.path + "<td>" + r.desc;
    http.send(200, "text/html; charset=utf-8", h + "</table>");
  });
  http.onNotFound([]() {
    if (http.method() == HTTP_OPTIONS) { cors(); http.send(204); return; }   // CORS preflight
    reply(404, "{\"error\":\"not found\"}");
  });
  http.begin();
}

// ---------- BLE ----------
#define UUID_WEATHER    BLEUUID((uint16_t)0x181A)
#define UUID_TEMP       BLEUUID((uint16_t)0x2A6E)   // sint16, 0.01 °C
#define UUID_HUM        BLEUUID((uint16_t)0x2A6F)   // uint16, 0.01 %
#define UUID_PRESS      BLEUUID((uint16_t)0x2A6D)   // uint32, 0.1 Па
#define UUID_CFG_SVC    "7a1e0001-5b3c-4f6a-9d11-0a0c3e5f0001"
#define UUID_CFG_INT    "7a1e0002-5b3c-4f6a-9d11-0a0c3e5f0001"   // uint16, секунди, read/write
#define UUID_CFG_CAL    "7a1e0003-5b3c-4f6a-9d11-0a0c3e5f0001"   // int8, зсув температури в 0.1 °C, write
#define UUID_DIAG_SVC   "7a1e0010-5b3c-4f6a-9d11-0a0c3e5f0001"
#define UUID_DIAG_STAT  "7a1e0011-5b3c-4f6a-9d11-0a0c3e5f0001"   // рядок JSON, read

BLECharacteristic *chTemp, *chHum, *chPress, *chInt, *chCal, *chDiag;

class ServerCb : public BLEServerCallbacks {
  void onConnect(BLEServer *s) override { bleClients++; diag.bleConnects++; }
  void onDisconnect(BLEServer *s) override { bleClients--; BLEDevice::startAdvertising(); }
};
class IntervalCb : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *c) override {
    String v = c->getValue();
    if (v.length() >= 2) applyConfig((uint8_t)v[0] | ((uint8_t)v[1] << 8), nullptr, "ble");
  }
};
class CalCb : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *c) override {
    String v = c->getValue();
    if (v.length() >= 1) { cfg.tempOffset = constrain((int8_t)v[0] / 10.0f, -5.0f, 5.0f); sourceOfLastChange = "ble"; }
  }
};

void bleSyncConfig() {
  if (!chInt) return;
  uint16_t v = cfg.intervalS;
  chInt->setValue((uint8_t *)&v, 2);
}

void setupBle() {
  BLEDevice::init("WeatherStation");
  // сполучення з PIN: статичний ключ, захист з MITM
  uint32_t pin = BLE_PIN;
  esp_ble_gap_set_security_param(ESP_BLE_SM_SET_STATIC_PASSKEY, &pin, sizeof(pin));
  BLESecurity *sec = new BLESecurity();
  sec->setAuthenticationMode(ESP_LE_AUTH_REQ_SC_MITM_BOND);
  sec->setCapability(ESP_IO_CAP_OUT);
  sec->setInitEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);

  BLEServer *srv = BLEDevice::createServer();
  srv->setCallbacks(new ServerCb());

  BLEService *w = srv->createService(UUID_WEATHER);
  chTemp = w->createCharacteristic(UUID_TEMP, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  chHum = w->createCharacteristic(UUID_HUM, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  chPress = w->createCharacteristic(UUID_PRESS, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  chTemp->addDescriptor(new BLE2902()); chHum->addDescriptor(new BLE2902()); chPress->addDescriptor(new BLE2902());
  w->start();

  BLEService *c = srv->createService(UUID_CFG_SVC);
  chInt = c->createCharacteristic(UUID_CFG_INT, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_WRITE);
  chCal = c->createCharacteristic(UUID_CFG_CAL, BLECharacteristic::PROPERTY_WRITE);
  chInt->setAccessPermissions(ESP_GATT_PERM_READ_ENC_MITM | ESP_GATT_PERM_WRITE_ENC_MITM);   // лише після сполучення
  chCal->setAccessPermissions(ESP_GATT_PERM_WRITE_ENC_MITM);
  chInt->setCallbacks(new IntervalCb()); chCal->setCallbacks(new CalCb());
  c->start();

  BLEService *d = srv->createService(UUID_DIAG_SVC);
  chDiag = d->createCharacteristic(UUID_DIAG_STAT, BLECharacteristic::PROPERTY_READ);
  d->start();

  bleSyncConfig();
  BLEAdvertising *adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(UUID_WEATHER);
  BLEDevice::startAdvertising();
}

void bleUpdate() {
  if (!chTemp || isnan(store.temperature)) return;
  int16_t t = (int16_t)lroundf(store.temperature * 100);
  uint16_t h = (uint16_t)lroundf(store.humidity * 100);
  uint32_t p = (uint32_t)lroundf(store.pressure * 1000);   // гПа в 0.1 Па
  chTemp->setValue((uint8_t *)&t, 2); chHum->setValue((uint8_t *)&h, 2); chPress->setValue((uint8_t *)&p, 4);
  if (bleClients > 0) { chTemp->notify(); chHum->notify(); chPress->notify(); }
  char buf[120];
  snprintf(buf, sizeof(buf), "{\"conn\":%u,\"bme\":%d,\"lux\":%d,\"up\":%lu}", diag.bleConnects, diag.bmeOk, diag.luxOk, millis() / 1000);
  chDiag->setValue(buf);
}

// ---------- setup / loop ----------
uint32_t lastSample = 0;

void setup() {
  Serial.begin(115200);
  analogReadResolution(12);
  Wire.begin(21, 22);
  diag.bmeOk = bme.begin(0x76);
  diag.luxOk = lux.begin();
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  mqtt.begin(MQTT_HOST, MQTT_PORT, net);
  mqtt.onMessage(onMqtt);
  setupHttp();
  // setupBle();   // Wokwi: Bluetooth LE не підтримується
  sampleSensors();
}

void loop() {
  http.handleClient();
  mqtt.loop();
  mqttEnsure();
  if (WiFi.status() != WL_CONNECTED) { static uint32_t lastTry = 0; if (millis() - lastTry > 10000) { lastTry = millis(); WiFi.reconnect(); } }

  uint32_t now = millis();
  if (now - lastSample >= cfg.intervalS * 1000UL) {
    lastSample = now;
    sampleSensors();
    mqttPublishAll();
    // bleUpdate();  // Wokwi: Bluetooth LE не підтримується
    Serial.printf("T=%.1f C  H=%.0f %%  P=%.1f hPa  light=%.0f lx  air=%.0f  wind=%.1f m/s  mqtt=%s\n", store.temperature, store.humidity, store.pressure, store.light, store.airQuality, store.wind, mqtt.connected() ? "ok" : "no");
  }
  if (now - lastHeartbeat >= 30000) { lastHeartbeat = now; mqttPublishStatus(); }
}
