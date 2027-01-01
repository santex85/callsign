#pragma once

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

// Своя папка на каждую проверку: их могут запускать одновременно.
class TempDir {
public:
    TempDir() {
        for (int i = 0;; ++i) {
            path_ = std::filesystem::temp_directory_path() / ("callsign_data_test_" + std::to_string(i));
            if (std::filesystem::create_directory(path_)) return;
        }
    }
    ~TempDir() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    std::filesystem::path write(const std::string& name, const std::string& text) const {
        const std::filesystem::path file = path_ / name;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
        return file;
    }
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};
