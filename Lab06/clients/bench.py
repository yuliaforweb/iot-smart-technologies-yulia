#!/usr/bin/env python3
"""Заміряє час підключення і час відправки 200 повідомлень з QoS 1 (чекаємо підтвердження кожного).
Результат у мілісекундах. Локальний брокер, тому це лише порівняння сценаріїв між собою."""
import sys
import time

from common import TOPIC_TEMP, make_client
import common

N = 200
c = make_client("bench")
t0 = time.perf_counter()
c.connect(common.HOST, common.PORT, 30)
c.loop_start()
while not c.is_connected():
    time.sleep(0.001)
t_conn = (time.perf_counter() - t0) * 1000

t1 = time.perf_counter()
for i in range(N):
    c.publish(TOPIC_TEMP, "21.5", qos=1).wait_for_publish(5)
t_pub = (time.perf_counter() - t1) * 1000
c.loop_stop()
c.disconnect()
print(f"підключення: {t_conn:.0f} мс; {N} повідомлень QoS1: {t_pub:.0f} мс ({t_pub / N:.2f} мс на повідомлення)")
