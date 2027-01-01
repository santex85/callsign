#!/bin/sh
# Посмотреть, как два разных бойца ведут себя под одним обстрелом:
#   ./tests/pair/watch.sh [СКОЛЬКО_БОЁВ]
# Печатает сравнение и открывает две страницы. Всё лежит в build/pair.
set -eu
root="$(cd "$(dirname "$0")/../.." && pwd)"
out="$root/build/pair"
cmake -S "$root" -B "$root/build" >&2
cmake --build "$root/build" -j "$(getconf _NPROCESSORS_ONLN)" --target callsign_view callsign_pair_record >&2
"$root/build/tests/pair/callsign_pair_record" "$out" "${1:-80}"
note="Двое рядом под одним обстрелом. Их решения настоящие. Двое напротив это манекены: стреляют по расписанию и ранить не могут. Попадания в них отмечены, но ран не оставляют."
for name in master-i-malyok kremen-i-lis; do
    page="$("$root/build/viewer/callsign_view" "$out/$name.battle" --note "$note")"
    echo "$page"
    if command -v open >/dev/null; then open "$page"
    elif command -v xdg-open >/dev/null; then xdg-open "$page"
    fi
done
