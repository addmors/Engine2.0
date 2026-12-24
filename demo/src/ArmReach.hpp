#pragma once

#include <engine/renderers/RenderTypes.hpp>

#include <glm/glm.hpp>

#include <engine/animation/IkSolver.hpp>

namespace engine {
class Animator;
class Camera;
class SceneRenderer;
class PhysicsWorld;
}

namespace game {

// Tuning + live readouts for the IK reach; drawPanel edits/reads it, the
// per-frame update drives the "live" half every frame.
struct IkTuning {
    // tunables (panel)
    bool enabled = true;
    bool drawDebug = true;
    float reachDistance = 0.65F;  // shoulder -> desired target, world meters
    float handRadius = 0.06F;     // hand sensor sphere (collision margin)
    float fadeTime = 0.15F;       // s, IK weight fade in/out
    float punchThreshold = 2.0F;  // m/s target speed that counts as a punch
    float punchMass = 0.4F;       // kg, effective hand mass in the impulse
    // live (game loop)
    float weight = 0.0F;          // current IK blend weight
    float punchSpeed = 0.0F;      // desired-target speed this frame
    bool clamped = false;         // target was pulled back by geometry
    bool hitDynamic = false;      // the clamp hit a dynamic prop
    bool hasDesired = false;      // desiredTarget valid from last frame
    bool hasClamped = false;      // clampedTarget valid from last frame
    bool hasTarget = false;       // something to draw this frame
    glm::vec3 desiredTarget{0.0F};
    glm::vec3 clampedTarget{0.0F};
};

// The right-arm reach feature: while the reach key is held, the avatar's hand
// is driven along the view axis through a physics-clamped target (Physics as a
// sensor: terrain + props), fast swings punch dynamic props, and the two-bone
// solve blends over the freshly sampled clips via Animator::commitPose (the
// crossfade underneath keeps running). Owns the solver instance, the tuning
// panel and the debug markers.
class ArmReach {
public:
    // Resolve the shoulder -> elbow -> wrist chain on the loaded avatar's
    // bones (the same bone names the ragdoll's part table uses).
    void attach(const engine::Animator& animator);

    // Ragdoll activation: the ragdoll owns the limbs; drop any reach
    // mid-flight so restoring the clips does not blend from a stale target.
    void resetForRagdoll();

    // Per-frame pass, AFTER animator.update() (works on the freshly sampled
    // pose) and BEFORE rendering (commits the blended palette). `reaching` is
    // the reach key state; `physics` may be null (no sensor -> no reach).
    void update(engine::Animator& animator, const glm::mat4& modelToWorld,
        const engine::Camera& camera, engine::PhysicsWorld* physics, bool reaching,
        float deltaSeconds);

    // Tuning sliders + live readouts; no-op until the chain has resolved.
    void drawPanel();

    // Desired (green) vs clamped (red) target markers; main pass only, no
    // shadows. No-op unless enabled and a target exists.
    void drawDebug(engine::SceneRenderer& renderer, engine::MeshHandle sphereMesh) const;

    [[nodiscard]] bool attached() const { return m_attached; }

private:
    engine::TwoBoneIk m_ik;
    bool m_attached = false;
    IkTuning m_tuning;
};

} // namespace game
