#!/bin/sh
# Проверить код clang-tidy:     ./lint.sh
# Только одну папку:            ./lint.sh core/navigation
# Ошибка останавливает, о длинных функциях только сообщает. Правила в .clang-tidy.
set -eu
cd "$(dirname "$0")"
build="build-lint"
log="$build/lint.txt"
jobs="$(getconf _NPROCESSORS_ONLN)"
long="readability-function-size"

cmake -S . -B "$build" >/dev/null
part="${1:-(core|viewer|unreal/bridge)}"
files="^$PWD/${part%/}/"
if ! grep -qE "\"file\": \"${files#^}" "$build/compile_commands.json"; then
    echo "Нет файлов для проверки: $part"
    exit 1
fi
status=0
run-clang-tidy -quiet -p "$build" -j "$jobs" "$files" >"$log" 2>&1 || status=$?

# Один заголовок проверяется с каждым файлом, который его берёт, поэтому повторы убираем.
grep -E "warning: .*\[$long" "$log" | sort -u || true
grep -E "error: " "$log" | sort -u || true
if [ "$status" -ne 0 ]; then
    echo "clang-tidy нашёл ошибки или не запустился, подробно: $log"
    exit 1
fi
echo "Ошибок нет."
