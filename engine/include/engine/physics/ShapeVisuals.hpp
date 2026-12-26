#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <engine/physics/PhysicsWorld.hpp> // PhysicsBodyDesc::Shape

namespace engine {

// Instance scale matrix mapping a body's collider dimensions (snapshot
// extents, PhysicsBodyDesc terms) onto the shared unit-template meshes:
// box template = unit cube (full size 1), sphere template = radius 0.5,
// cylinder template = radius 0.5 / half-height 0.5. Box colliders take
// half-extents, so a spawned {1,1,1} box collider is 2x2x2 and must render
// 2x2x2 — scaling from the collider's true size instead of trusting the
// spawn constants is what keeps the visual glued to the collider.
[[nodiscard]] inline glm::mat4 shapeInstanceScale(engine::PhysicsBodyDesc::Shape shape,
    const glm::vec3& extents)
{
    switch (shape) {
    case engine::PhysicsBodyDesc::Shape::Box:
        return glm::scale(glm::mat4{1.0F}, 2.0F * extents);
    case engine::PhysicsBodyDesc::Shape::Sphere:
        return glm::scale(glm::mat4{1.0F}, glm::vec3{2.0F * extents.x});
    case engine::PhysicsBodyDesc::Shape::Cylinder:
        return glm::scale(glm::mat4{1.0F}, glm::vec3{2.0F * extents.x, 2.0F * extents.y, 2.0F * extents.x});
    }
    return glm::mat4{1.0F};
}

} // namespace engine
