// Налаштування мережі та брокера. Реальні паролі сюди не комітимо:
// скопіюйте secrets.h.example у secrets.h і впишіть свої значення.
#pragma once
#include "secrets.h"

#define USE_TLS 1                       // 1 - порт 8883 з перевіркою CA, 0 - відкритий 1883 (лише для лабораторії)
#define MQTT_HOST "192.168.1.50"
#define MQTT_PORT_TLS 8883
#define MQTT_PORT_PLAIN 1883
#define DEVICE_ID "gh01"                // ідентифікатор вузла, потрапляє в топіки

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
