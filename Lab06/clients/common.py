"""Спільні налаштування клієнтів. Усе береться зі змінних середовища, щоб ті самі
скрипти працювали в трьох сценаріях: HOST, PORT, MQTT_USER, MQTT_PASS, CAFILE."""
import os
import ssl

import paho.mqtt.client as mqtt

HOST = os.environ.get("HOST", "127.0.0.1")
PORT = int(os.environ.get("PORT", "1883"))
USER = os.environ.get("MQTT_USER")
PASSWD = os.environ.get("MQTT_PASS")
CAFILE = os.environ.get("CAFILE")

TOPIC_TEMP = "home/sensor/temperature"
TOPIC_LAMP_SET = "home/lamp/set"
TOPIC_LAMP_STATE = "home/lamp/state"


def make_client(client_id):
    c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=client_id)
    if USER:
        c.username_pw_set(USER, PASSWD)
    if CAFILE == "system":
        c.tls_set()                              # лише системні CA: наш самопідписаний CA серед них нема
    elif CAFILE:
        # перевіряємо сертифікат сервера за нашим CA, ім'я хоста має бути в SAN
        c.tls_set(ca_certs=CAFILE, cert_reqs=ssl.CERT_REQUIRED, tls_version=ssl.PROTOCOL_TLS_CLIENT)
    return c


def connect_or_exit(c, timeout=5):
    """Підключення з виводом причини відмови. Повертає код 0 при успіху, 1 при відмові."""
    result = {"rc": None}

    def on_connect(client, userdata, flags, reason_code, properties):
        result["rc"] = reason_code

    c.on_connect = on_connect
    try:
        c.connect(HOST, PORT, 30)
    except Exception as e:                       # відмова на рівні TCP або TLS
        print(f"ПОМИЛКА З'ЄДНАННЯ: {type(e).__name__}: {e}")
        return 1
    c.loop_start()
    import time
    t0 = time.time()
    while result["rc"] is None and time.time() - t0 < timeout:
        time.sleep(0.1)
    if result["rc"] is None:
        print("ПОМИЛКА З'ЄДНАННЯ: відповіді брокера нема")
        c.loop_stop()
        return 1
    if result["rc"].is_failure:
        print(f"БРОКЕР ВІДХИЛИВ: {result['rc']}")
        c.loop_stop()
        return 1
    print(f"підключено до {HOST}:{PORT} ({'TLS' if CAFILE else 'без TLS'}, користувач {USER or 'анонім'})")
    return 0
