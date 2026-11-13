#pragma once

#include <glm/glm.hpp>

#include <engine/animation/IkSolver.hpp>

namespace engine {
class Animator;
class Model;
class PhysicsWorld;
}

namespace game {

// Tuning + live readouts for the foot pass (the ArmReach::IkTuning pattern):
// constants live next to the per-frame blended state the loop inspects.
struct FootTuning {
    // tunables
    bool enabled = true;
    float fadeTime = 0.12F;  // s, plant weight fade in/out per foot
    float sweepLift = 0.30F; // m, the sensor drop starts this far above the ankle
    float minNormalY = 0.3F; // roll/plant only on surfaces flatter than ~72 deg
    // live (game loop / debug)
    float soleOffset = 0.09F;   // m, ankle joint height above the skinned sole (bind)
    float leftWeight = 0.0F;    // blended IK weight per foot
    float rightWeight = 0.0F;
    bool leftPlanted = false;   // the sensor clamped this foot this frame
    bool rightPlanted = false;
    glm::vec3 leftPlant{0.0F};  // last sensor output (the solved ankle target)
    glm::vec3 rightPlant{0.0F};
};

// FootGrounding.cpp -- the legs' share of the IK pass (the arms are
// ArmReach): every frame both ankles are planted on the world the renderer
// and the capsules agree on. Same doctrine ("Bullet as a sensor, math as
// solver"): PhysicsWorld::clampSphereTarget answers "which surface is under
// this ankle" (the exact analytic heightfield clamp + prop sweeps), and the
// generic TwoBoneIk bends hip -> knee -> ankle toward the answer.
//
// The contract is ONE-WAY, which is what makes it safe to run under a live
// walk cycle: the sensor drops a sole-sized sphere from just above the
// animated ankle straight down onto it. A foot in its swing phase (the clip
// lifts it above the ground) finds nothing on the way and passes through
// untouched; a foot at or below the surface — the hillside burial this pass
// exists for (the capsule anchor puts both feet on ONE height while the
// terrain rises across them) — is lifted onto the surface, slope-aware.
// A foot is never pulled DOWN: floating is the animation's business, sinking
// is the sensor's.
//
// On a planted foot the Foot node additionally rolls so the sole plane (its
// bind local -Y) follows the contact normal — an upright sole on a hillside
// buries its toe/heel edge even with a perfect ankle plant.
class FootGrounding {
public:
    // Resolves both leg chains (the ragdoll part table's bone names) and the
    // per-foot sole geometry from the bind skeleton: soleOffset = ankle
    // joint height above the model's lowest skinned point, scaled to world
    // meters, and the sole direction in the Foot node's local frame. Returns
    // false when a chain or any foot bone is missing (the pass stays off).
    bool attach(const engine::Animator& animator, const engine::Model& model,
        float scale, float bindBottomY);

    // Ragdoll activation: the ragdoll owns the limbs; drop any plant
    // mid-flight so restoring the clips does not blend from a stale target.
    void resetForRagdoll();

    // Per-frame pass, AFTER animator.update() (works on the freshly sampled
    // pose) and after ArmReach::update — the snapshot/commit pairs compose
    // (the second snapshot picks up the first's committed pose). `physics`
    // may be null (no sensor -> nothing to fix).
    void update(engine::Animator& animator, const glm::mat4& modelToWorld,
        engine::PhysicsWorld* physics, float deltaSeconds);

    [[nodiscard]] const FootTuning& tuning() const { return m_tuning; }
    [[nodiscard]] FootTuning& tuning() { return m_tuning; }
    [[nodiscard]] bool attached() const { return m_attached; }

private:
    struct Foot {
        engine::TwoBoneIk ik;
        glm::vec3 soleDirLocal{0.0F, -1.0F, 0.0F}; // sole direction, foot-local (bind)
        float weight = 0.0F;                       // blended IK weight
    };

    void updateFoot(engine::Animator& animator, const glm::mat4& modelToWorld,
        engine::PhysicsWorld* physics, float deltaSeconds, Foot& foot, float& weightOut,
        bool& plantedOut, glm::vec3& plantOut);

    Foot m_left;
    Foot m_right;
    FootTuning m_tuning;
    bool m_attached = false;
};

} // namespace game
