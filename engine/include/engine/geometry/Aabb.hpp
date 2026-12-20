#pragma once

#include <glm/glm.hpp>

#include "engine/assets/Model.hpp"

namespace engine {

// Axis-aligned box in the (center, half-extents) form.
struct Aabb {
    glm::vec3 center{0.0F};
    glm::vec3 halfExtents{0.0F};
};

// Union of all mesh AABBs of a model (mesh AABBs are computed at load time).
[[nodiscard]] inline Aabb generateAabb(const Model& model)
{
    Aabb out;
    bool first = true;
    for (const auto& mesh : model.meshes()) {
        const glm::vec3 center = (mesh.aabb.min + mesh.aabb.max) * 0.5F;
        const glm::vec3 half = (mesh.aabb.max - mesh.aabb.min) * 0.5F;
        if (first) {
            out.center = center;
            out.halfExtents = half;
            first = false;
        } else {
            const glm::vec3 minCorner = glm::min(out.center - out.halfExtents, center - half);
            const glm::vec3 maxCorner = glm::max(out.center + out.halfExtents, center + half);
            out.center = (minCorner + maxCorner) * 0.5F;
            out.halfExtents = (maxCorner - minCorner) * 0.5F;
        }
    }
    return out;
}

} // namespace engine
