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
// RagdollC PRESENCE is the mode switch: emplace -> the avatar becomes a
// simulated doll seeded from its current world transform; remove -> the
// ragdoll tears itself down and the clips take over again. Every side effect
// (parking the character controller, dropping the IK reach/plant, freezing the
// avatar transform) lives in the hooks, so no caller can toggle it halfway.
void installAvatarHooks(engine::Scene& scene);

// Consumes DebugSettings::ragdollToggleRequested.
void updateRagdollToggle(engine::Scene& scene, entt::entity avatar);

// Writes the avatar's WorldTransform for this frame: the capsule bottom (or
// the frozen ragdoll pose) plus the model-space fit and the camera yaw.
// Must run BEFORE updateAvatarAnimation — the IK pass maps its targets into
// node space through this exact matrix.
void updateAvatarWorldTransform(engine::Scene& scene, entt::entity avatar, float cameraYaw);

// Ragdoll update, or clip sampling followed by the arm reach and the foot
// plant (in that order: the snapshot/commit pairs compose).
void updateAvatarAnimation(engine::Scene& scene, entt::entity avatar, const engine::Camera& camera,
    const engine::Input& input, float deltaSeconds);

// Where the camera should look: the ragdoll's hips while it owns the pose,
// otherwise the capsule center.
[[nodiscard]] glm::vec3 avatarCameraTarget(engine::Scene& scene, entt::entity avatar);

} // namespace game
