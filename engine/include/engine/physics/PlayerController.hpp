#pragma once

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <glm/glm.hpp>

#include <memory>

namespace engine {

class Input;
class Model; // assets (skeleton-based capsule fit)
class PhysicsWorld;
struct Aabb;

// Fitted Y-aligned capsule: `height` is the cylinder part (total capsule
// height = height + 2*radius). The capsule is FEET-anchored — the spawn
// position is the feet point; the center sits half the total height above it
// (≈ hip level for a humanoid fit).
struct CapsuleFit {
    float radius = 0.4F;
    float height = 1.0F; // cylinder part; total capsule height = height + 2*radius
};

// Carves a Y-aligned capsule out of an axis-aligned box: the radius is
// clamped to half of the smallest box dimension, the cylinder segment spans
// the remaining vertical space and stays centered, so the capsule touches the
// box bounds exactly. Kept as the fallback for when the skeleton-based fit
// (capsuleFitFromRig) cannot identify the rig's bones.
[[nodiscard]] CapsuleFit fitCapsuleY(const Aabb& box, float maxRadius);

// Fits the capsule to the avatar: the body RADIUS comes from the SKELETON
// (bind pose — half the hips->foot leg length, so spread T-pose arms cannot
// inflate it), while the VERTICAL SPAN comes from the mesh AABB (scaled), the
// silhouette the player actually sees:
//   height = mesh AABB height - 2*radius   (cylinder part)
//   radius = 0.5 * distance(Hips, Foot)    (half leg length as a body proxy)
// clamped by `maxRadius` and half the height. The joint span (Head.y -
// Foot.y) is deliberately NOT the height: joint origins sit at the neck and
// the ankle, which leaves the capsule ~20% short of the rendered avatar.
// Bone positions come from the inverse bind matrices. Falls back to
// fitCapsuleY on the model's AABB when Head/Foot bones cannot be identified.
// `scale` converts model units to world units.
[[nodiscard]] CapsuleFit capsuleFitFromRig(const Model& model, float scale, float maxRadius);

// Character movement through Jolt collision queries
// (replaces the 2017 `Player`). Movement is resolved by the physics world;
// the camera simply follows `position()`.
class PlayerController final {
public:
    // The capsule is fitted to the avatar beforehand (capsuleFitFromRig /
    // fitCapsuleY — never a hardcoded size). `spawnPosition` is the FEET
    // point: the capsule center lands half the total height above it.
    PlayerController(PhysicsWorld& world, glm::vec3 spawnPosition, const CapsuleFit& fit);
    ~PlayerController();

    PlayerController(const PlayerController&) = delete;
    PlayerController& operator=(const PlayerController&) = delete;

    // Feeds movement from input; forward/right define the horizontal basis
    // (already rotated by the camera yaw, y components ignored).
    void update(const Input& input, float deltaSeconds, glm::vec3 forward, glm::vec3 right);

    [[nodiscard]] glm::vec3 position() const;
    [[nodiscard]] glm::quat rotation() const;
    // Distance from the transform origin (capsule center) DOWN to the feet:
    // radius + half of the cylinder segment. The renderer parks the avatar's
    // feet at `position() - halfHeight()`, so the visual stands exactly where
    // the capsule rests — never hovering, never sunken.
    [[nodiscard]] float halfHeight() const;
    // The fitted capsule dimensions (radius + the cylinder-part height) —
    // the debug overlay reads them to draw the capsule exactly where physics
    // sees it (same doctrine as shapeInstanceScale: never trust spawn
    // constants).
    [[nodiscard]] const CapsuleFit& fit() const;
    void teleport(glm::vec3 position);

    // Suspends physical movement while the avatar is simulated as a ragdoll.
    void setEnabled(bool enabled);

    // Whether the character action is currently stepping the capsule. Read by
    // the ragdoll toggle test (activation parks the controller).
    [[nodiscard]] bool enabled() const { return m_enabled; }

    // World-space velocity from the last update(): the horizontal walk
    // component (move * walkSpeed) plus the controller's vertical state
    // (0 on ground, jump rise, fall). The ragdoll activation reads it to
    // inherit the walking inertia — a character in motion trips forward
    // instead of dropping dead in place.
    [[nodiscard]] glm::vec3 velocity() const;

    float m_walkSpeed = 8.0F;
    float m_jumpSpeed = 7.0F; // with the controller's -30 gravity this is a ~0.8 high jump
    // Max horizontal force (N) the character pushes dynamic props with while
    // walking into them; 0 makes props behave like walls again.
    float m_pushForce = 600.0F;

    // Called by PhysicsWorld once per fixed simulation step.
    void step(float deltaSeconds);

private:
    PhysicsWorld& m_world;
    CapsuleFit m_fit;
    std::unique_ptr<JPH::CharacterVirtual> m_controller;
    glm::vec3 m_velocity{0.0F};
    glm::vec3 m_walkVelocity{0.0F};
    bool m_enabled = true;
};

} // namespace engine
