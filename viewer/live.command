#!/bin/sh
# Живой бой: собрать, запустить и открыть в браузере. На Mac можно дважды щёлкнуть по файлу.
#   ./viewer/live.command            ключи: --port N, --threads N, --keep ПАПКА, --no-browser
set -eu
root="$(cd "$(dirname "$0")/.." && pwd)"
PATH="$PATH:/opt/homebrew/bin:/usr/local/bin"
echo "Готовлю программу. Первый раз это занимает пару минут." >&2
cmake -S "$root" -B "$root/build" >/dev/null
cmake --build "$root/build" -j "$(getconf _NPROCESSORS_ONLN)" --target callsign_live >&2
exec "$root/build/viewer/callsign_live" --data "$root/data" "$@"
