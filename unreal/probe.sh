#!/bin/sh
# Проба боя внутри Unreal на Mac. Компьютер в это время ничем не занимать: игра идёт на весь экран, переключаться из неё нельзя.
#   unreal/probe.sh build                   собрать ядро и проект
#   unreal/probe.sh quick                   короткий прогон 100 на 100: проверить, что всё работает
#   unreal/probe.sh measure [100 200 500]   весь замер
#   unreal/probe.sh look [100]              просто посмотреть бой, окно закрыть самому
# UE=папка Unreal, OUT=новая папка для результата, RES=размер экрана, THREADS=потоков ядра (0: сколько есть).
set -eu
root="$(cd "$(dirname "$0")/.." && pwd)"
UE="${UE:-/Users/Shared/Epic Games/UE_5.9}"
THREADS="${THREADS:-0}"
# Буква f: настоящий полный экран. В окне, и с ключом -fullscreen тоже, Mac держит кадры в такт экрану.
# Размер взят из тех, что есть у экрана, 1920x1080 у MacBook Pro нет.
RES="${RES:-1920x1200f}"
project="$root/unreal/CallsignProbe/CallsignProbe.uproject"
build="$root/build-unreal"
# Каждый запуск пишет в свою папку, прежние результаты не трогает.
OUT="${OUT:-$build/results-$(date +%Y%m%d-%H%M%S)}"
lib="$build/unreal/bridge/libcallsign.dylib"
module="$root/unreal/CallsignProbe/Binaries/Mac/libUnrealEditor-CallsignProbe.dylib"

build_all() {
    cmake -S "$root" -B "$build"
    cmake --build "$build" -j "$(getconf _NPROCESSORS_ONLN)" --target callsign_core_library callsign_alone
    # Build.sh отдаёт 0 и при некоторых ошибках, поэтому смотрим ещё и на слова сборщика.
    "$UE/Engine/Build/BatchFiles/Mac/Build.sh" CallsignProbeEditor Mac Development -Project="$project" -WaitMutex > "$build/unreal-build.txt" 2>&1 \
        || { tail -60 "$build/unreal-build.txt" >&2; exit 1; }
    tail -5 "$build/unreal-build.txt"
    if [ ! -f "$module" ] || ! grep -q "Result: Succeeded" "$build/unreal-build.txt"; then
        tail -60 "$build/unreal-build.txt" >&2
        echo "Проект Unreal не собрался" >&2
        exit 1
    fi
}

# имя, бойцов на сторону, бой, качество, предел кадров, секунд замера, ожидание, сцена (map, если не сказано)
play() {
    name="$1"
    echo "== $name"
    # Загрузка видеокарты раз в секунду, прав администратора не нужно.
    ( while :; do
        ioreg -r -d 1 -c IOAccelerator | sed -n 's/.*"Device Utilization %"=\([0-9]*\).*/\1/p' | head -1
        sleep 1
      done > "$OUT/$name-gpu-percent.txt" ) &
    sampler=$!
    trap 'kill "$sampler" 2>/dev/null || true' EXIT
    trap 'exit 130' INT  # Ctrl+C останавливает весь замер, а не один прогон
    trap 'exit 143' TERM
    "$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$project" -game -Res="$RES" -ForceRes \
        -nosplash -nosound -unattended -abslog="$OUT/$name-log.txt" \
        -CallsignLib="$lib" -CallsignData="$root/data" -Out="$OUT/$name" \
        -Side="$2" -Battle="$3" -Quality="$4" -Fps="$5" -Threads="$THREADS" -Measure="$6" -Settle="$7" -Scene="${8:-map}" \
        > /dev/null 2>&1 || echo "игра закончилась с ошибкой, смотри $OUT/$name-log.txt" >&2
    kill "$sampler" 2>/dev/null || true
    trap - EXIT INT TERM
    [ -f "$OUT/$name-run.txt" ] && return 0
    [ ! -f "$OUT/$name-error.txt" ] || cat "$OUT/$name-error.txt" >&2
    echo "нет результата: $name" >&2
    return 1
}

alone() {  # бойцов на сторону, бой, секунд
    echo "== без графики, $1, $2"
    "$build/unreal/bridge/callsign_alone" "$root/data" "$1" "$3" "$THREADS" "$2" "$OUT/alone-$1-$2-steps.csv" > "$OUT/alone-$1-$2-run.txt"
    cat "$OUT/alone-$1-$2-run.txt"
}

describe() {
    git -C "$root" rev-parse --short HEAD > "$OUT/version.txt"
    [ -z "$(git -C "$root" status --porcelain)" ] || echo "с несохранёнными правками" >> "$OUT/version.txt"
    { sysctl -n machdep.cpu.brand_string hw.ncpu hw.memsize; sw_vers; pmset -g batt | head -1; } > "$OUT/computer.txt"
}

summary() {
    good=0
    python3 "$root/unreal/summary.py" "$OUT" > "$OUT/summary.md" || good=1
    cat "$OUT/summary.md"
    echo "Результат: $OUT"
    return "$good"
}

# Сначала список прогонов идёт в planned.txt, потом сами прогоны: сводка по списку видит, чего не хватает.
mode=run
failed=0
plan() {
    if [ "$mode" = run ]; then
        "$@" || failed=1
    elif [ "$1" = alone ]; then
        echo "alone-$2-$3" >> "$OUT/planned.txt"
    else
        echo "$2" >> "$OUT/planned.txt"
    fi
}

quick_runs() {
    plan play 100-full-battle-max 100 battle full 0 5 3
    plan alone 100 battle 25
    plan play bare-full-max 1 still full 0 5 3 empty
}

measure_runs() {
    # Голый Unreal: пустая сцена, бой не считается. Бойцов ставим по одному, они не видны и не думают.
    for quality in full light; do
        plan play "bare-$quality-max" 1 still "$quality" 0 10 3 empty
        plan play "bare-$quality-60" 1 still "$quality" 60 10 3 empty
    done
    for side in "$@"; do
        plan alone "$side" battle 76
        plan alone "$side" heavy 76
        plan play "$side-full-battle-60-empty" "$side" battle full 60 20 5 empty    # бой считается, на экране пусто
        for quality in full light; do
            plan play "$side-$quality-still-max" "$side" still "$quality" 0 20 5    # одна графика
            plan play "$side-$quality-battle-max" "$side" battle "$quality" 0 20 5  # кадров сколько выйдет
            plan play "$side-$quality-battle-60" "$side" battle "$quality" 60 20 5  # не больше 60 кадров
        done
        plan play "$side-full-heavy-60" "$side" heavy full 60 20 5                  # никто не выбывает, все стреляют
    done
}

finish() {
    summary || failed=1
    [ "$failed" -eq 0 ] || { echo "Не всё удалось, смотри выше и в замечаниях сводки" >&2; exit 1; }
}

command="${1:-}"
[ $# -eq 0 ] || shift
case "$command" in
build)
    mkdir -p "$build"
    build_all ;;
quick)
    mkdir -p "$OUT"
    describe
    mode=plan; quick_runs; mode=run
    play warmup-full 100 battle full 0 5 3
    quick_runs
    finish ;;
look)
    mkdir -p "$OUT"
    RES=1920x1080w  # w: обычное окно
    play look "${1:-100}" battle full 60 600 5 || true ;;
measure)
    mkdir -p "$OUT"
    [ $# -gt 0 ] || set -- 100 200 500
    describe
    mode=plan; measure_runs "$@"; mode=run
    # Первый запуск собирает шейдеры, в счёт не идёт.
    play warmup-full 100 battle full 0 5 3
    play warmup-light 100 battle light 0 5 3
    measure_runs "$@"
    finish ;;
*)
    sed -n '2,7p' "$0"
    exit 2 ;;
esac
