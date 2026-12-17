#!/usr/bin/env bash
# Запускає один із трьох сценаріїв проти справжнього Mosquitto в Docker і
# зберігає вивід у results/scenarioN.txt.
#   scripts/run_scenario.sh 1|2|3
# Потрібні: docker, openssl, python з paho-mqtt 2.x (змінна PY, за замовчуванням python3).
set -u
N="${1:?вкажіть номер сценарію 1, 2 або 3}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PY="${PY:-python3}"
CL="$ROOT/clients"
OUT="$ROOT/results/scenario$N.txt"
NAME="lab06-broker"
mkdir -p "$ROOT/results"
TMP="$(mktemp -d)"
export HOST=127.0.0.1

stop() { docker rm -f "$NAME" >/dev/null 2>&1 || true; }
trap stop EXIT
stop

run() { ( cd "$CL" && "$PY" "$@" ) 2>&1; }  
step() { echo; echo "--- $*"; }
secret() { grep "^$1=" "$ROOT/scripts/.secrets" | cut -d= -f2; }

{
echo "Сценарій $N, $(date '+%Y-%m-%d %H:%M:%S')"

case "$N" in
1)
  docker run -d --name $NAME -p 127.0.0.1:1883:1883 \
    -v "$ROOT/broker/open/mosquitto.conf:/mosquitto/config/mosquitto.conf:ro" eclipse-mosquitto:2.0 >/dev/null
  sleep 2
  step "запуск справжніх пристроїв: лампа і датчик"
  PORT=1883 run device_lamp.py 14 > $TMP/lab06_lamp.log &  L=$!
  PORT=1883 run device_sensor.py 12 > $TMP/lab06_sensor.log & S=$!
  sleep 2
  step "1.2 підписка на всі топіки (#), 7 секунд"
  PORT=1883 run attacker_sniff.py 7
  step "1.3 фальшиві дані від імені датчика (другий підписник дивиться, що дійде до споживачів)"
  PORT=1883 run attacker_sniff.py 3 > $TMP/lab06_watch.log &  W=$!
  sleep 1
  PORT=1883 run attacker_fake.py 99.9
  wait $W; grep -E "99.9|разом" $TMP/lab06_watch.log
  step "1.4 команда OFF лампі"
  PORT=1883 run attacker_kill.py OFF
  wait $L $S
  step "що бачила лампа"
  cat $TMP/lab06_lamp.log
  step "що публікував справжній датчик (останні рядки)"
  tail -n 3 $TMP/lab06_sensor.log
  step "що видно на дроті (ретранслятор між датчиком і брокером)"
  ( cd "$CL" && "$PY" wire_tap.py 15830 127.0.0.1 1883 5 ) > $TMP/lab06_tap.log 2>&1 &  T=$!
  sleep 1
  PORT=15830 run device_sensor.py 2 > /dev/null
  wait $T; cat $TMP/lab06_tap.log
  step "заміри"
  PORT=1883 run bench.py
  ;;
2)
  [ -f "$ROOT/broker/passwd" ] || bash "$ROOT/scripts/make_passwd.sh"
  docker run -d --name $NAME -p 127.0.0.1:1883:1883 \
    -v "$ROOT/broker/auth/mosquitto.conf:/mosquitto/config/mosquitto.conf:ro" \
    -v "$ROOT/broker/auth/acl:/mosquitto/config/acl:ro" \
    -v "$ROOT/broker/passwd:/mosquitto/config/passwd:ro" eclipse-mosquitto:2.0 >/dev/null
  sleep 2
  step "2.3а підключення без пароля"
  PORT=1883 run attacker_sniff.py 2
  step "2.3б підключення з неправильним паролем"
  PORT=1883 MQTT_USER=sensor MQTT_PASS=wrong run attacker_sniff.py 2
  step "2.4 підключення з правильним паролем (admin) і підписка на #, поки лампа і датчик працюють"
  PORT=1883 MQTT_USER=lamp MQTT_PASS="$(secret lamp)" run device_lamp.py 14 > $TMP/lab06_lamp.log &  L=$!
  PORT=1883 MQTT_USER=sensor MQTT_PASS="$(secret sensor)" run device_sensor.py 12 > $TMP/lab06_sensor.log & S=$!
  sleep 2
  PORT=1883 MQTT_USER=admin MQTT_PASS="$(secret admin)" run attacker_sniff.py 6
  step "датчик намагається вимкнути лампу (у нього нема прав на home/lamp/set)"
  PORT=1883 MQTT_USER=sensor MQTT_PASS="$(secret sensor)" run attacker_kill.py OFF
  step "датчик підписується на # (читати йому нічого не можна)"
  PORT=1883 MQTT_USER=sensor MQTT_PASS="$(secret sensor)" run attacker_sniff.py 3
  wait $L $S
  step "що бачила лампа"
  cat $TMP/lab06_lamp.log
  step "2.5 вивід датчика, який публікує зі своїм паролем (останні рядки)"
  tail -n 3 $TMP/lab06_sensor.log
  step "що видно на дроті: логін і пароль у відкритому вигляді (в збереженому файлі пароль замасковано)"
  ( cd "$CL" && "$PY" wire_tap.py 15831 127.0.0.1 1883 5 ) > $TMP/lab06_tap.log 2>&1 &  T=$!
  sleep 1
  PORT=15831 MQTT_USER=sensor MQTT_PASS="$(secret sensor)" run device_sensor.py 2 > /dev/null
  wait $T
  SP="$(secret sensor)"
  # у файл результатів пароль не пишемо: показуємо лише, що він був видний, перші символи лишаємо
  sed -e "s/${SP}/${SP:0:3}[...замасковано...]/g" -e '/початок у hex/d' $TMP/lab06_tap.log
  step "заміри"
  PORT=1883 MQTT_USER=sensor MQTT_PASS="$(secret sensor)" run bench.py
  ;;
3)
  [ -f "$ROOT/broker/passwd" ] || bash "$ROOT/scripts/make_passwd.sh"
  [ -f "$ROOT/tls/certs/server.crt" ] || bash "$ROOT/tls/make_certs.sh" >/dev/null
  docker run -d --name $NAME -p 127.0.0.1:8883:8883 \
    -v "$ROOT/broker/tls/mosquitto.conf:/mosquitto/config/mosquitto.conf:ro" \
    -v "$ROOT/broker/auth/acl:/mosquitto/config/acl:ro" \
    -v "$ROOT/broker/passwd:/mosquitto/config/passwd:ro" \
    -v "$ROOT/tls/certs:/mosquitto/certs:ro" eclipse-mosquitto:2.0 >/dev/null
  sleep 2
  CA="$ROOT/tls/certs/ca.crt"
  step "3.3а підключення без TLS до порту 8883 (з правильним паролем)"
  PORT=8883 MQTT_USER=sensor MQTT_PASS="$(secret sensor)" run device_sensor.py 1
  step "3.3б порт 1883 (без TLS) взагалі не слухається"
  PORT=1883 MQTT_USER=sensor MQTT_PASS="$(secret sensor)" run device_sensor.py 1
  step "3.4 підключення з TLS, перевіряється сертифікат за нашим CA"
  PORT=8883 CAFILE="$CA" MQTT_USER=lamp MQTT_PASS="$(secret lamp)" run device_lamp.py 12 > $TMP/lab06_lamp.log &  L=$!
  PORT=8883 CAFILE="$CA" MQTT_USER=sensor MQTT_PASS="$(secret sensor)" run device_sensor.py 8 > $TMP/lab06_sensor.log & S=$!
  sleep 2
  PORT=8883 CAFILE="$CA" MQTT_USER=admin MQTT_PASS="$(secret admin)" run attacker_sniff.py 5
  wait $L $S
  step "вивід датчика (останні рядки)"
  tail -n 3 $TMP/lab06_sensor.log
  step "TLS, але клієнт довіряє лише системним CA (нашого CA не знає): сертифікат не проходить перевірку"
  PORT=8883 CAFILE=system MQTT_USER=sensor MQTT_PASS="$(secret sensor)" run device_sensor.py 1
  step "що видно на дроті: шифротекст"
  ( cd "$CL" && "$PY" wire_tap.py 15832 127.0.0.1 8883 5 ) > $TMP/lab06_tap.log 2>&1 &  T=$!
  sleep 1
  PORT=15832 CAFILE="$CA" MQTT_USER=sensor MQTT_PASS="$(secret sensor)" run device_sensor.py 2 > /dev/null
  wait $T; cat $TMP/lab06_tap.log
  step "заміри"
  PORT=8883 CAFILE="$CA" MQTT_USER=sensor MQTT_PASS="$(secret sensor)" run bench.py
  ;;
esac
} > "$OUT" 2>&1
echo "результат у $OUT"
