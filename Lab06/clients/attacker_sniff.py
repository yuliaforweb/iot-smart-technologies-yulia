#!/usr/bin/env python3
"""Підписка на всі топіки (#) і запис усього, що приходить. Аргумент: скільки секунд слухати."""
import sys
import time

from common import connect_or_exit, make_client

seconds = int(sys.argv[1]) if len(sys.argv) > 1 else 8
seen = []
c = make_client("attacker-sniffer")


def on_message(client, userdata, msg):
    line = f"{msg.topic} = {msg.payload.decode(errors='replace')}" + (" [retained]" if msg.retain else "")
    seen.append(line)
    print("перехоплено:", line)


c.on_message = on_message
if connect_or_exit(c):
    sys.exit(1)
res = c.subscribe("#", qos=0)
time.sleep(seconds)
topics = sorted({s.split(" = ")[0] for s in seen})
print(f"разом повідомлень: {len(seen)}, різних топіків: {len(topics)}")
for t in topics:
    print("  топік:", t)
c.loop_stop()
c.disconnect()
