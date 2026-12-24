#pragma once
#include <glm/glm.hpp>
#include <cstddef>
#include <cstdint>

namespace engine {
struct alignas(16) SceneUniform {
    glm::mat4 m_viewProjection;
    glm::vec4 m_camera, m_sunDirection, m_sunColor, m_ambient;
    glm::mat4 m_lightViewProjection;
    glm::vec4 m_shadowParams;
    glm::mat4 m_inverseViewProjection;
};
struct DrawConstants {
    glm::mat4 m_model{1.0F};
    glm::vec4 m_color{1.0F};
    uint32_t m_objectId = 0, m_instanced = 0, m_hovered = 0, m_boneOffset = 0;
    glm::vec4 m_material{0.0F, 0.6F, 0.0F, 0.0F};
};
static_assert(sizeof(SceneUniform) == 272 && sizeof(DrawConstants) == 112);
static_assert(offsetof(SceneUniform, m_lightViewProjection) == 128 && offsetof(SceneUniform, m_shadowParams) == 192);
static_assert(offsetof(DrawConstants, m_material) == 96);
} // namespace engine
