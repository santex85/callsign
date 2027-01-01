"""Сводит прогоны пробы в таблицы Markdown: python3 unreal/summary.py ПАПКА_С_РЕЗУЛЬТАТАМИ"""
import csv
import statistics
import sys
from pathlib import Path

STEP_LIMIT_MS = 50.0
STEPS_PER_SECOND = 20
SHOT_PAUSE_S = 1.0  # столько после снимка экрана шаги не считаем: снимок мешает и им
CAMERAS = {"top": "весь бой сверху", "command": "вид командира", "shoulder": "из-за плеча"}
BATTLES = {"still": "бой стоит", "battle": "обычный", "heavy": "тяжёлый"}


def percentile(values, share):
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, int(len(ordered) * share))]


def mean_of(rows, column):
    return statistics.mean(float(row[column]) for row in rows)


def read_csv(path):
    with open(path, encoding="utf-8") as file:
        return list(csv.DictReader(file))


def read_run(path):
    return dict(line.split("=", 1) for line in path.read_text(encoding="utf-8").splitlines() if "=" in line)


def number(value, digits=1):
    return f"{value:.{digits}f}".replace(".", ",")


def row(*cells):
    return "| " + " | ".join(str(cell) for cell in cells) + " |"


def side_of(run):
    return "нет" if run["battle"] == "still" and run["scene"] == "empty" else run["side"]


def picture_of(run):
    return run["quality"] + (", пустая сцена" if run["scene"] == "empty" else "")


def limit_of(run):
    return "нет" if float(run["fps_limit"]) == 0 else run["fps_limit"]


def camera_rows(run, frames):
    """Одна строка на камеру: кадры, части кадра, процессор."""
    rows = []
    for camera, title in CAMERAS.items():
        head = [side_of(run), picture_of(run), BATTLES[run["battle"]], limit_of(run), title]
        part = [f for f in frames if f["camera"] == camera and f["measured"] == "1"]
        if len(part) < 2:
            rows.append(row(*head, "нет кадров", *[""] * 6))
            continue
        times = [float(f["frame_ms"]) for f in part]
        wall = float(part[-1]["time_s"]) - float(part[0]["time_s"])
        cores = (float(part[-1]["cpu_s"]) - float(part[0]["cpu_s"])) / wall
        rows.append(row(
            *head,
            number(1000 / statistics.mean(times), 0),
            f"{number(statistics.mean(times))} / {number(percentile(times, 0.99))} / {number(max(times))}",
            number(mean_of(part, "game_ms")), number(mean_of(part, "render_ms")), number(mean_of(part, "gpu_ms")),
            number(cores), number(mean_of(part, "triangles") / 1e6, 2)))
    return rows


def without_shots(steps, frames):
    """Шаги без тех, что попали на снимок экрана."""
    shots = [float(f["time_s"]) for f in frames if f["shot"] == "1"]

    def touched(step):
        ended = float(step["ended_s"])
        began = ended - float(step["step_ms"]) / 1000
        return any(ended >= shot and began <= shot + SHOT_PAUSE_S for shot in shots)

    return [s for s in steps if not touched(s)]


def lost_steps(steps, seconds):
    """Чего не хватает до боя такой длины: не досчитано в конце и пропущено в середине. Один шаг мог ещё считаться."""
    last = max((int(s["tick"]) for s in steps), default=0)
    found = []
    missing = int(seconds * STEPS_PER_SECOND + 1e-6) - last
    if missing > 1:
        found.append(f"ЯДРО НЕ УСПЕЛО: к концу не посчитано шагов {missing}, «остаётся» считано только по готовым")
    if last != len(steps):
        found.append(f"в таблице шагов не хватает строк: {last - len(steps)}")
    return found


def held_back(frames):
    """Без предела кадр не должен быть заметно длиннее самой долгой из своих частей."""
    found = []
    for camera, title in CAMERAS.items():
        part = [f for f in frames if f["camera"] == camera and f["measured"] == "1"]
        if len(part) < 2:
            continue
        frame = mean_of(part, "frame_ms")
        longest = max(mean_of(part, column) for column in ("game_ms", "render_ms", "rhi_ms", "gpu_ms"))
        if frame > longest * 1.2 and frame > longest + 1:
            found.append(f"{title}: кадр {number(frame)} мс, а самая долгая его часть {number(longest)} мс, "
                         "кадры что-то держит (экран, сглаживание) или потокам не хватает процессора")
        usual = statistics.median(float(f["frame_ms"]) for f in part)
        for rate in (60, 120):
            if abs(usual * rate / 1000 - 1) < 0.01:
                found.append(f"{title}: обычный кадр ровно как у экрана на {rate} в секунду, возможно, его держит экран")
    return found


def step_row(side, battle, label, steps, alone=None):
    steps = [s for s in steps if int(s["tick"]) > 1]  # первый шаг особый: все решают сразу
    times = [float(s["step_ms"]) for s in steps]
    slower = ""
    if alone:
        same = {s["tick"]: float(s["step_ms"]) for s in alone}
        pairs = [(float(s["step_ms"]), same[s["tick"]]) for s in steps if s["tick"] in same]
        if pairs:  # те же самые шаги того же боя
            slower = number(sum(a for a, _ in pairs) / sum(b for _, b in pairs), 2)
    mean, worst = statistics.mean(times), max(times)
    return row(side, BATTLES[battle], label, number(mean), number(percentile(times, 0.99)), number(worst), number(STEP_LIMIT_MS - mean),
               number(STEP_LIMIT_MS - worst), f"{sum(t > STEP_LIMIT_MS for t in times)} из {len(times)}",
               number(max(float(s["late_ms"]) for s in steps)), slower)


def warnings(name, run, frames, steps, alone):
    found = []
    planned = float(run["planned_s"])
    if not frames or float(frames[-1]["time_s"]) < planned - 1:
        found.append("кадры записаны не до конца")
    if float(run["fps_limit"]) == 0:
        if run["smooth_frame_rate"] != "0" or run["fixed_frame_rate"] != "0" or run["r.VSync"] != "0":
            found.append("предел кадров не снят: включено сглаживание, постоянная частота или ожидание экрана")
        found += held_back(frames)
    measured = [f for f in frames if f["measured"] == "1"]
    if any(f["focus"] == "0" for f in measured):
        found.append("окно теряло фокус, система могла его притормозить")
    if any(f["shaders_left"] != "0" for f in measured):
        found.append("во время замера собирались шейдеры")
    if any(float(f["gpu_ms"]) == 0 for f in measured):
        found.append("есть кадры без времени видеокарты")
    if run["battle"] != "still":
        found += lost_steps(steps, float(frames[-1]["time_s"]) if frames else planned)
        if run["core_state"] == "2":
            found.append("расчёт боя оборвался ошибкой")
        digests = {s["tick"]: s["digest"] for s in alone or [] if s["digest"] != "0"}
        common = [s for s in steps if s["digest"] != "0" and s["tick"] in digests]
        if not common:
            found.append("бой не с чем сверить")
        elif any(s["digest"] != digests[s["tick"]] for s in common):
            found.append("БОЙ ДРУГОЙ, чем без графики")
    return [f"- {name}: {text}." for text in found]


def table(titles, rows):
    return "\n".join([row(*titles), row(*["---"] * len(titles)), *rows])


def finished_runs(folder):
    """Имена прогонов, от которых остались все файлы."""
    def whole(name):
        parts = ("run.txt", "steps.csv") if name.startswith("alone-") else ("run.txt", "steps.csv", "frames.csv")
        return all((folder / f"{name}-{part}").exists() for part in parts)

    names = [p.name[:-len("-run.txt")] for p in folder.glob("*-run.txt")]
    return {name for name in names if not name.startswith("warmup-") and whole(name)}


def main(folder):
    """Отдаёт False, если какого-то прогона нет."""
    done = finished_runs(folder)
    if not any(not name.startswith("alone-") for name in done):
        sys.exit(f"Нет ни одного прогона с графикой: {folder}")
    frame_rows, gpu_rows, notes = [], [], []
    plan = folder / "planned.txt"
    lost = [name for name in plan.read_text(encoding="utf-8").split() if name not in done] if plan.exists() else []
    notes += [f"- {name}: ПРОГОНА НЕТ." for name in lost]
    if not plan.exists():
        notes.append("- Нет списка прогонов planned.txt: все ли на месте, неизвестно.")

    alone = {}
    for name in sorted(n for n in done if n.startswith("alone-")):
        _, side, battle = name.split("-")
        steps = read_csv(folder / f"{name}-steps.csv")
        notes += [f"- {name}: {text}." for text in lost_steps(steps, float(read_run(folder / f"{name}-run.txt")["planned_s"]))]
        if steps:
            alone[side, battle] = steps
    steps_rows = [(int(side), battle, 0, step_row(side, battle, "без графики", steps)) for (side, battle), steps in alone.items()]

    runs = [(read_run(folder / f"{name}-run.txt"), name) for name in done if not name.startswith("alone-")]
    runs.sort(key=lambda r: (int(r[0]["side"]), r[0]["battle"], r[0]["scene"], r[0]["quality"], float(r[0]["fps_limit"]), r[1]))
    for order, (run, name) in enumerate(runs, 1):
        frames = read_csv(folder / f"{name}-frames.csv")
        steps = read_csv(folder / f"{name}-steps.csv")
        pair = alone.get((run["side"], run["battle"]))
        frame_rows += camera_rows(run, frames)
        clean = without_shots(steps, frames)
        if len(clean) > 1:
            label = f"{picture_of(run)}, предел кадров {limit_of(run)}"
            steps_rows.append((int(run["side"]), run["battle"], order, step_row(run["side"], run["battle"], label, clean, pair)))
        notes += warnings(name, run, frames, steps, pair)
        gpu = folder / f"{name}-gpu-percent.txt"
        samples = [int(x) for x in gpu.read_text().split()] if gpu.exists() else []
        if samples:
            gpu_rows.append(row(name, number(statistics.median(samples), 0), max(samples)))

    for file in ("version.txt", "computer.txt"):
        if (folder / file).exists():
            print("- " + ", ".join((folder / file).read_text().splitlines()))
    for title in ("engine", "build", "gpu", "resolution", "core_threads", "smooth_frame_rate", "r.VSync"):
        print(f"- {title}: {', '.join(sorted({run.get(title, '?') for run, _ in runs}))}")
    print("\n## Кадры\n\nКамеры идут по очереди и снимают разные минуты боя. Строки камер в бою между собой прямо не сравнивать, "
          "только с той же камерой в другом прогоне.\n")
    print(table(["На сторону", "Качество", "Бой", "Предел кадров", "Камера", "Кадров в секунду", "Кадр, мс: средний / 99 из 100 / самый долгий",
                 "Игровой поток, мс", "Поток рисования, мс", "Видеокарта, мс", "Занято ядер процессора", "Треугольников, млн"], frame_rows))
    print("\n## Шаг ядра\n\nПредел 50 мс. «Медленнее» сравнивает те же шаги того же боя с прогоном без графики. "
          "Первый шаг и секунда после каждого снимка экрана не в счёт.\n")
    print(table(["На сторону", "Бой", "Графика", "В среднем, мс", "99 из 100", "Самый долгий", "Остаётся в среднем", "Остаётся в худшем шаге",
                 "Дольше 50 мс", "Наибольшее опоздание, мс", "Медленнее, раз"], [r[3] for r in sorted(steps_rows, key=lambda r: r[:3])]))
    if gpu_rows:
        print("\n## Загрузка видеокарты по данным системы, %\n\nВместе с запуском и ожиданием.\n")
        print(table(["Прогон", "Обычно", "Больше всего"], gpu_rows))
    print("\n## Замечания\n")
    print("\n".join(notes) if notes else "Нет: все прогоны на месте, шаги посчитаны все, окно было впереди, шейдеры готовы, бой совпал с прогоном без графики.")
    return not lost


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    sys.exit(0 if main(Path(sys.argv[1])) else 1)
