#pragma once

#include <filesystem>
#include <fstream>
#include <string>

#include "../support/temp_folder.hpp"

// Временная папка, в которую проверка кладёт свои файлы.
class TempDir {
public:
    std::filesystem::path write(const std::string& name, const std::string& text) const {
        const std::filesystem::path file = folder_.path / name;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
        return file;
    }
    const std::filesystem::path& path() const { return folder_.path; }

private:
    support::TempFolder folder_;
};
