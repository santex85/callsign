#!/bin/sh
# Посмотреть бой сверху в браузере:
#   ./viewer/watch.sh             учебный бой по расписанию
#   ./viewer/watch.sh ЗАПИСЬ      записанный бой, страница ляжет рядом с записью
set -eu
root="$(cd "$(dirname "$0")/.." && pwd)"
tools="$root/build/viewer"
cmake -S "$root" -B "$root/build" >&2
cmake --build "$root/build" -j "$(getconf _NPROCESSORS_ONLN)" --target callsign_view callsign_record_sample >&2
if [ $# -eq 0 ]; then
    note="$("$tools/callsign_record_sample" "$root/data" "$tools/uchebnyj-boj.battle")"
    page="$("$tools/callsign_view" "$tools/uchebnyj-boj.battle" --note "$note")"
else
    page="$("$tools/callsign_view" "$1")"
fi
echo "$page"
if command -v open >/dev/null; then open "$page"
elif command -v xdg-open >/dev/null; then xdg-open "$page"
else echo "Открой этот файл в браузере." >&2
fi
