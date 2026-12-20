#pragma once
#include <engine/scene/Descriptions.hpp>
#include <filesystem>

namespace engine {
// Versioned authoring data. Loading validates a candidate before replacement.
struct SceneDocument {
    unsigned version = 1;
    std::string name = "Scene";
    std::vector<EntityDescription> entities;
    bool operator==(const SceneDocument&) const = default;
    static SceneDocument load(const std::filesystem::path& file, const AssetRegistry* assets = nullptr);
    void replaceFrom(const std::filesystem::path& file, const AssetRegistry* assets = nullptr);
    void save(const std::filesystem::path& file, const AssetRegistry* assets = nullptr) const;
};
// Publishes authoring data and runtime together only after both succeed.
struct SceneInstance {
    SceneDocument document;
    std::unique_ptr<Scene> runtime;
    SceneInstance() = default;
    SceneInstance(const std::filesystem::path& file, const AssetRegistry& registry, AssetStore* assets = nullptr);
    void open(const std::filesystem::path& file, const AssetRegistry& registry, AssetStore* assets = nullptr);
};
} // namespace engine
