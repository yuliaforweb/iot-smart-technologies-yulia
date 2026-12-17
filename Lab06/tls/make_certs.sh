#!/usr/bin/env bash
# Створює власний CA і серверний сертифікат для брокера (лабораторний, 365 днів).
# Результат у tls/certs: ca.crt, ca.key, server.crt, server.key.
# Ім'я хоста з аргументу (за замовчуванням localhost), воно потрапляє в SAN,
# без цього сучасні клієнти відмовляться перевіряти сертифікат.
set -euo pipefail
cd "$(dirname "$0")"
HOST="${1:-localhost}"
OUT=certs
mkdir -p "$OUT"
cd "$OUT"

# 1. Центр сертифікації: ключ і самопідписаний сертифікат
openssl genrsa -out ca.key 4096
openssl req -x509 -new -nodes -key ca.key -sha256 -days 365 \
  -subj "/C=UA/O=Lab IoT/CN=Lab IoT CA" -out ca.crt

# 2. Ключ і запит на сертифікат сервера
openssl genrsa -out server.key 2048
openssl req -new -key server.key -subj "/C=UA/O=Lab IoT/CN=${HOST}" -out server.csr

# 3. Підпис запиту нашим CA, з SAN
cat > server.ext <<EXT
subjectAltName = DNS:${HOST},DNS:localhost,IP:127.0.0.1
basicConstraints = CA:FALSE
keyUsage = digitalSignature, keyEncipherment
extendedKeyUsage = serverAuth
EXT
openssl x509 -req -in server.csr -CA ca.crt -CAkey ca.key -CAcreateserial \
  -out server.crt -days 365 -sha256 -extfile server.ext

# Mosquitto в контейнері працює не від root, тому для лабораторії ключ читається всіма.
# У реальній системі так не роблять: ключ належить користувачу брокера, права 600.
chmod 644 server.key ca.crt server.crt

openssl verify -CAfile ca.crt server.crt
openssl x509 -in server.crt -noout -subject -issuer -dates -ext subjectAltName
