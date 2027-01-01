#!/bin/sh
# Собрать и проверить всё:          ./check.sh
# Одну часть без остальных:         ./check.sh terrain
# Поиск ошибок памяти и потоков:    SANITIZE=address,undefined ./check.sh   или   SANITIZE=thread ./check.sh
set -eu
cd "$(dirname "$0")"
sanitize="${SANITIZE:-}"
build="build${sanitize:+-$(echo "$sanitize" | tr ',' '-')}"
jobs="$(getconf _NPROCESSORS_ONLN)"

cmake -S . -B "$build" -DCALLSIGN_SANITIZE="$sanitize"
if [ $# -eq 0 ]; then
    cmake --build "$build" -j "$jobs"
    ctest --test-dir "$build" --output-on-failure -j "$jobs"
else
    cmake --build "$build" -j "$jobs" --target "callsign_$1_tests"
    ctest --test-dir "$build" --output-on-failure --no-tests=error -R "^$1(_.*)?\$"
fi
