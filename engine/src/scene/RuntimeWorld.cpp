#include <engine/physics/Components.hpp>
#include <engine/scene/RuntimeWorld.hpp>
#include <engine/scene/Components.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>

namespace engine {
RuntimeWorld::RuntimeWorld(SceneDocument snapshot, AssetStore* assets)
{
    m_instance.document = std::move(snapshot);
    m_instance.runtime = instantiate(m_instance.document.entities, assets);
    scene().ensurePhysics();
}

void RuntimeWorld::advance(float seconds, const Systems& systems)
{
    if (!m_paused && std::isfinite(seconds) && seconds > 0.0F) {
        tick(std::min(seconds, 5 * PhysicsWorld::fixedStepTime()), systems);
    }
}

void RuntimeWorld::step(const Systems& systems)
{
    if (m_paused) { tick(PhysicsWorld::fixedStepTime(), systems); }
}

void RuntimeWorld::tick(float seconds, const Systems& systems)
{
    scene().physics()->step(seconds, systems.fixedUpdate);
    if (systems.update) { systems.update(seconds); }
    if (systems.animation) { systems.animation(seconds); }
    syncBodyTransforms(scene());
}

void syncBodyTransforms(Scene& scene)
{
    if (!scene.physics()) { return; }
    const auto& bodies = scene.physics()->world()->GetBodyInterface();
    for (auto [entity, body, world] : scene.registry().view<const RigidBody, WorldTransform>().each()) {
        if (body.body.IsInvalid()) { continue; }
        JPH::RVec3 position;
        JPH::Quat rotation;
        bodies.GetPositionAndRotation(body.body, position, rotation);
        world.matrix = glm::translate(glm::mat4{1.0F}, physicsToGlm(position))
            * glm::mat4_cast(physicsToGlm(rotation));
    }
}
} // namespace engine
