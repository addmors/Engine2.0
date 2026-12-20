#include "EditorSelfTest.hpp"
#include "WorkspaceSettings.hpp"
#include <engine/assets/AssetRegistry.hpp>
#include <engine/core/Log.hpp>
#include <algorithm>

bool selftest::runEditorSettings() {
    using editor::detail::Settings;
    const auto root = std::filesystem::temp_directory_path() / ("candy-editor-test-" + engine::AssetId::generate().string());
    const auto cleanup = [&] { std::error_code ignored; std::filesystem::remove_all(root, ignored); };
    try {
        Settings settings;
        settings.load(root);
        if (!settings.reset || !std::ranges::all_of(settings.visible, [](bool value) { return value; })) { throw std::runtime_error("Missing settings fallback"); }
        std::filesystem::create_directories(settings.file.parent_path());
        const std::string layout = "[Window][Viewport]\nPos=0,20\nSize=800,600\n\n[Docking][Data]\nDockSpace ID=0x12345678 Pos=0,20 Size=800,600 CentralNode=1\n";
        const auto write = [&](const std::string& header, const std::string& data) {
            std::ofstream output(settings.file, std::ios::binary | std::ios::trunc); output << header << '\n' << data;
        };
        write("CandyEditor 1 21 " + std::to_string(Settings::checksum(layout)), layout);
        settings.load(root);
        if (settings.reset || settings.layout != layout || !settings.visible[0] || settings.visible[1] || !settings.visible[2] || settings.visible[3] || !settings.visible[4]) { throw std::runtime_error("Settings roundtrip"); }
        for (const auto& header : {"CandyEditor 2 21 " + std::to_string(Settings::checksum(layout)), std::string{"CandyEditor 1 21 0"}, std::string{"broken"}}) {
            write(header, layout); settings.load(root);
            if (!settings.reset || !settings.layout.empty() || !std::ranges::all_of(settings.visible, [](bool value) { return value; })) { throw std::runtime_error("Corrupt settings fallback"); }
        }
        cleanup(); engine::Log::info("Editor settings CPU selftest passed"); return true;
    } catch (const std::exception& error) {
        cleanup(); engine::Log::error("Editor settings CPU selftest: {}", error.what()); return false;
    }
}
