#pragma once

#include <array>
#include <cstdint>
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

struct Environment {
    glm::mat4 view{1.0F};
    // OpenGL clip depth [-w,w], also used by shared CPU frustum extraction.
    // Backends convert only the GPU projection; do not change global GLM clip settings.
    glm::mat4 projection{1.0F};
    glm::vec3 cameraPosition{0.0F};
    glm::vec3 sunDirection{0.4F, -1.0F, 0.2F}; // Pointing from the sun.
    glm::vec3 sunColor{1.0F, 0.98F, 0.92F};
    glm::vec3 ambient{0.28F, 0.29F, 0.33F};
};

// Draw packets own all variable CPU data; no borrowed spans survive a call.
struct MeshDraw {
    MeshHandle mesh{};
    glm::mat4 model{1.0F};
    glm::vec3 color{1.0F};
};

struct TerrainDraw {
    MeshHandle mesh{};
    std::array<TextureHandle, 5> textures{};
};

struct SkinnedDraw {
    MeshHandle mesh{};
    glm::mat4 model{1.0F};
    std::array<TextureHandle, 3> textures{};
    std::vector<glm::mat4> bones;
};

struct InstancedDraw {
    MeshHandle mesh{};
    std::vector<glm::mat4> instances;
    glm::vec3 color{1.0F};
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
