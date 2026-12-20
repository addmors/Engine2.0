#pragma once
#include "engine/renderers/RenderTypes.hpp"

namespace engine {
// Bounding sphere in MODEL space: the transform system / renderer scales it by
// the world matrix, so a node's own transform never has to touch it.
struct BoundingSphere {
    glm::vec3 center{0.0F};
    float radius{0.0F};
};

// ---- Rendering -------------------------------------------------------------

// Instanced, untextured solid drawn from a shared template mesh. Entities
// sharing `mesh` are batched into one draw call by the renderer.
struct MeshRenderer {
    MeshHandle mesh{};
    glm::vec3 color{1.0F};
    // Overlay pass (main pass only, depth test off, alpha blended) instead of
    // the lit pass — the collider x-ray visualization.
    bool overlay = false;
    float overlayAlpha = 1.0F;
};

// Skinned avatar: one skinned mesh + its three PBR maps.
struct SkinnedMeshRenderer {
    MeshHandle mesh{};
    std::array<TextureHandle, 3> textures{};
};

} // namespace engine
