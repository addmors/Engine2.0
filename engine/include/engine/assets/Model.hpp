#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

#include "engine/assets/Animation.hpp"
#include "engine/assets/Mesh.hpp"

namespace YAML { class Node; }

namespace engine {
class AssetRegistry;
class AssetStore;
struct ModelAsset;

struct ModelNode {
    std::string name;
    glm::mat4 transformation{1.0F};
    std::vector<unsigned> meshIndices;
    std::vector<ModelNode> children;
};

// Skeleton bone bookkeeping: flat id + inverse bind matrix.
struct BoneInfo {
    int id = -1;
    glm::mat4 offsetMatrix{1.0F};
};

// Static asset data: geometry + skeleton + animation clips.
// GPU resources are created later by the renderer (RHI, M2).
class Model final {
public:
    [[nodiscard]] const ModelNode& root() const { return m_root; }
    [[nodiscard]] const std::vector<Mesh>& meshes() const { return m_meshes; }
    [[nodiscard]] const std::vector<Animation>& animations() const { return m_animations; }
    [[nodiscard]] const std::unordered_map<std::string, BoneInfo>& bones() const { return m_bones; }
    [[nodiscard]] int boneCount() const { return static_cast<int>(m_bones.size()); }

private:
    friend class AssetRegistry;
    friend class AssetStore;
    static ModelAsset decode(const YAML::Node& document, const AssetRegistry& registry, AssetStore& store);

    std::vector<Mesh> m_meshes;
    std::vector<Animation> m_animations;
    std::unordered_map<std::string, BoneInfo> m_bones;
    ModelNode m_root;
};

} // namespace engine
