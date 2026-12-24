#pragma once

#include <glm/glm.hpp>

namespace engine {

struct TerrainVertex {
    glm::vec3 m_position;
    glm::vec2 m_uv;
    glm::vec3 m_normal;
};

} // namespace engine
