#include <engine/project/ProjectContext.hpp>

#include <fstream>
#include <stdexcept>
#include <yaml-cpp/yaml.h>

namespace engine {

std::filesystem::path ProjectContext::resolve(const std::filesystem::path& relative) const
{
    if (relative.empty() || relative.is_absolute() || relative.has_root_name()
        || relative.has_root_directory()) {
        throw std::runtime_error("Expected a nonempty project-relative path: " + relative.string());
    }
    const auto normalized = relative.lexically_normal();
    if (*normalized.begin() == "..") {
        throw std::runtime_error("Path escapes project directory: " + relative.string());
    }
    return (file.parent_path() / normalized).lexically_normal();
}

ProjectContext ProjectContext::load(const std::filesystem::path& path)
{
    const auto absolute = std::filesystem::absolute(path).lexically_normal();
    try {
        std::ifstream stream{absolute};
        if (!stream) { throw std::runtime_error("Cannot open project file"); }
        const auto root = YAML::Load(stream);
        if (!root.IsMap()) { throw std::runtime_error("Project must be a YAML mapping"); }
        if (!root["version"]) { throw std::runtime_error("Missing field: version"); }
        const auto version = root["version"].as<int>();
        if (version != 1) {
            throw std::runtime_error("Unsupported project version " + std::to_string(version) + "; expected 1");
        }
        for (const auto* field : {"name", "asset_root", "startup_scene",
                 "cache_root", "build_root", "window"}) {
            if (!root[field]) { throw std::runtime_error(std::string{"Missing field: "} + field); }
        }
        ProjectContext result;
        result.file = absolute;
        result.name = root["name"].as<std::string>();
        if (result.name.empty()) { throw std::runtime_error("name must not be empty"); }
        const auto readPath = [&](const char* field) {
            const auto value = root[field].as<std::string>();
            return result.resolve(std::filesystem::path{std::u8string{
                reinterpret_cast<const char8_t*>(value.data()), value.size()}});
        };
        result.assetRoot = readPath("asset_root");
        result.startupScene = readPath("startup_scene");
        result.cacheRoot = readPath("cache_root");
        result.buildRoot = readPath("build_root");
        const auto window = root["window"];
        result.windowTitle = window["title"].as<std::string>();
        result.windowWidth = window["width"].as<int>();
        result.windowHeight = window["height"].as<int>();
        result.resizable = window["resizable"].as<bool>();
        if (result.windowTitle.empty() || result.windowWidth < 1 || result.windowHeight < 1
            || result.windowWidth > 16384 || result.windowHeight > 16384) {
            throw std::runtime_error("window: title must be nonempty; width/height must be 1..16384");
        }
        return result;
    } catch (const std::exception& error) {
        throw std::runtime_error("Project '" + absolute.string() + "': " + error.what());
    }
}

} // namespace engine
