#!/bin/sh
# Посмотреть бой в Unreal: собрать и открыть. На Mac можно дважды щёлкнуть по файлу.
#   ./unreal/look.command [бойцов на сторону] [battle|volley] [full|light]
set -eu
root="$(cd "$(dirname "$0")/.." && pwd)"
PATH="$PATH:/opt/homebrew/bin:/usr/local/bin"
echo "Готовлю программу. Первый раз это занимает несколько минут." >&2
"$root/unreal/probe.sh" build
echo "Открываю Unreal. Закрыть: Esc." >&2
exec "$root/unreal/probe.sh" look "$@"
