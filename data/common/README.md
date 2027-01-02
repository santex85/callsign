# Как писать файлы данных

Формат [TOML](https://toml.io/ru/). Читает их `core/data`. Любая ошибка называет файл и строку, незнакомое поле тоже ошибка.

## Число

```toml
[sources]
weg = "https://..."

[numbers]
near_miss_m = { value = 1, min = 1, max = 3, source = "weg", comment = "с. 12" }
blink_s     = { value = 2, min = 1, max = 5, provisional = "догадка, измерений не нашли" }
trait_step  = { value = 1, min = 1, max = 1, design = "так решили для прототипа" }
```

- `value`, `min`, `max` обязательны. При настройке число меняют только внутри диапазона.
- Нужна ровно одна пометка: `source` (имя из `[sources]` или список имён), `provisional` или `design`.
- `source` относится к `value`. Диапазон обычно предлагаем мы сами. Если источник его даёт или с числом что-то не так, писать в `comment`.
- Единицы пишем в конце имени: `_m`, `_s`, `_mps`, `_rpm`, `_kg`.

## Где что лежит

| Файл | Чем читать | Что внутри |
| --- | --- | --- |
| `data/<часть>/любое.toml` | `load_parameters` | `[sources]`, `[numbers]`: числа одной части |
| `data/common/weapons.toml`, `threats.toml` | `load_catalog("data")` | список оружия и угроз, общие свойства |
| `data/<часть>/weapons.toml`, `threats.toml` | там же | числа части про это оружие: `name` и `numbers` |
| `data/common/body.toml` | там же | размеры тела для каждой позы |
| `data/common/flares.toml` | там же | осветительные мины |
| `data/common/fighters.toml` | `load_fighters` | бойцы, черты от 1 до 5, друг (`friend`) и личный страх (`personal_fear`), оба не обязательны |
| карта | `load_map` | см. ниже |

Часть добавляет оружию своё число, не трогая общий файл. Задать одно число в двух файлах нельзя.

```toml
# data/ballistics/weapons.toml
[[weapon]]
name = "АК-74"
[weapon.numbers]
spread_mrad = { value = 1, min = 0.5, max = 2, provisional = "пример" }
```

## Бойцы, размеры тела и карты

Здесь одинаковых чисел много, поэтому диапазон и пометка пишутся один раз на поле, в таблице `[marks]`. Голое число без неё не загрузится.

```toml
size_m = [100, 100]      # стороны кратны 25 м
base_height_m = 0

[marks]
size_m        = { min = 25, max = 100, design = "карта прототипа" }
base_height_m = { min = 0, max = 0, design = "уровень поля" }
from_m        = { min = 0, max = 100, design = "место на карте" }
to_m          = { min = 0, max = 100, design = "место на карте" }
width_m       = { min = 0.25, max = 20, design = "пример" }
height_m      = { min = -2, max = 1, design = "пример" }
slope_m       = { min = 0, max = 10, design = "пример" }
min_m         = { min = -2, max = 100, design = "место на карте" }
max_m         = { min = -2, max = 100, design = "место на карте" }

[[strip]]                # полоса земли: окоп, бруствер, лощина
from_m = [20, 30]
to_m = [30, 30]
width_m = 1
height_m = -1.1          # высота дна, а не глубина от поверхности
slope_m = 0              # на какой ширине по бокам земля возвращается к прежней высоте

[[obstacle]]             # коробка вдоль осей, высота тоже от нуля карты
min_m = [40, 50, 0]
max_m = [42, 51, 1.5]
material = "wood"        # soil, wood, brick, concrete, metal, foliage
```

Полосы ложатся по порядку, следующая поверх предыдущей. Поэтому сначала бруствер, потом окоп. Концы полос круглые.
