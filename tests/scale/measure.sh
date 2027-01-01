#!/bin/sh
# Долгий замер больших боёв, в ./check.sh не входит:
#   tests/scale/measure.sh                 100 на 100, 200 на 200 и 500 на 500
#   tests/scale/measure.sh 100             только 100 на 100
# По умолчанию 5 секунд боя; столбец «99 из 100 не дольше» заполняется с десяти.
#   SECONDS_OF_BATTLE=20 THREADS=1,4 tests/scale/measure.sh 100
# Итог таблицами Markdown. Компьютер в это время ничем не занимать.
set -eu
cd "$(dirname "$0")/../.."
cmake -S . -B build >&2
cmake --build build -j "$(getconf _NPROCESSORS_ONLN)" --target callsign_measure >&2
[ $# -gt 0 ] || set -- 100 200 500
echo "Версия $(git rev-parse --short HEAD)$([ -z "$(git status --porcelain)" ] || echo ' с несохранёнными правками')"
failed=0
# Каждый бой отдельной программой, иначе память больших боёв попала бы в меньшие.
measure() {
    ./build/tests/scale/callsign_measure --seconds "${SECONDS_OF_BATTLE:-5}" --threads "${THREADS:-1,4,8,15}" "$@" || failed=1
}
for side in "$@"; do
    measure --side "$side" --map open --light day                         # худший случай для зрения
    measure --side "$side" --map copies --light day
    measure --side "$side" --map copies --light night
    measure --side "$side" --map copies --light day --fire volley --record no   # все сразу ищут укрытие
done
[ "$failed" -eq 0 ] || { echo "Есть бой, который не повторился или не посчитался." >&2; exit 1; }
