#!/usr/bin/env python3
"""Заглушка REST API метеостанції для емулятора OpenHAB (ПР3, частина з емуляцією).

Віддає /current, /status, /devices у JSON. Значення плавно змінюються,
час від часу (приблизно 1 запит із 15) заглушка відповідає 503, щоб було що перевіряти в обробці помилок.
Лише стандартна бібліотека."""
import json
import os
import math
import random
import time
from http.server import BaseHTTPRequestHandler, HTTPServer

START = time.time()


def current():
    t = time.time() - START
    # та сама "справжня" температура, що й в rules/emulator.rules (від астрономічного часу)
    true_t = 18 + 6 * math.sin(time.time() / 1800.0)
    return {
        "temperature": round(true_t + random.uniform(-0.3, 0.3), 1),
        "humidity": round(80 - true_t * 1.5 + random.uniform(-2, 2)),
        "wind": round(abs(3 + 2 * math.sin(t / 90)) + random.uniform(0, 1), 1),
    }


class H(BaseHTTPRequestHandler):
    def _send(self, code, obj):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        t0 = time.time()
        if random.randint(1, 15) == 1:
            return self._send(503, {"error": "simulated outage"})
        time.sleep(random.uniform(0.02, 0.25))        # імітація затримки
        if self.path == "/current":
            self._send(200, current())
        elif self.path == "/status":
            self._send(200, {"status": "ok", "uptime_s": int(time.time() - START),
                             "latency_ms": int((time.time() - t0) * 1000)})
        elif self.path == "/devices":
            self._send(200, {"total": 8, "online": random.randint(6, 8)})
        else:
            self._send(404, {"error": "not found"})

    def log_message(self, *a):
        pass


if __name__ == "__main__":
    HTTPServer(("0.0.0.0", int(os.environ.get("PORT", "8089"))), H).serve_forever()
