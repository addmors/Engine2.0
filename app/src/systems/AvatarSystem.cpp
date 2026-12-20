#include "systems/AvatarSystem.hpp"

#include <memory>
#include <cmath>

#include <GLFW/glfw3.h> // key codes for the reach binding (GLFW_INCLUDE_NONE is set globally)

#include <glm/gtc/matrix_transform.hpp>

#include <engine/core/Input.hpp>
#include <engine/scene/Camera.hpp>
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

// Physical avatar construction shares one pose snapshot with the motor
// target. A living avatar keeps its guide; a dead avatar parks it.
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
    registry.emplace_or_replace<RagdollAnimationTarget>(entity,
        RagdollAnimationTarget{std::make_unique<engine::Animator>(*animatorComponent->animator)});

    // Freeze the pose the doll was seeded from: it must not spin with the
    // camera orbit afterwards.
    const float yaw = glm::degrees(std::atan2(world->matrix[2].x, world->matrix[2].z)) - 180.0F;
    (void)registry.emplace_or_replace<RagdollFrozenTransform>(entity, RagdollFrozenTransform{world->matrix, yaw});

    if (playerComponent != nullptr && playerComponent->controller != nullptr) {
        const auto* settings = registry.ctx().find<DebugSettings>();
        playerComponent->controller->setEnabled(settings == nullptr || !settings->avatarDead);
        ragdollComponent->ragdoll->setStandingGuide(playerComponent->controller.get());
    }
    // Reset the sensor when bodies are rebuilt; living motors consume new targets.
    if (auto* arm = registry.try_get<AvatarArmReach>(entity)) {
        arm->value.resetForRagdoll();
    }
}

// The Ragdoll destructor detaches its bodies and joints itself; the only
// remaining job is handing the capsule back to the controller.
void onRagdollDestroy(entt::registry& registry, const entt::entity entity)
{
    registry.remove<RagdollAnimationTarget>(entity);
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
    if (settings == nullptr || (!settings->ragdollToggleRequested && !settings->ragdollRestartRequested)) {
        return;
    }
    const bool restart = settings->ragdollRestartRequested || settings->avatarDead;
    settings->ragdollRestartRequested = false;
    settings->ragdollToggleRequested = false;
    if (avatar == entt::null || !registry.valid(avatar)) {
        return;
    }
    if (restart) {
        settings->avatarDead = false;
        settings->ragdollMotors = true;
        settings->ragdollStandingAssist = true;
        registry.remove<engine::RagdollC>(avatar);
        // Re-seed from the controller's standing pose, never the corpse.
        auto* animation = registry.try_get<engine::AnimatorC>(avatar);
        if (animation != nullptr && animation->animator != nullptr) {
            animation->animator->play(1);
            animation->animator->update(0.0F);
        }
        updateAvatarWorldTransform(scene, avatar, 0.0F);
        (void)registry.emplace<engine::RagdollC>(avatar);
    } else if (registry.all_of<engine::RagdollC>(avatar)) {
        settings->avatarDead = true;
        registry.get<engine::RagdollC>(avatar).ragdoll->setMotorsEnabled(false);
        registry.get<engine::RagdollC>(avatar).ragdoll->setStandingAssistEnabled(false);
        if (auto* player = registry.try_get<engine::PlayerControllerC>(avatar);
            player != nullptr && player->controller != nullptr) {
            player->controller->setEnabled(false);
        }
    } else {
        (void)registry.emplace<engine::RagdollC>(avatar);
    }
}

void prepareRagdollMotors(engine::Scene& scene, const entt::entity avatar,
    const float deltaSeconds, const glm::vec3& pushDirection, const float facingYaw,
    const engine::Camera* reachCamera, const bool reaching)
{
    auto& registry = scene.registry();
    auto* settings = registry.ctx().find<DebugSettings>();
    if (settings == nullptr || !registry.valid(avatar)) {
        return;
    }
    const bool push = settings->ragdollPushRequested;
    settings->ragdollPushRequested = false;
    auto* component = registry.try_get<engine::RagdollC>(avatar);
    auto* target = registry.try_get<RagdollAnimationTarget>(avatar);
    const auto* frozen = registry.try_get<RagdollFrozenTransform>(avatar);
    if (component == nullptr || component->ragdoll == nullptr || target == nullptr
        || target->animator == nullptr || frozen == nullptr) {
        return;
    }
    auto& doll = *component->ragdoll;
    doll.setMotorSettings({settings->motorFrequency, settings->motorDamping, settings->motorTorque});
    const bool alive = !settings->avatarDead;
    doll.setMotorsEnabled(alive && settings->ragdollMotors);
    doll.setStandingAssistEnabled(alive && settings->ragdollStandingAssist && settings->ragdollMotors);
    if (alive) { target->animator->update(deltaSeconds); }
    if (auto* arm = registry.try_get<AvatarArmReach>(avatar)) {
        const auto* output = registry.try_get<engine::AnimatorC>(avatar);
        if (alive && settings->ragdollMotors && reachCamera != nullptr && output != nullptr && output->animator != nullptr) {
            const int hand = output->animator->nodeIndexForBone("RightHand");
            if (hand >= 0) {
                const glm::vec3 handWorld{frozen->matrix * output->animator->nodeGlobalTransform(hand)[3]};
                arm->value.update(*target->animator, doll.poseToWorld(*target->animator, 1), *reachCamera,
                    scene.physics(), reaching, deltaSeconds, handWorld);
            }
        } else {
            arm->value.resetForRagdoll();
        }
    }
    if (alive && settings->ragdollMotors) {
        // Rotate the target about its original hips. Guide translation is
        // applied by physics once; the render model stays at the seed frame.
        const int hipsNode = target->animator->nodeIndexForBone("Hips");
        const glm::vec3 pivot{frozen->matrix * target->animator->nodeGlobalTransform(hipsNode)[3]};
        const glm::mat4 turn = glm::translate(glm::mat4{1.0F}, pivot)
            * glm::rotate(glm::mat4{1.0F}, glm::radians(facingYaw - frozen->facingYaw), glm::vec3{0, 1, 0})
            * glm::translate(glm::mat4{1.0F}, -pivot);
        doll.driveToPose(*target->animator, turn * frozen->matrix);
    }
    if (push) {
        doll.addImpulse(1, pushDirection * settings->ragdollPushImpulse);
    }
}

void updateAvatarGaitSpeed(engine::Scene& scene, const entt::entity avatar)
{
    auto& registry = scene.registry();
    const auto* fit = registry.try_get<AvatarFit>(avatar);
    auto* player = registry.try_get<engine::PlayerControllerC>(avatar);
    const auto* target = registry.try_get<RagdollAnimationTarget>(avatar);
    if (fit == nullptr || player == nullptr || player->controller == nullptr
        || target == nullptr || target->animator == nullptr) { return; }
    const size_t clip = target->animator->currentClip();
    // Idle/manual clips use forward speed as a fallback for lateral input.
    const size_t speedClip = clip >= 2 ? clip : size_t{2};
    if (speedClip < fit->clipGroundSpeed.size() && fit->clipGroundSpeed[speedClip] > 0.05F) {
        player->controller->walkSpeed = fit->clipGroundSpeed[speedClip];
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

    // Read back the final physical pose. Hand IK was applied to motor targets
    // before physics and must not overwrite simulated limbs after the step.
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
