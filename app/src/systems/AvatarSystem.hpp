#pragma once

#include <entt/entt.hpp>
#include <glm/glm.hpp>

namespace engine {
class Camera;
class Input;
class Scene;
} // namespace engine

namespace game {

// Registers the ragdoll lifecycle on the scene's registry and stashes the
// Scene pointer in its context (the hooks have no other way back to the
// physics world). Call once, right after the scene is created.
//
// RagdollC is present for both living and dead physical avatars. DebugSettings
// owns the death flag; living bodies use pose motors and an enabled locomotion
// guide. Death parks the guide and disables motors/support without rebuilding.
void installAvatarHooks(engine::Scene& scene);

// Consumes the Kill/Respawn request (and explicit restart requests).
void updateRagdollToggle(engine::Scene& scene, entt::entity avatar);

// Sample the independent motor target and hand sensor before stepping physics.
void prepareRagdollMotors(engine::Scene& scene, entt::entity avatar,
    float deltaSeconds, const glm::vec3& pushDirection, float facingYaw = 0.0F,
    const engine::Camera* reachCamera = nullptr, bool reaching = false);

// Match controller travel to the loaded forward/backward animation stride.
void updateAvatarGaitSpeed(engine::Scene& scene, entt::entity avatar);

// Writes the avatar's WorldTransform for this frame: the capsule bottom (or
// the frozen ragdoll pose) plus the model-space fit and the camera yaw.
// Must run BEFORE updateAvatarAnimation — the IK pass maps its targets into
// node space through this exact matrix.
void updateAvatarWorldTransform(engine::Scene& scene, entt::entity avatar, float cameraYaw);

// Ragdoll readback, or clip sampling followed by hand reach for animated avatars.
void updateAvatarAnimation(engine::Scene& scene, entt::entity avatar, const engine::Camera& camera,
    const engine::Input& input, float deltaSeconds);

// Where the camera should look: the ragdoll's hips while it owns the pose,
// otherwise the capsule center.
[[nodiscard]] glm::vec3 avatarCameraTarget(engine::Scene& scene, entt::entity avatar);

} // namespace game
