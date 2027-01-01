// Записывает учебный бой в файл.

#include <exception>
#include <iostream>

#include "callsign/journal/journal.hpp"
#include "sample_battle.hpp"

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "callsign_record_sample ПАПКА_DATA ЗАПИСЬ\n";
        return 2;
    }
    try {
        callsign::sample::play_sample_battle(argv[1], callsign::make_journal(argv[2]));
        std::cout << callsign::sample::note << "\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
