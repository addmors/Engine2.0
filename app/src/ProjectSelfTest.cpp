#include "ProjectSelfTest.hpp"
#include <engine/core/Log.hpp>
#include <engine/project/ProjectContext.hpp>
#include <chrono>
#include <fstream>
#include <stdexcept>

namespace selftest {
bool runProject()
{
    namespace fs = std::filesystem;
    const auto original = fs::current_path();
    const auto directory = fs::temp_directory_path() / ("candy-project-"
        + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup {
        fs::path original;
        fs::path directory;
        ~Cleanup() {
            std::error_code error;
            fs::current_path(original, error);
            fs::remove_all(directory, error);
        }
    } cleanup{original, directory};
    try {
        fs::create_directories(directory / "other");
        const std::string valid =
            "version: 1\nname: Test\nasset_root: assets\nstartup_scene: scenes/main.yaml\n"
            "cache_root: .candy/cache\nbuild_root: .candy/build\n"
            "window: {title: Test, width: 800, height: 600, resizable: true}\n";
        const auto file = directory / "project.yaml";
        const auto write = [&](const std::string& text) {
            std::ofstream output{file};
            output << text;
            if (!output) { throw std::runtime_error("Cannot write project fixture"); }
        };
        const auto require = [](bool condition) {
            if (!condition) { throw std::runtime_error("Project assertion failed"); }
        };
        write(valid);
        fs::current_path(directory);
        const auto first = engine::ProjectContext::load("project.yaml");
        fs::current_path(directory / "other");
        const auto second = engine::ProjectContext::load("../project.yaml");
        require(first.file == second.file && first.assetRoot == second.assetRoot
            && first.startupScene == directory / "scenes/main.yaml"
            && second.cacheRoot == directory / ".candy/cache"
            && second.buildRoot == directory / ".candy/build"
            && second.windowWidth == 800 && second.resizable);
        const auto rejects = [&](const fs::path& candidate, const std::string& diagnostic) {
            try { (void)engine::ProjectContext::load(candidate); }
            catch (const std::exception& error) {
                require(std::string{error.what()}.find(diagnostic) != std::string::npos);
                return;
            }
            throw std::runtime_error("Invalid project accepted");
        };
        rejects(directory / "missing.yaml", "Cannot open project");
        auto invalid = valid;
        invalid.replace(invalid.find("version: 1"), 10, "version: 99");
        write(invalid);
        rejects(file, "Unsupported project version 99");
        write("version: [broken");
        rejects(file, "Project '");
        write("version: 1\n");
        rejects(file, "name");
        invalid = valid;
        invalid.replace(invalid.find("assets"), 6, "../outside");
        write(invalid);
        rejects(file, "escapes project");
        invalid = valid;
        invalid.replace(invalid.find("assets"), 6, "C:/machine/assets");
        write(invalid);
        rejects(file, "project-relative");
        invalid = valid;
        invalid.replace(invalid.find("width: 800"), 10, "width: 0");
        write(invalid);
        rejects(file, "width/height");
        engine::Log::info("Project selftests passed (two working directories, invalid data and paths)");
        return true;
    } catch (const std::exception& error) {
        engine::Log::error("Project selftest failed: {}", error.what());
        return false;
    }
}
} // namespace selftest
