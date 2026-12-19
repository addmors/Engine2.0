#pragma once

#include <filesystem>
#include <string>

namespace engine {

// Loaded snapshot; all persisted paths are relative to the project file.
struct ProjectContext {
    std::filesystem::path file;
    std::string name;
    std::filesystem::path assetRoot;
    std::filesystem::path startupScene;
    std::filesystem::path cacheRoot;
    std::filesystem::path buildRoot;
    std::string windowTitle;
    int windowWidth = 1280;
    int windowHeight = 720;
    bool resizable = true;

    // Throws std::runtime_error with file/field context. No window or GPU required.
    [[nodiscard]] static ProjectContext load(const std::filesystem::path& file);
    [[nodiscard]] std::filesystem::path resolve(const std::filesystem::path& relative) const;
};

} // namespace engine
