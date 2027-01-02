// Живой бой: считается на этом компьютере и тут же рисуется в браузере.

#include <spawn.h>
#include <sys/wait.h>

#include <algorithm>
#include <charconv>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>

#include "room.hpp"
#include "server.hpp"

extern char** environ;

namespace {

void open_browser(std::string address) {
#ifdef __APPLE__
    std::string program = "open";
#else
    std::string program = "xdg-open";
#endif
    char* const arguments[] = {program.data(), address.data(), nullptr};
    pid_t child = 0;
    int status = 1;
    if (posix_spawnp(&child, program.c_str(), nullptr, nullptr, arguments, environ) == 0) waitpid(child, &status, 0);
    if (status != 0) std::cout << "Браузер сам не открылся, открой этот адрес вручную.\n" << std::flush;
}

}  // namespace

int main(int argc, char** argv) {
    constexpr const char* usage =
        "callsign_live [--data DIR] [--port N] [--threads N] [--keep DIR] [--no-browser]\n"
        "  Открывает в браузере страницу, где выбирают карту и бойцов. Останов: Ctrl+C.\n"
        "  --port     по умолчанию любой свободный\n"
        "  --threads  по умолчанию почти все, что есть: два остаются браузеру\n"
        "  --keep     записывать каждый бой в эту папку, потом его откроет callsign_view\n";
    const unsigned all = std::max(1u, std::thread::hardware_concurrency());
    unsigned threads = all > 4 ? all - 2 : all;
    unsigned port = 0;
    std::filesystem::path data_dir = "data";
    std::filesystem::path keep;
    bool browser = true;
    for (int i = 1; i < argc; ++i) {
        const std::string_view word = argv[i];
        const auto number = [&](unsigned& value, unsigned most) {
            const std::string_view text = argv[++i];
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
            return error == std::errc{} && end == text.data() + text.size() && value <= most;
        };
        const bool has_value = i + 1 < argc;
        bool good = true;
        if (word == "--no-browser") browser = false;
        else if (has_value && word == "--data") data_dir = argv[++i];
        else if (has_value && word == "--keep") keep = argv[++i];
        else if (has_value && word == "--port") good = number(port, 65535);
        else if (has_value && word == "--threads") good = number(threads, 256) && threads > 0;
        else good = false;
        if (!good) {
            std::cerr << usage;
            return word == "--help" || word == "-h" ? 0 : 2;
        }
    }
    try {
        callsign::live::Room room(data_dir, threads, keep);
        callsign::live::Server server(static_cast<std::uint16_t>(port));
        std::cout << "\nЖивой бой: " << server.address() << "\nЧтобы закончить, закрой это окно или нажми Ctrl+C.\n" << std::flush;
        if (browser) open_browser(server.address());
        server.run([&](const callsign::live::Request& request) { return room.answer(request); });
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
