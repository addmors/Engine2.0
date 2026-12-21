#pragma once
#include "engine/assets/Mesh.hpp"
#include <cstddef>
#include <glm/glm.hpp>
#include <type_traits>

namespace engine::vulkan
{
static_assert(std::is_standard_layout_v<Vertex>);

struct alignas(16) SceneUniform
{
    glm::mat4 viewProjection;
    glm::vec4 camera, sunDirection, sunColor, ambient;
    glm::mat4 lightViewProjection;
    glm::vec4 shadowParams;
    glm::mat4 inverseViewProjection;
};
struct DrawConstants
{
    glm::mat4 model{1.0F};
    glm::vec4 color{1.0F};
    uint32_t terrain{}, instanced{}, skinned{}, boneOffset{};
    glm::vec4 material{0.0F, 0.6F, 0.0F, 0.0F};
};
static_assert(sizeof(SceneUniform) == 272 && sizeof(DrawConstants) == 112);
static_assert(offsetof(SceneUniform, camera) == 64 && offsetof(SceneUniform, ambient) == 112 &&
              offsetof(SceneUniform, lightViewProjection) == 128 && offsetof(SceneUniform, shadowParams) == 192 &&
              offsetof(SceneUniform, inverseViewProjection) == 208);
static_assert(offsetof(DrawConstants, material) == 96);
static_assert(offsetof(DrawConstants, color) == 64 && offsetof(DrawConstants, terrain) == 80 &&
              offsetof(DrawConstants, instanced) == 84 && offsetof(DrawConstants, skinned) == 88 &&
              offsetof(DrawConstants, boneOffset) == 92);
} // namespace engine::vulkan
