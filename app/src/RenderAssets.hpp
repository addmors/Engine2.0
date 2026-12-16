#pragma once

#include <engine/renderers/RenderTypes.hpp>

#include <glm/glm.hpp>

#include <engine/physics/PhysicsWorld.hpp>

namespace game {

// Scene-wide render handles, stored once in the registry context. The prop
// system and the render system both read them; nobody else needs to know the
// per-shape mesh mapping.
struct RenderAssets {
    engine::MeshHandle boxMesh{};
    engine::MeshHandle sphereMesh{};
    engine::MeshHandle cylinderMesh{};

    [[nodiscard]] engine::MeshHandle meshFor(const engine::PhysicsBodyDesc::Shape shape) const
    {
        switch (shape) {
        case engine::PhysicsBodyDesc::Shape::Box:
            return boxMesh;
        case engine::PhysicsBodyDesc::Shape::Sphere:
            return sphereMesh;
        case engine::PhysicsBodyDesc::Shape::Cylinder:
            return cylinderMesh;
        }
        return {};
    }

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
