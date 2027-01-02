#!/bin/sh
# Проба боя внутри Unreal на Mac. Компьютер в это время ничем не занимать: игра идёт на весь экран, переключаться из неё нельзя.
#   unreal/probe.sh build                   собрать ядро и проект
#   unreal/probe.sh quick                   короткий прогон 100 на 100: проверить, что всё работает
#   unreal/probe.sh measure [100 200 500]   весь замер
#   unreal/probe.sh recheck                 короткий повтор: залпы на 500, испорченные прогоны, бой без Unreal и рядом с ним
#   unreal/probe.sh volley                  отчего залпы на 500 не укладываются: паузы, видеокарта или нагрев
#   unreal/probe.sh look [100] [battle|volley] [full|light]   посмотреть бой самому, клавиши на экране, Esc закрывает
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

screen_locked() { ioreg -n Root -d 1 | grep -q '"CGSSessionScreenIsLocked"=Yes'; }

# На заблокированном экране Unreal зависает, не открывшись на весь экран. Пока идёт замер, экран сам не гаснет.
need_screen() {
    ! screen_locked || { echo "Экран заблокирован: разблокируй Mac и запусти снова" >&2; exit 1; }
    caffeinate -d -i -w $$ &
}

# Просит закрыться, через 5 секунд закрывает силой: Unreal, зависший при запуске, на просьбу не отвечает.
stop() {
    kill "$1" 2>/dev/null || return 0
    for _ in 1 2 3 4 5; do
        sleep 1
        kill -0 "$1" 2>/dev/null || return 0
    done
    kill -9 "$1" 2>/dev/null || true
}

# имя, бойцов на сторону, бой, качество, предел кадров, секунд замера, ожидание, сцена (map, если не сказано), тени (virtual)
play() {
    name="$1"
    echo "== $name"
    ! screen_locked || { echo "$name: экран заблокирован, не запускаю" >&2; return 1; }
    sampler=
    game=
    trap 'kill ${sampler:+"$sampler"} 2>/dev/null || true; [ -z "$game" ] || stop "$game"' EXIT
    trap 'exit 130' INT  # Ctrl+C останавливает весь замер, а не один прогон
    trap 'exit 143' TERM
    "$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$project" -game -Res="$RES" -ForceRes \
        -nosplash -nosound -unattended -abslog="$OUT/$name-log.txt" \
        -CallsignLib="$lib" -CallsignData="$root/data" -Out="$OUT/$name" \
        -Side="$2" -Battle="$3" -Quality="$4" -Fps="$5" -Threads="$THREADS" -Measure="$6" -Settle="$7" -Scene="${8:-map}" -Shadows="${9:-virtual}" \
        > /dev/null 2>&1 &
    game=$!
    # Загрузка видеокарты раз в секунду, прав администратора не нужно. Заодно предел времени: первый запуск собирает шейдеры, ему дольше.
    case "$name" in warmup*) limit=900 ;; *) limit=$((180 + $6 + $7)) ;; esac
    ( seconds=0
      while [ "$seconds" -lt "$limit" ]; do
        ioreg -r -d 1 -c IOAccelerator | sed -n 's/.*"Device Utilization %"=\([0-9]*\).*/\1/p' | head -1
        sleep 1
        seconds=$((seconds + 1))
      done > "$OUT/$name-gpu-percent.txt"
      echo "$name: не закончился за $limit с, закрываю" >&2
      stop "$game" ) &
    sampler=$!
    wait "$game" || echo "игра закончилась с ошибкой, смотри $OUT/$name-log.txt" >&2
    kill "$sampler" 2>/dev/null || true
    trap - EXIT INT TERM
    ! screen_locked || { echo "$name: экран заблокировался, прогон не годится" >&2; return 1; }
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
    elif [ "$1" = rested ]; then
        echo "$3" >> "$OUT/planned.txt"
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

recheck_runs() {
    for side in 100 200 500; do plan alone "$side" battle 76; done
    plan alone 500 volley 76
    plan play 500-full-volley-60 500 volley full 60 20 5
    plan play 500-full-battle-max 500 battle full 0 10 4
    plan play 200-full-battle-max 200 battle full 0 20 5
    # Повторяются ли 14 мс на 100 против 11 на 500 (порядок обратный прежнему), и не виртуальные ли это тени от движущихся бойцов.
    plan play 100-full-battle-max 100 battle full 0 10 4
    plan play 100-full-still-max 100 still full 0 10 4
    plan play 100-full-battle-max-plain 100 battle full 0 10 4 map plain
    plan play bare-light-max 1 still light 0 10 3 empty
    plan play bare-full-max 1 still full 0 10 3 empty
}

# Честная пара: один и тот же тяжёлый бой одной и той же программой с паузами, без Unreal и рядом с голым Unreal.
# Ещё без пауз и рядом с одним занятым потоком: отчего паузы сами меняют время шага.
paced() {  # имя, бойцов на сторону, pauses или ничего
    "$build/unreal/bridge/callsign_alone" "$root/data" "$2" 10 "$THREADS" heavy "$OUT/pair-$1-$2.csv" ${3:+"$3"} > /dev/null || failed=1
}

pair_runs() {
    echo "== один бой без Unreal и рядом с ним"
    for side in 100 500; do
        paced nopauses "$side"
        paced quiet "$side" pauses
    done
    busy=
    unreal=
    trap 'kill ${busy:+"$busy"} ${unreal:+"$unreal"} 2>/dev/null || true' EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM
    ( while :; do :; done ) &
    busy=$!
    paced busythread 100 pauses
    kill "$busy"
    busy=
    play bare-beside 1 still full 60 15 3 empty &
    unreal=$!
    sleep 25  # Unreal открывается и начинает рисовать
    for side in 100 500; do paced unreal "$side" pauses; done
    kill -0 "$unreal" 2>/dev/null || { echo "Unreal закрылся раньше, чем кончился бой рядом с ним" >&2; failed=1; }
    wait "$unreal" || failed=1
    trap - EXIT INT TERM
    for side in 100 500; do paced quiet-again "$side" pauses; done  # не изменились ли условия за это время
    for file in "$OUT"/pair-*.csv; do
        awk -F, -v name="$(basename "$file" .csv)" 'NR > 2 { sum += $2; n++; if ($2 > most) most = $2; if ($6 != 0) mark = $6 }
            END { printf "%s: шаг в среднем %.2f мс, самый долгий %.1f, отпечаток %s\n", name, sum / n, most, mark }' "$file"
    done > "$OUT/pair.txt"
    cat "$OUT/pair.txt"
}

# Внутри Unreal шаг залпа замедляется постепенно, за 30 секунд вдвое. Если виноваты паузы, так же будет и без Unreal,
# если нагрузка видеокарты, то с пустой сценой и в лёгком качестве станет легче. Перед каждым прогоном Mac минуту остывает.
volley_runs() {
    plan alone 500 volley 76
    plan rested play 500-full-volley-60-empty 500 volley full 60 20 5 empty
    plan rested play 500-light-volley-60 500 volley light 60 20 5
    plan rested play 500-full-volley-60 500 volley full 60 20 5
}

rested() { sleep 60; "$@"; }

# Каждые 5 секунд: насколько система жалуется на нагрев (0: не жалуется). Прав администратора не нужно.
watch_heat() {
    while kill -0 $$ 2>/dev/null; do
        echo "$(date +%H:%M:%S) $(notifyutil -g com.apple.system.thermalpressurelevel 2>&1)"
        sleep 5
    done > "$OUT/heat.txt"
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
    need_screen
    mkdir -p "$OUT"
    describe
    mode=plan; quick_runs; mode=run
    play warmup-full 100 battle full 0 5 3
    quick_runs
    finish ;;
look)
    [ -f "$module" ] && [ -f "$lib" ] || { echo "Сначала: unreal/probe.sh build" >&2; exit 1; }
    "$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$project" -game -Res="$RES" -ForceRes \
        -nosplash -nosound -unattended -abslog="$build/look-log.txt" -CallsignLib="$lib" -CallsignData="$root/data" -Threads="$THREADS" \
        -Watch -Side="${1:-100}" -Battle="${2:-battle}" -Quality="${3:-full}" > /dev/null 2>&1 || true
    # Игра закрылась сама: сказать почему.
    ! grep -E "LogProbe: Error|Fatal error" "$build/look-log.txt" >&2 ;;
recheck)
    need_screen
    mkdir -p "$OUT"
    describe
    mode=plan; recheck_runs; mode=run
    play warmup-full 100 battle full 0 5 3
    recheck_runs
    pair_runs
    finish ;;
volley)
    need_screen
    mkdir -p "$OUT"
    describe
    mode=plan; volley_runs; mode=run
    watch_heat &  # закончится сам вместе со скриптом
    play warmup-full 100 battle full 0 5 3
    play warmup-light 100 battle light 0 5 3
    echo "== без графики, с паузами, 500, volley"
    rested "$build/unreal/bridge/callsign_alone" "$root/data" 500 76 "$THREADS" volley "$OUT/pair-quiet-volley-500.csv" pauses || failed=1
    volley_runs
    finish ;;
measure)
    need_screen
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
    sed -n '2,9p' "$0"
    exit 2 ;;
esac
