#!/bin/sh
# Изменилось ли поведение бойцов: полные бои 8 на 12 на двух версиях и таблица «до и после».
#   tests/fights/compare.sh ДО            сравнить с последним коммитом
#   tests/fights/compare.sh ДО ПОСЛЕ      сравнить две версии: номер, ветка или метка
# Посчитанное остаётся в build/fights, второй раз та же версия не считается. Прервали: запустить снова, досчитает.
#   FIGHTS=60     боёв на версию
#   THREADS=4     боёв сразу, по умолчанию сколько потоков у компьютера
#   SQUADS=no     обе версии без отделений, каждый действует сам; SQUADS=after: отделения только у ПОСЛЕ
#   KEEP=ПАПКА    хранить итоги ещё и там, чтобы их взяли с другого компьютера
set -eu
[ $# -ge 1 ] && [ $# -le 2 ] || { sed -n '2,10s/^# \{0,1\}//p' "$0" >&2; exit 2; }
squads="${SQUADS:-yes}"
case "$squads" in yes | no | after) ;; *) echo "SQUADS: yes, no или after" >&2; exit 2 ;; esac
case "${KEEP:-}" in "" | /*) ;; *) KEEP="$PWD/$KEEP" ;; esac
cd "$(dirname "$0")/../.."
count="${FIGHTS:-60}"
jobs="$(getconf _NPROCESSORS_ONLN)"
store="$PWD/build/fights"
mkdir -p "$store"
[ -z "${KEEP:-}" ] || mkdir -p "$KEEP"
if [ $# -eq 1 ] && [ -n "$(git status --porcelain)" ]; then
    echo "Есть несохранённые правки, в сравнение они не войдут: считаю последний коммит." >&2
fi

# Есть ли отделения в боях версии $1, если их просят ($2). В старых версиях их не было.
squads_in() {
    if [ "$2" = yes ] && git grep -q form_squads "$1" -- core/app/include; then echo yes; else echo no; fi
}

# Итог зависит от ядра, чисел, сборки, самого боя, отделений и правил счёта. Поменялись только тесты: прежний итог годится.
key_of() {
    {
        git rev-parse "$1:core" "$1:data" "$1:cmake" "$1:CMakeLists.txt"
        cat tests/fights/fights.hpp tests/fights/fights.cpp viewer/live/setups.hpp viewer/live/setups.cpp | git hash-object --stdin
        "${CXX:-c++}" --version | head -n 1
        uname -sm
        echo "отделения $2"
    } | git hash-object --stdin | cut -c 1-16
}

# Сколько боёв с номерами до $2 посчитано в файле $1. Последняя строка без конца оборвана, она не в счёт.
ready_in() {
    [ -f "$1" ] || { echo 0; return; }
    lines="$(awk -F, -v most="$2" '$1 ~ /^[0-9]+$/ && $1 + 0 <= most + 0' "$1" | wc -l)"
    [ -z "$(tail -c 1 "$1")" ] || lines=$((lines - 1))
    echo $((lines))
}

# Переносит итоги из $1 в $2, только если там боёв меньше: короткая проба не должна стереть полный счёт.
share() {
    all=1000000000
    [ "$(ready_in "$1" $all)" -gt "$(ready_in "$2" $all)" ] || return 0
    cp "$1" "$2.$$"
    mv "$2.$$" "$2"
}

# Имя файла с итогами версии $1, отделения $2. Чего не хватает, досчитывает.
fights_of() {
    key="$(key_of "$1" "$2")"
    file="$store/$key.csv"
    [ -z "${KEEP:-}" ] || share "$KEEP/$key.csv" "$file"
    ready="$(ready_in "$file" "$count")"
    if [ "$ready" -lt "$count" ]; then
        work="$store/$key"
        rm -rf "$work/source"
        mkdir -p "$work/source"
        git archive "$1" | tar -x -C "$work/source"
        cmake -S tests/fights/against -B "$work/build" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCALLSIGN_VERSION_DIR="$work/source" >&2
        cmake --build "$work/build" -j "$jobs" --target callsign_fights_against >&2
        echo "Версия $(git rev-parse --short "$1"): боёв уже есть $ready из $count" >&2
        "$work/build/callsign_fights_against" play "$work/source/data" "$file" "$count" "${THREADS:-$jobs}" "$2"
        rm -rf "$work"
    else
        echo "Версия $(git rev-parse --short "$1"): бои уже посчитаны" >&2
    fi
    [ -z "${KEEP:-}" ] || share "$file" "$KEEP/$key.csv"
    echo "$file"
}

before="$(git rev-parse --verify "$1^{commit}")"
after="$(git rev-parse --verify "${2:-HEAD}^{commit}")"
squads_before="$(squads_in "$before" "$([ "$squads" = after ] && echo no || echo "$squads")")"
squads_after="$(squads_in "$after" "$([ "$squads" = no ] && echo no || echo yes)")"
was="$(fights_of "$before" "$squads_before")"
now="$(fights_of "$after" "$squads_after")"
cmake -S . -B build >&2
cmake --build build -j "$jobs" --target callsign_fights >&2
echo "До: $(git rev-parse --short "$before"), после: $(git rev-parse --short "$after"). Бой 8 на 12, $("${CXX:-c++}" --version | head -n 1), $(uname -sm)."
word() { [ "$1" = yes ] && echo есть || echo нет; }
echo "Отделения с командиром: до $(word "$squads_before"), после $(word "$squads_after")."
if [ "$was" = "$now" ]; then
    echo "Ядро и числа у обеих версий одни и те же. Второй раз бои не играли, взяты одни готовые итоги, поэтому совпадение ниже ничего не проверяет."
fi
./build/tests/fights/callsign_fights compare "$was" "$now" "$count"
