#pragma once

#include <array>
#include <cstdint>
#include <cstddef>
#include <vector>

#include <glm/glm.hpp>

namespace engine {

// Zero is invalid. Handles belong to the renderer that created them.
struct MeshHandle {
    uint32_t value{};
    explicit operator bool() const { return value != 0; }
    bool operator==(const MeshHandle&) const = default;
};

struct TextureHandle {
    uint32_t value{};
    explicit operator bool() const { return value != 0; }
    bool operator==(const TextureHandle&) const = default;
};

enum class RenderBackend { OpenGL, Vulkan };

// Editor geometry pass. IDs are frame-local table indices; zero is background.
// Selected/hovered flags form a visible screen mask without changing mesh geometry.
struct SelectionDraw {
    MeshHandle mesh{};
    glm::mat4 model{1.0F};
    uint32_t objectId{};
    bool selected{};
    bool hovered{};
};

struct Environment {
    glm::mat4 view{1.0F};
    // OpenGL clip depth [-w,w], also used by shared CPU frustum extraction.
    // Backends convert only the GPU projection; do not change global GLM clip settings.
    glm::mat4 projection{1.0F};
    glm::vec3 cameraPosition{0.0F};
    glm::vec3 sunDirection{0.4F, -1.0F, 0.2F}; // Pointing from the sun.
    // Sun radiance compensates for the energy-conserving PBR diffuse BRDF.
    glm::vec3 sunColor{3.5F, 3.43F, 3.22F};
    glm::vec3 ambient{0.40F, 0.42F, 0.48F};
};

// Linear base color is supplied by the draw packet or its sRGB albedo texture.
struct PbrMaterial {
    float metallic = 0.0F;
    float roughness = 0.6F;
};

enum class MaterialMap : size_t { Albedo, Normal, Metallic, Roughness, Occlusion, Count };
inline constexpr size_t materialMapCount = static_cast<size_t>(MaterialMap::Count);

// Draw packets own all variable CPU data; no borrowed spans survive a call.
struct MeshDraw {
    MeshHandle mesh{};
    glm::mat4 model{1.0F};
    glm::vec3 color{1.0F};
    PbrMaterial material{};
    std::array<TextureHandle, materialMapCount> m_maps{};
};

struct TerrainDraw {
    MeshHandle mesh{};
    std::array<TextureHandle, 5> textures{};
    PbrMaterial material{};
};

struct SkinnedDraw {
    MeshHandle mesh{};
    glm::mat4 model{1.0F};
    std::array<TextureHandle, 3> textures{};
    std::vector<glm::mat4> bones;
    PbrMaterial material{};
};

struct InstancedDraw {
    MeshHandle mesh{};
    std::vector<glm::mat4> instances;
    glm::vec3 color{1.0F};
    PbrMaterial material{};
};

struct ColliderDraw {
    MeshHandle mesh{};
    std::vector<glm::mat4> instances;
    glm::vec3 color{1.0F};
    float alpha = 1.0F;
};

struct WireframeDraw {
    MeshHandle mesh{};
    glm::vec3 color{1.0F};
    float alpha = 1.0F;
};

} // namespace engine
