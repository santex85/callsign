#pragma once

#include <filesystem>
#include <random>
#include <string>
#include <system_error>

namespace support {

// Временная папка, своя у каждой проверки: наборы могут идти на одном компьютере одновременно.
// Убирается, даже если проверка упала.
struct TempFolder {
    TempFolder() {
        std::random_device random;
        do {
            path = std::filesystem::temp_directory_path() / ("callsign_test_" + std::to_string(random()));
        } while (!std::filesystem::create_directory(path));  // false: такая уже есть
    }
    ~TempFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;

    std::filesystem::path path;
};

}  // namespace support
