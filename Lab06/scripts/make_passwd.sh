#!/usr/bin/env bash
# Створює файл паролів для сценаріїв 2 і 3. Паролі генеруються випадково і
# лежать у scripts/.secrets (у git не потрапляють), тож у репозиторії паролів нема.
set -euo pipefail
cd "$(dirname "$0")"
umask 077
: > .secrets
: > ../broker/passwd
for u in admin sensor lamp; do
  p="$(openssl rand -base64 12 | tr -d '/+=')"
  echo "${u}=${p}" >> .secrets
  docker run --rm -v "$PWD/../broker:/b" eclipse-mosquitto:2.0 mosquitto_passwd -b /b/passwd "$u" "$p" >/dev/null 2>&1
done
chmod 644 ../broker/passwd
echo "створено broker/passwd і scripts/.secrets (користувачі: admin, sensor, lamp)"
