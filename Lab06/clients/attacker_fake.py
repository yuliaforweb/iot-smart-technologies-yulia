#!/usr/bin/env python3
"""Публікація фальшивого значення від імені датчика."""
import sys

from common import TOPIC_TEMP, connect_or_exit, make_client

value = sys.argv[1] if len(sys.argv) > 1 else "99.9"
c = make_client("attacker-fake-sensor")
if connect_or_exit(c):
    sys.exit(1)
info = c.publish(TOPIC_TEMP, value, qos=1)
info.wait_for_publish(3)
print(f"відправлено фальшиву температуру {value} у {TOPIC_TEMP}, rc={info.rc}")
c.loop_stop()
c.disconnect()
