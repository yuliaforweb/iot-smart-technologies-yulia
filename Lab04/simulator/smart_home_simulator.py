#!/usr/bin/env python3
"""Симулятор розумного будинку для ПР4.

Публікує стани пристроїв у MQTT і слухає команди:
  smarthome/<пристрій>/set                  ON/OFF або число
  smarthome/<пристрій>/brightness/set       0..100 (лампи)
  smarthome/kitchen_dimmer/level/set        0..100, рівень змінюється плавно

Залежність: paho-mqtt 2.x (pip install paho-mqtt).
Змінні середовища: MQTT_HOST, MQTT_PORT, MQTT_USER, MQTT_PASS, SPEED (множник часу, для швидкого тестування).
"""
import os
import random
import threading
import time

import paho.mqtt.client as mqtt

HOST = os.environ.get("MQTT_HOST", "localhost")
PORT = int(os.environ.get("MQTT_PORT", "1883"))
USER = os.environ.get("MQTT_USER")
PASSWD = os.environ.get("MQTT_PASS")
SPEED = float(os.environ.get("SPEED", "1"))   # SPEED=10 - усі паузи в 10 разів коротші


def pause(sec):
    time.sleep(sec / SPEED)


LIGHTS = ("living_room_light", "bedroom_light", "kitchen_light")


class Simulator:
    def __init__(self):
        self.c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="smart_home_simulator")
        if USER:
            self.c.username_pw_set(USER, PASSWD)
        self.lock = threading.Lock()
        self.running = True
        self.state = {
            "living_room_light": {"power": False, "brightness": 50},
            "bedroom_light": {"power": False, "brightness": 70},
            "kitchen_light": {"power": False, "brightness": 60},
            "kitchen_dimmer": {"power": False, "level": 0, "target": 0},
            "thermostat": {"current": 21.0, "target": 22.0, "heating": False},
            "motion_detector": {"motion": False},
            "door_sensor": {"open": False},
            "smart_socket": {"power": False, "consumption": 0},
        }

    # ---------- публікація ----------
    def pub(self, topic, payload, retain=True):
        self.c.publish(f"smarthome/{topic}", str(payload), qos=1, retain=retain)

    def publish_device(self, name):
        s = self.state[name]
        if name in LIGHTS:
            self.pub(f"{name}/state", "ON" if s["power"] else "OFF")
            self.pub(f"{name}/brightness", s["brightness"])
        elif name == "kitchen_dimmer":
            self.pub("kitchen_dimmer/state", "ON" if s["power"] else "OFF")
            self.pub("kitchen_dimmer/level", s["level"])
        elif name == "thermostat":
            self.pub("thermostat/current_temp", f"{s['current']:.1f}")
            self.pub("thermostat/target_temp", f"{s['target']:.1f}")
            self.pub("thermostat/heating", "ON" if s["heating"] else "OFF")
        elif name == "smart_socket":
            self.pub("smart_socket/state", "ON" if s["power"] else "OFF")
            self.pub("smart_socket/power", s["consumption"])
        elif name == "motion_detector":
            self.pub("motion_detector/state", "ON" if s["motion"] else "OFF", retain=False)
        elif name == "door_sensor":
            self.pub("door_sensor/state", "OPEN" if s["open"] else "CLOSED")

    # ---------- команди ----------
    def on_connect(self, client, userdata, flags, reason_code, properties):
        print("підключено до брокера:", reason_code)
        client.subscribe("smarthome/+/set")
        client.subscribe("smarthome/+/+/set")

    def on_message(self, client, userdata, msg):
        parts = msg.topic.split("/")
        payload = msg.payload.decode().strip()
        device = parts[1]
        sub = parts[2] if len(parts) == 4 else None
        print(f"команда: {msg.topic} = {payload}")
        with self.lock:
            self.handle(device, sub, payload)

    def handle(self, device, sub, value):
        if device not in self.state:
            return
        s = self.state[device]
        if device in LIGHTS:
            if sub == "brightness" and value.isdigit():
                s["brightness"] = max(0, min(100, int(value)))
                s["power"] = s["brightness"] > 0 or s["power"]
            elif sub is None and value in ("ON", "OFF"):
                s["power"] = value == "ON"
            self.publish_device(device)
        elif device == "kitchen_dimmer":
            if sub == "level" and value.isdigit():
                s["target"] = max(0, min(100, int(value)))   # до цілі рухає потік fade_loop
            elif sub is None and value in ("ON", "OFF"):
                s["target"] = 100 if value == "ON" else 0
        elif device == "thermostat":
            try:
                s["target"] = max(10.0, min(30.0, float(value)))
            except ValueError:
                return
            self.publish_device(device)
        elif device == "smart_socket" and value in ("ON", "OFF"):
            s["power"] = value == "ON"
            if not s["power"]:
                s["consumption"] = 0
            self.publish_device(device)

    # ---------- імітація ----------
    def fade_loop(self):
        """Димер змінює рівень на 5 % за крок, тому регулювання плавне."""
        while self.running:
            with self.lock:
                d = self.state["kitchen_dimmer"]
                if d["level"] != d["target"]:
                    step = 5 if d["target"] > d["level"] else -5
                    d["level"] = max(0, min(100, d["level"] + step))
                    if abs(d["level"] - d["target"]) < 5:
                        d["level"] = d["target"]
                    d["power"] = d["level"] > 0
                    self.publish_device("kitchen_dimmer")
            pause(0.4)

    def climate_loop(self):
        while self.running:
            with self.lock:
                t = self.state["thermostat"]
                if t["current"] < t["target"] - 0.5:
                    t["heating"] = True
                    t["current"] += random.uniform(0.1, 0.3)
                elif t["current"] > t["target"] + 0.5:
                    t["heating"] = False
                    t["current"] -= random.uniform(0.1, 0.2)
                else:
                    t["heating"] = False
                    t["current"] += random.uniform(-0.1, 0.1)
                self.publish_device("thermostat")
            pause(30)

    def sensors_loop(self):
        while self.running:
            with self.lock:
                if random.random() < 0.10:
                    self.state["motion_detector"]["motion"] = True
                    self.publish_device("motion_detector")
                    threading.Timer(5.0 / SPEED, self.reset_motion).start()
                if random.random() < 0.05:
                    d = self.state["door_sensor"]
                    d["open"] = not d["open"]
                    self.publish_device("door_sensor")
                sock = self.state["smart_socket"]
                if sock["power"]:
                    sock["consumption"] = random.randint(50, 200)
                    self.pub("smart_socket/power", sock["consumption"])
            pause(10)

    def reset_motion(self):
        with self.lock:
            self.state["motion_detector"]["motion"] = False
            self.publish_device("motion_detector")

    def lights_loop(self):
        """Яскравість ввімкнених ламп трохи коливається, як у PDF."""
        while self.running:
            with self.lock:
                for n in LIGHTS:
                    s = self.state[n]
                    if s["power"]:
                        s["brightness"] = max(10, min(100, s["brightness"] + random.randint(-2, 2)))
                        self.publish_device(n)
            pause(60)

    def run(self):
        self.c.on_connect = self.on_connect
        self.c.on_message = self.on_message
        self.c.connect(HOST, PORT, 60)
        self.c.loop_start()
        for n in list(self.state):
            self.publish_device(n)
        for f in (self.fade_loop, self.climate_loop, self.sensors_loop, self.lights_loop):
            threading.Thread(target=f, daemon=True).start()
        try:
            while True:
                time.sleep(1)
        except KeyboardInterrupt:
            self.running = False
            self.c.loop_stop()
            self.c.disconnect()


if __name__ == "__main__":
    Simulator().run()
