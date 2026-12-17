#!/usr/bin/env python3
"""Лампа (виконавчий пристрій): слухає home/lamp/set. Команда OFF вимикає її."""
import sys
import time

from common import TOPIC_LAMP_SET, TOPIC_LAMP_STATE, connect_or_exit, make_client

seconds = int(sys.argv[1]) if len(sys.argv) > 1 else 15
state = {"v": "ON"}
c = make_client("device-lamp")


def on_message(client, userdata, msg):
    cmd = msg.payload.decode(errors="replace")
    print(f"лампа: отримала команду {cmd!r}")
    if cmd in ("ON", "OFF"):
        state["v"] = cmd
        client.publish(TOPIC_LAMP_STATE, cmd, qos=1, retain=True)
        print(f"лампа: тепер {cmd}")


c.on_message = on_message
if connect_or_exit(c):
    sys.exit(1)
c.subscribe(TOPIC_LAMP_SET, qos=1)
c.publish(TOPIC_LAMP_STATE, "ON", qos=1, retain=True)
time.sleep(seconds)
print(f"лампа: підсумковий стан {state['v']}")
c.loop_stop()
c.disconnect()
