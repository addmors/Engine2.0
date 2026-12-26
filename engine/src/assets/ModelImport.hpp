#pragma once
#include <engine/assets/Model.hpp>
#include <filesystem>
#include <functional>
#include <string_view>

namespace YAML { class Node; }

namespace engine {
// Temporary source data. Paths and embedded images never enter a runtime model.
struct ImportedModel {
    struct Material {
        std::string name, diffuse, normal, specular;
    };
    ModelNode m_root;
    std::vector<Mesh> m_meshes;
    std::unordered_map<std::string, BoneInfo> m_bones;
    std::vector<Animation> m_animations;
    std::vector<Material> m_materials;
    std::unordered_map<std::string, std::string> m_embedded;
    std::filesystem::path m_sourceDir;
};

using FileFilter = std::function<bool(std::string_view)>;
ImportedModel importScene(const std::filesystem::path& file, const FileFilter& allowRead);
void importClips(const std::filesystem::path& file, const FileFilter& allowRead, std::vector<Animation>& clips);
ImportedModel readLegacyModel(const AssetRegistry& registry, const std::filesystem::path& path);
YAML::Node encodeSkeleton(const ImportedModel& model);
void saveKeys(const std::filesystem::path& file, const Animation& clip);
void loadKeys(const std::filesystem::path& file, Animation& clip);
YAML::Node encodeClip(const Animation& clip);
} // namespace engine
