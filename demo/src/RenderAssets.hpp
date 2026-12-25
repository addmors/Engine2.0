#pragma once

#include <engine/renderers/RenderTypes.hpp>

#include <glm/glm.hpp>

#include <engine/physics/PhysicsWorld.hpp>

namespace game {

// Debug rendering borrows the project store's unit primitive meshes.
struct RenderAssets {
    engine::MeshHandle boxMesh{};
    engine::MeshHandle sphereMesh{};
    engine::MeshHandle cylinderMesh{};

    // Tint per shape: the three prop kinds stay visually distinguishable.
    [[nodiscard]] static glm::vec3 colorFor(const engine::PhysicsBodyDesc::Shape shape)
    {
        switch (shape) {
        case engine::PhysicsBodyDesc::Shape::Box:
            return {0.6F, 0.4F, 0.3F};
        case engine::PhysicsBodyDesc::Shape::Sphere:
            return {0.3F, 0.5F, 0.7F};
        case engine::PhysicsBodyDesc::Shape::Cylinder:
            return {0.4F, 0.6F, 0.4F};
        }
        return glm::vec3{1.0F};
    }
};

} // namespace game
