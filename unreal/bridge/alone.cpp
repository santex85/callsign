// Тот же бой через ту же границу и в том же темпе, но без графики. С этим сравнивается шаг ядра внутри Unreal.
//   callsign_alone ПАПКА_DATA БОЙЦОВ_НА_СТОРОНУ СЕКУНД ПОТОКОВ battle|heavy ФАЙЛ_ШАГОВ.csv

#include <chrono>
#include <exception>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "callsign_bridge.h"

int main(int argc, char** argv) {
    if (argc != 7) {
        std::cerr << "callsign_alone ПАПКА_DATA БОЙЦОВ_НА_СТОРОНУ СЕКУНД ПОТОКОВ battle|heavy ФАЙЛ_ШАГОВ.csv\n";
        return 2;
    }
    try {
        const std::string kind = argv[5];
        if (kind != "battle" && kind != "heavy") throw std::invalid_argument("бой бывает battle или heavy");
        const callsign_bridge& bridge = *callsign_get_bridge();
        const callsign_wish wish{argv[1], static_cast<std::uint32_t>(std::stoul(argv[2])), static_cast<std::uint32_t>(std::stoul(argv[4])),
                                 kind == "heavy" ? 1u : 0u, std::stod(argv[3])};
        callsign_battle* battle = bridge.open(&wish);
        if (battle == nullptr) throw std::runtime_error(bridge.last_error());
        const double cpu_before = bridge.process_cpu_s();
        const auto began = std::chrono::steady_clock::now();
        bridge.start(battle);
        while (bridge.finished(battle) == 0) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
        const double cpu = bridge.process_cpu_s() - cpu_before;
        const bool good = bridge.finished(battle) == 1;

        std::vector<callsign_step> steps(static_cast<std::size_t>(wish.seconds * 20.0) + 1);
        steps.resize(bridge.take_steps(battle, steps.data(), static_cast<std::uint32_t>(steps.size())));
        std::ofstream out(argv[6]);
        out << "tick,step_ms,late_ms,ended_s,active,digest\n";
        for (const callsign_step& s : steps) {
            out << s.tick << ',' << s.step_ms << ',' << s.late_ms << ',' << s.ended_s << ',' << s.active << ',' << s.digest << '\n';
        }
        callsign_info info{};
        bridge.info(battle, &info);
        bridge.close(battle);
        std::cout << "бойцов " << info.fighters << ", потоков " << info.threads << ", занято процессорных ядер в среднем " << cpu / wall << "\n"
                  << "planned_s=" << wish.seconds << "\n";
        return good && out ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
