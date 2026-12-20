#include "engine/physics/Components.hpp"
#include "engine/animation/Components.hpp"
#include "systems/AvatarSystem.hpp"

#include <memory>

#include <GLFW/glfw3.h> // key codes for the reach binding (GLFW_INCLUDE_NONE is set globally)

#include <glm/gtc/matrix_transform.hpp>

#include <engine/core/Input.hpp>
#include <engine/renderers/Camera.hpp>
#include <engine/scene/Components.hpp>
#include <engine/scene/Scene.hpp>

#include "components/AvatarComponents.hpp"
#include "systems/DebugSettings.hpp"

namespace game {
namespace {

engine::Scene* sceneFrom(entt::registry& registry)
{
    engine::Scene** found = registry.ctx().find<engine::Scene*>();
    return found != nullptr ? *found : nullptr;
}

// Ragdoll activation. The caller only emplaced an empty RagdollC; everything
// that must happen in lockstep lives here, so the mode can never be entered
// half-way (the doll seeded from a stale transform, the capsule still walking).
void onRagdollConstruct(entt::registry& registry, const entt::entity entity)
{
    engine::Scene* scene = sceneFrom(registry);
    auto* ragdollComponent = registry.try_get<engine::RagdollC>(entity);
    auto* animatorComponent = registry.try_get<engine::AnimatorC>(entity);
    auto* playerComponent = registry.try_get<engine::PlayerControllerC>(entity);
    const auto* world = registry.try_get<engine::WorldTransform>(entity);

    if (scene == nullptr || scene->physics() == nullptr || ragdollComponent == nullptr
        || animatorComponent == nullptr || animatorComponent->animator == nullptr || world == nullptr) {
        return;
    }

    const bool selfCollide = registry.ctx().find<DebugSettings>() != nullptr
        ? registry.ctx().get<DebugSettings>().ragdollSelfCollide
        : true;
    const glm::vec3 inertia = playerComponent != nullptr && playerComponent->controller != nullptr
        ? playerComponent->controller->velocity()
        : glm::vec3{0.0F};

    ragdollComponent->ragdoll = std::make_unique<engine::Ragdoll>(
        *scene->physics(), *animatorComponent->animator, world->matrix, selfCollide, inertia);

    // Freeze the pose the doll was seeded from: it must not spin with the
    // camera orbit afterwards.
    (void)registry.emplace_or_replace<RagdollFrozenTransform>(entity, RagdollFrozenTransform{world->matrix});

    if (playerComponent != nullptr && playerComponent->controller != nullptr) {
        playerComponent->controller->setEnabled(false);
    }
    // The ragdoll owns the limbs: no reach or plant may survive into it.
    if (auto* arm = registry.try_get<AvatarArmReach>(entity)) {
        arm->value.resetForRagdoll();
    }
    if (auto* feet = registry.try_get<AvatarFootGrounding>(entity)) {
        feet->value.resetForRagdoll();
    }
}

// The Ragdoll destructor detaches its bodies and joints itself; the only
// remaining job is handing the capsule back to the controller.
void onRagdollDestroy(entt::registry& registry, const entt::entity entity)
{
    if (auto* playerComponent = registry.try_get<engine::PlayerControllerC>(entity);
        playerComponent != nullptr && playerComponent->controller != nullptr) {
        playerComponent->controller->setEnabled(true);
    }
}

} // namespace

void installAvatarHooks(engine::Scene& scene)
{
    entt::registry& registry = scene.registry();
    registry.ctx().emplace<engine::Scene*>(&scene);
    registry.on_construct<engine::RagdollC>().connect<&onRagdollConstruct>();
    registry.on_destroy<engine::RagdollC>().connect<&onRagdollDestroy>();
}

void updateRagdollToggle(engine::Scene& scene, const entt::entity avatar)
{
    entt::registry& registry = scene.registry();
    DebugSettings* settings = registry.ctx().find<DebugSettings>();
    if (settings == nullptr || !settings->ragdollToggleRequested) {
        return;
    }
    settings->ragdollToggleRequested = false;
    if (avatar == entt::null || !registry.valid(avatar)) {
        return;
    }
    if (registry.all_of<engine::RagdollC>(avatar)) {
        registry.remove<engine::RagdollC>(avatar);
    } else {
        (void)registry.emplace<engine::RagdollC>(avatar);
    }
}

void updateAvatarWorldTransform(engine::Scene& scene, const entt::entity avatar, const float cameraYaw)
{
    entt::registry& registry = scene.registry();
    auto* world = registry.try_get<engine::WorldTransform>(avatar);
    if (world == nullptr) {
        return;
    }

    // Ragdoll mode: the transform the doll was seeded from, frozen.
    if (registry.all_of<engine::RagdollC>(avatar)) {
        if (const auto* frozen = registry.try_get<RagdollFrozenTransform>(avatar)) {
            world->matrix = frozen->matrix;
            return;
        }
    }

    const auto* playerComponent = registry.try_get<engine::PlayerControllerC>(avatar);
    const auto* animatorComponent = registry.try_get<engine::AnimatorC>(avatar);
    const auto* fit = registry.try_get<AvatarFit>(avatar);
    if (playerComponent == nullptr || playerComponent->controller == nullptr || fit == nullptr) {
        return;
    }

    // The capsule is feet-anchored: position() is its CENTER, so the avatar
    // stands halfHeight below it.
    const glm::vec3 feet = playerComponent->controller->position()
        - glm::vec3{0.0F, playerComponent->controller->halfHeight(), 0.0F};

    // Per-clip foot anchor: walk cycles dip the feet below the bind-pose
    // bottom, so the planted foot must follow the CURRENT clip's lowest point.
    float anchorY = fit->bindBottomY;
    if (animatorComponent != nullptr && animatorComponent->animator != nullptr
        && fit->clipFeetY.size() > animatorComponent->animator->currentClip()) {
        anchorY = fit->clipFeetY[animatorComponent->animator->currentClip()];
    }

    const glm::mat4 fitFrame = glm::scale(glm::mat4{1.0F}, glm::vec3{fit->scale})
        * glm::translate(glm::mat4{1.0F}, glm::vec3{-fit->center.x, -anchorY, -fit->center.z});
    world->matrix = glm::translate(glm::mat4{1.0F}, feet)
        * glm::rotate(glm::mat4{1.0F}, glm::radians(cameraYaw + 180.0F), glm::vec3{0.0F, 1.0F, 0.0F})
        * fitFrame;
}

void updateAvatarAnimation(engine::Scene& scene, const entt::entity avatar, const engine::Camera& camera,
    const engine::Input& input, const float deltaSeconds)
{
    entt::registry& registry = scene.registry();
    auto* animatorComponent = registry.try_get<engine::AnimatorC>(avatar);
    if (animatorComponent == nullptr || animatorComponent->animator == nullptr) {
        return;
    }
    engine::Animator& animator = *animatorComponent->animator;

    // Ragdoll owns the pose: read the simulated bodies back through the same
    // palette path the clips use. The IK pass is structurally skipped — the
    // doll's bodies ARE the limbs.
    if (auto* ragdollComponent = registry.try_get<engine::RagdollC>(avatar);
        ragdollComponent != nullptr && ragdollComponent->ragdoll != nullptr) {
        ragdollComponent->ragdoll->update();
        return;
    }

    const auto* world = registry.try_get<engine::WorldTransform>(avatar);
    const glm::mat4 modelToWorld = world != nullptr ? world->matrix : glm::mat4{1.0F};

    animator.update(deltaSeconds);

    if (auto* arm = registry.try_get<AvatarArmReach>(avatar)) {
        arm->value.update(animator, modelToWorld, camera, scene.physics(), input.isDown(GLFW_KEY_E),
            deltaSeconds);
    }
    if (auto* feet = registry.try_get<AvatarFootGrounding>(avatar)) {
        const auto* player = registry.try_get<engine::PlayerControllerC>(avatar);
        const glm::vec3 velocity = player != nullptr && player->controller != nullptr
            ? player->controller->velocity() : glm::vec3{0.0F};
        const bool walking = glm::length(glm::vec2{velocity.x, velocity.z}) > 0.01F;
        feet->value.update(animator, modelToWorld, scene.physics(), deltaSeconds, walking);
    }
}

glm::vec3 avatarCameraTarget(engine::Scene& scene, const entt::entity avatar)
{
    entt::registry& registry = scene.registry();
    if (auto* ragdollComponent = registry.try_get<engine::RagdollC>(avatar);
        ragdollComponent != nullptr && ragdollComponent->ragdoll != nullptr) {
        return ragdollComponent->ragdoll->hipsPosition();
    }
    if (const auto* playerComponent = registry.try_get<engine::PlayerControllerC>(avatar);
        playerComponent != nullptr && playerComponent->controller != nullptr) {
        return playerComponent->controller->position();
    }
    return glm::vec3{0.0F};
}

} // namespace game
