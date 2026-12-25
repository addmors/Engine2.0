#pragma once

#include "EditorPanel.hpp"
#include <imgui.h>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace editor::detail {
// Settings are local cache data, never part of the game document.
struct Settings {
    std::filesystem::path file;
    std::array<bool, magic_enum::enum_count<Panel>()> visible = [] {
        std::array<bool, magic_enum::enum_count<Panel>()> values{};
        values.fill(true);
        return values;
    }();
    bool reset = true;
    std::string layout;
    static uint64_t checksum(const std::string& text) {
        uint64_t value = 14695981039346656037ULL;
        for (const unsigned char byte : text) { value = (value ^ byte) * 1099511628211ULL; }
        return value;
    }
    void load(const std::filesystem::path& cache) {
        file = cache / "editor" / "workspace-v1.ini";
        visible.fill(true); reset = true; layout.clear();
        std::ifstream input(file, std::ios::binary);
        if (!input) { return; }
        if (std::filesystem::file_size(file) > 1024 * 1024) { return; }
        std::string header;
        std::getline(input, header);
        std::istringstream fields(header);
        std::string magic; unsigned version = 0, mask = 0; uint64_t sum = 0;
        if (!(fields >> magic >> version >> mask >> sum) || magic != "CandyEditor" || version != 1 || mask >= (1U << visible.size())) { return; }
        std::string candidate{std::istreambuf_iterator<char>{input}, {}};
        if (candidate.size() > 1024 * 1024 || checksum(candidate) != sum
            || candidate.find("[Docking][Data]") == std::string::npos) { return; }
        for (size_t i = 0; i < visible.size(); ++i) { visible[i] = (mask & (1U << i)) != 0; }
        layout = std::move(candidate); reset = false;
    }
    void save() const {
        size_t length = 0;
        const char* bytes = ImGui::SaveIniSettingsToMemory(&length);
        const std::string data{bytes, length};
        unsigned mask = 0;
        for (size_t i = 0; i < visible.size(); ++i) { if (visible[i]) { mask |= 1U << i; } }
        std::filesystem::create_directories(file.parent_path());
        auto temporary = file; temporary += ".tmp";
        {
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            output << "CandyEditor 1 " << mask << ' ' << checksum(data) << '\n' << data;
            output.flush();
            if (!output) { throw std::runtime_error("Cannot save editor workspace"); }
        }
        // A failed settings write can safely fall back to the default layout.
        std::filesystem::copy_file(temporary, file, std::filesystem::copy_options::overwrite_existing);
        std::filesystem::remove(temporary);
    }
};

} // namespace editor::detail
