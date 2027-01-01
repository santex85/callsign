// Превращает запись боя в страницу для браузера.

#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

#include "callsign/viewer/viewer.hpp"

int main(int argc, char** argv) {
    constexpr const char* usage =
        "callsign_view ЗАПИСЬ [СТРАНИЦА.html] [--note ТЕКСТ]\n"
        "  Страницу открыть в любом браузере, сеть ей не нужна. Без имени кладёт её рядом с записью.\n"
        "  --note  крупная пометка над боем, например что он учебный\n";
    std::filesystem::path record;
    std::filesystem::path page;
    std::string note;
    for (int i = 1; i < argc; ++i) {
        const std::string_view word = argv[i];
        if (word == "--note" && i + 1 < argc) note = argv[++i];
        else if (word.starts_with("-") || !page.empty()) {
            std::cerr << usage;
            return word == "--help" || word == "-h" ? 0 : 2;
        } else if (record.empty()) record = argv[i];
        else page = argv[i];
    }
    if (record.empty()) {
        std::cerr << usage;
        return 2;
    }
    if (page.empty()) page = std::filesystem::path(record).replace_extension(".html");
    try {
        // Иначе страница затёрла бы сам бой.
        if (std::filesystem::weakly_canonical(page) == std::filesystem::weakly_canonical(record)) {
            throw std::runtime_error("страница и запись это один и тот же файл");
        }
        const auto battle = callsign::open_record(record);
        const callsign::viewer::Film film = callsign::viewer::collect_film(*battle, note, record.filename().string());
        std::ofstream out(page, std::ios::binary | std::ios::trunc);
        callsign::viewer::write_page(film, out);
        out.close();
        if (!out) throw std::runtime_error("не удалось записать " + page.string());
        if (film.state != callsign::RecordState::Complete) std::cerr << "запись не целая, показан бой до места обрыва\n";
        std::cout << page.string() << "\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
