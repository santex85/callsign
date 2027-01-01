#pragma once

// Граница между ядром боя и Unreal. Только простые типы C: Unreal не видит типов ядра, а ядро ничего не знает об Unreal.
// Ядро собирается отдельной библиотекой, потому что Unreal подменяет в своих модулях выделение памяти (new и delete).
//
// Единицы ядра: метры, X на восток, Y на север, Z вверх, углы в радианах от +X к +Y.
// Строки принадлежат библиотеке. Исключения наружу не выходят.

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CALLSIGN_BRIDGE_VERSION 2

typedef struct callsign_battle callsign_battle;

typedef struct {
    const char* data_dir;   // папка data/
    uint32_t per_side;      // бойцов на сторону
    uint32_t threads;       // потоков у ядра, 0: сколько есть у процессора
    uint32_t kind;          // 0 обычный бой; 1 тяжёлый: все стреляют по расписанию, никто не выбывает;
                            // 2 залпы: раз в две секунды пуля рядом с каждым в один шаг, никто не выбывает
    double seconds;         // сколько секунд боя, дальше расчёт останавливается
    uint32_t no_pauses;     // 1: считать без пауз, так быстро, как выходит. 0: 20 шагов в секунду
} callsign_wish;

typedef struct {
    float width_m, depth_m, cell_m;
    uint32_t tiles_x, tiles_y;  // участки земли
    uint32_t obstacles;
    uint32_t fighters;
    uint32_t threads;           // сколько потоков ядро взяло на деле
} callsign_info;

typedef struct {
    float min[3], max[3];
    uint32_t material;  // 0 земля, 1 дерево, 2 кирпич, 3 бетон, 4 металл, 5 листва
} callsign_obstacle;

typedef struct {
    float position[3];
    float facing_rad;
    float half_length_m, half_width_m, top_m, muzzle_m;  // размеры тела в этой позе
    uint32_t side;                                       // 0 свои, 1 чужие
    uint32_t active;                                     // 0: выбыл
} callsign_fighter;

typedef struct {
    float position[3];
    float velocity[3];  // м/с
} callsign_bullet;

// Снимок после одного шага. Массивы живут до следующего вызова look с этим же боем.
typedef struct {
    int64_t tick;
    double age_s;  // сколько прошло с готовности снимка, по настоящим часам
    uint32_t fighters, bullets;
    const callsign_fighter* before;  // на шаг раньше, чтобы показать движение плавно
    const callsign_fighter* now;
    const callsign_bullet* flying;
} callsign_view;

// Один посчитанный шаг.
typedef struct {
    int64_t tick;
    double step_ms;   // сам расчёт
    double late_ms;   // насколько позже своего времени шаг закончился, 0: вовремя
    double ended_s;   // когда закончился, секунд от начала боя по настоящим часам
    uint64_t digest;  // отпечаток боя, раз в секунду боя, в остальных строках 0
    uint32_t active;  // бойцов в строю
} callsign_step;

// Кусок земли: сетка вершин. Три числа на вершину, три номера на треугольник, обход против часовой стрелки, если смотреть сверху.
typedef struct {
    uint32_t vertices, indices;
    const float* positions;
    const float* normals;
    const uint32_t* triangles;
    uint64_t same_shape;  // у одинаковых по форме участков совпадает
    float origin[3];      // positions отсчитаны отсюда
} callsign_ground;

typedef struct {
    uint32_t version;
    callsign_battle* (*open)(const callsign_wish* wish);  // NULL: ошибка, текст в last_error
    void (*close)(callsign_battle* battle);
    const char* (*last_error)(void);                      // последняя ошибка open или ground в этом потоке
    void (*info)(const callsign_battle* battle, callsign_info* out);
    void (*obstacle)(const callsign_battle* battle, uint32_t index, callsign_obstacle* out);
    // step_cells: одна вершина на столько клеток, 1 подробно. Массивы живут до следующего вызова ground. 0: ошибка.
    int (*ground)(callsign_battle* battle, uint32_t tile_x, uint32_t tile_y, uint32_t step_cells, callsign_ground* out);
    void (*start)(callsign_battle* battle);               // пустить бой в своём потоке, 20 шагов в секунду
    void (*look)(callsign_battle* battle, callsign_view* out);
    uint32_t (*take_steps)(callsign_battle* battle, callsign_step* out, uint32_t room);  // отдаёт и забывает
    int (*finished)(const callsign_battle* battle);       // 1: бой посчитан, 2: расчёт оборвался ошибкой
    double (*process_cpu_s)(void);                        // процессорное время всей программы, сумма по потокам
} callsign_bridge;

#if defined(__GNUC__)
__attribute__((visibility("default")))
#endif
const callsign_bridge* callsign_get_bridge(void);

#ifdef __cplusplus
}
#endif
