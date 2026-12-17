#!/usr/bin/env python3
"""Справжній датчик температури: раз на секунду публікує значення. Працює N секунд."""
import random
import sys
import time

from common import TOPIC_TEMP, connect_or_exit, make_client

seconds = int(sys.argv[1]) if len(sys.argv) > 1 else 10
c = make_client("device-sensor")
if connect_or_exit(c):
    sys.exit(1)
for _ in range(seconds):
    t = round(21 + random.uniform(-0.5, 0.5), 1)
    info = c.publish(TOPIC_TEMP, str(t), qos=1)
    info.wait_for_publish(2)
    print(f"датчик: опублікував {t}")
    time.sleep(1)
c.loop_stop()
c.disconnect()
