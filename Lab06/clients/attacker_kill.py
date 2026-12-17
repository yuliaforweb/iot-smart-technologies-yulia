#!/usr/bin/env python3
"""Команда OFF у топік лампи."""
import sys

from common import TOPIC_LAMP_SET, connect_or_exit, make_client

cmd = sys.argv[1] if len(sys.argv) > 1 else "OFF"
c = make_client("attacker-kill")
if connect_or_exit(c):
    sys.exit(1)
info = c.publish(TOPIC_LAMP_SET, cmd, qos=1)
info.wait_for_publish(3)
print(f"відправлено команду {cmd} у {TOPIC_LAMP_SET}")
c.loop_stop()
c.disconnect()
