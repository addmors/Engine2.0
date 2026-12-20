#pragma once

#include <glm/glm.hpp>

#include <engine/animation/IkSolver.hpp>

namespace engine {
class Animator;
class Model;
class PhysicsWorld;
}

namespace engine {

// Tuning + live readouts for the foot pass (the ArmReach::IkTuning pattern):
// constants live next to the per-frame blended state the loop inspects.
struct FootTuning {
    // tunables
    bool enabled = true;
    float fadeIn = 0.04F;    // s, plant weight fade-in (~2-3 frames: spreads
                             // the engage's rotation snap; the lift itself is
                             // rate-limited, so burial still clears fast)
    float fadeTime = 0.12F;  // s, plant weight fade-out per foot (the release
                             // eases back into the clip so an un-plant does
                             // not pop)
    float liftRate = 4.0F;   // m/s, max vertical approach of the ankle target:
                             // the sensor's contact lift RAMPS instead of
                             // snapping, so one-frame sensor spikes (prop
                             // edges, spurious heightfield sweep hits, the
                             // steep radius/n.y clearance when the stride's
                             // far point crosses onto rising ground) read as
                             // motion, not as the in-game hop
    float pressRate = 2.0F;  // m/s, max DOWNWARD vertical speed of the ankle
                             // target: the band's press-down (and every
                             // released plant's return home) lands SOFT — a
                             // plant must read as a weight shift, not a stamp
                             // (the descent stomp); the burial LIFT keeps
                             // liftRate (clearing burial must stay fast)
    float pressVelMax = 0.4F; // m/s, the clip's LOCAL ankle rise (relative to
                              // the anchor) still compatible with a plant.
                              // Mid-swing the clip lifts the foot locally at
                              // up to ~1 m/s: planting then either presses a
                              // rising swing foot (on a descent the press
                              // band catches the leading foot — the stomp) or
                              // keeps a toe-off's trailing foot GLUED to
                              // ground the body is descending away from, and
                              // the stride's step-off slams it down after the
                              // ride (the descent jerk). Above this rise the
                              // plant is refused entirely — press AND lift —
                              // and the clip's own swing carries the foot. A
                              // stance foot's local rise is ~0 (the clip
                              // holds it planted), so burial lifts of real
                              // stance feet are untouched.
    float rideCap = 0.30F;   // m, max height of the un-burial ride's target
                             // above the clip's own ankle. On a descent the
                             // level-authored clip sinks its stance foot into
                             // the slope and the lift rides it up ALL STANCE
                             // LONG (measured +0.83 m and climbing at w=1.00
                             // — a cartoon leg-kick). The ride releases at
                             // rideCap instead: the leg is still bending
                             // there, the released target eases home through
                             // the fade, and the clip's swing carries the
                             // step. Burial lifts on the game's terrain stay
                             // ~0.1-0.2 — under the cap. ALSO the handover's
                             // arc budget: the solve's weight blend carries
                             // the end along an ARC whose deviation scales
                             // with the correction's magnitude (~0.09 m at
                             // 0.32 observed) — 0.30 keeps the release's arc
                             // inside the selftest's fading xz bound (0.10).
    float sweepLift = 0.30F; // m, the sensor drop starts this far above the ankle
    float plantBand = 0.10F; // m, the sensor drop also reaches this far BELOW
                             // the ankle: a foot the surface passes within
                             // the band is pressed DOWN onto it (the capsule
                             // anchor rests at one contact point, so on a
                             // slope the down-slope foot floats — this is
                             // its half of the two-foot plant). Mid-swing
                             // feet clear the band and keep the clip's pose.
    float minNormalY = 0.3F; // roll/plant only on surfaces flatter than ~72 deg
    float maxRoll = 0.26F;   // rad (~15 deg), the up-righting roll is capped —
                             // the clip's own toe-offs/heel-strikes keep their
                             // intentional sole angles
    // live (game loop / debug)
    float soleOffset = 0.09F;   // m, ankle joint height above the skinned sole (bind)
    float leftWeight = 0.0F;    // blended IK weight per foot
    float rightWeight = 0.0F;
    bool leftPlanted = false;   // the sensor clamped this foot this frame
    bool rightPlanted = false;
    glm::vec3 leftPlant{0.0F};  // last sensor output (the solved ankle target)
    glm::vec3 rightPlant{0.0F};
    int guardReleases = 0;      // frames the reach guard released an
                                // over-extended plant (selftest asserts this
                                // fires on steep ground at walk speed)
};

// FootGrounding.cpp -- the legs' share of the IK pass (the arms are
// ArmReach): every frame both ankles are planted on the world the renderer
// and the capsules agree on. Same doctrine ("Physics as a sensor, math as
// solver"): PhysicsWorld::clampSphereTarget answers "which surface is under
// this ankle" (the exact analytic heightfield clamp + prop sweeps), and the
// generic TwoBoneIk bends hip -> knee -> ankle toward the answer.
//
// The contract is NEARLY one-way, which is what makes it safe to run under a
// live walk cycle: the sensor drops a sole-sized sphere from just above the
// animated ankle down to plantBand below it. A foot in its swing phase (the
// clip lifts it beyond the band) finds nothing on the way and passes through
// untouched; a foot at or below the surface — the hillside burial this pass
// exists for (the capsule anchor puts both feet on ONE height while the
// terrain rises across them) — is lifted onto the surface, slope-aware; a
// foot the surface passes WITHIN the band (the same anchor leaves the
// down-slope foot hovering) is pressed down onto it. Beyond the band,
// floating is the animation's business; sinking is always the sensor's.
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
    // may be null (no sensor -> nothing to fix). `walking` enables gait-only
    // swing/reach guards; idle turns must keep reacquiring ground support.
    void update(engine::Animator& animator, const glm::mat4& modelToWorld,
        engine::PhysicsWorld* physics, float deltaSeconds, bool walking = true);

    [[nodiscard]] const FootTuning& tuning() const { return m_tuning; }
    [[nodiscard]] FootTuning& tuning() { return m_tuning; }
    [[nodiscard]] bool attached() const { return m_attached; }

private:
    struct Foot {
        engine::TwoBoneIk ik;
        glm::vec3 soleDirLocal{0.0F, -1.0F, 0.0F}; // sole direction, foot-local (bind)
        float weight = 0.0F;                       // blended IK weight
        float span = 0.0F;                         // hip->knee->ankle length, world m
        glm::vec3 target{0.0F};                    // rate-limited ankle target (world)
        bool lifting = false;                      // target armed for this plant
        bool ridedOut = false;                     // a ride release fired: no
                                                   // re-plant until the clip's
                                                   // own swing clears it (the
                                                   // anti-flap stick)
        float prevAnkleY = 0.0F;                   // last frame's clip ankle Y
        float prevAnchorY = 0.0F;                  // last frame's anchor Y
        bool hasPrev = false;                      // prev* are live (the swing
                                                   // gate reads local rise)
        glm::quat lastRoll{1.0F, 0.0F, 0.0F, 0.0F}; // last plant's foot roll (node space),
                                                    // frozen through the fade-out
        bool rolled = false;                       // lastRoll is live (plant active)
    };

    void updateFoot(engine::Animator& animator, const glm::mat4& modelToWorld,
        engine::PhysicsWorld* physics, float deltaSeconds, bool walking, Foot& foot, float& weightOut,
        bool& plantedOut, glm::vec3& plantOut);

    Foot m_left;
    Foot m_right;
    FootTuning m_tuning;
    bool m_attached = false;
};

} // namespace engine
