#!/usr/bin/env python3
"""Прозорий TCP-ретранслятор: показує, що побачив би той, хто слухає канал між клієнтом і брокером.

Приклад: python wire_tap.py 15830 127.0.0.1 1883 8   (слухає 15830, пересилає на брокер, 8 секунд)
Клієнта підключаємо до 15830 замість брокера. Замінює tcpdump там, де немає прав на перехоплення."""
import socket
import sys
import threading
import time

listen_port, host, port, seconds = int(sys.argv[1]), sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
captured = bytearray()


def pipe(src, dst, tag):
    try:
        while True:
            data = src.recv(4096)
            if not data:
                break
            captured.extend(data)
            dst.sendall(data)
    except OSError:
        pass
    finally:
        for s in (src, dst):
            try:
                s.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass


def handle(client):
    upstream = socket.create_connection((host, port))
    threading.Thread(target=pipe, args=(client, upstream, "c2s"), daemon=True).start()
    threading.Thread(target=pipe, args=(upstream, client, "s2c"), daemon=True).start()


srv = socket.socket()
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(("127.0.0.1", listen_port))
srv.listen(5)
srv.settimeout(0.5)
end = time.time() + seconds
while time.time() < end:
    try:
        cl, _ = srv.accept()
        handle(cl)
    except socket.timeout:
        pass
time.sleep(0.5)
printable = "".join(chr(b) if 32 <= b < 127 else "." for b in captured)
print(f"перехоплено байтів: {len(captured)}")
print("як текст (непрочитні байти замінені крапками):")
print(printable[:600])
print("початок у hex:", captured[:48].hex(" "))
