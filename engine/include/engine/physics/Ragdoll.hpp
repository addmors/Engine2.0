#pragma once

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>

#include <glm/glm.hpp>

#include <memory>
#include <array>
#include <limits>
#include <utility>
#include <vector>

#include "engine/assets/Animator.hpp" // Animator::Trs in member declarations

namespace engine {

class PhysicsWorld;
class PlayerController;

// Skeletal ragdoll for the player avatar. On construction it seeds one Jolt
// collider per body part (capsules, with flat boxes for the feet) at the animator's CURRENT
// animated pose — mapped through the renderer's model matrix, so the ragdoll
// appears exactly where the skinned avatar was drawn — and links the parts
// with human-like joints: cone-twist "ball" joints for the spine, shoulders,
// hips, wrists and ankles, plus true hinge joints for the knees and elbows,
// so limbs only flex the human way (the knee never hyperextends, the elbow
// never bends backwards, the shoulders never swing behind the back, the spine
// barely folds or twists). update() then
// reads the simulated transforms back into the animator's pose, so the very
// same GPU skinning that played the clips now plays the physics. Dropping
// the object detaches everything again and clip animation takes over.
//
// Coordinate mapping (mirrors Animator::composePose): the flat node tree, the
// skinning palette and the vertices all live in one space — the rig's own
// node space, in which `modelToWorld` (the matrix drawSkinned uses) converts
// into world meters. Therefore
//   world bone global = modelToWorld * g(bone)
//   g(bone) back      = inverse(modelToWorld) * world bone global
// Per frame the bone's world global is recovered as
//   W = B_now * B_seed^-1 * W_seed   (rigid delta of the capsule transform)
// and the driven node's local TRS = inverse(parent g) * g. The parent
// global resolves to the parent part's current global, or — through nodes the
// ragdoll does not simulate (neck, shoulders) — to a driven ancestor's
// current global composed with its frozen snapshot offset, or to the frozen
// snapshot global (the root chain above the hips). The identity
// g = inv(M2W) * B_now * inv(B_seed) * M2W * g_seed is exact, so the seed pose
// round-trips without drift or activation pop.
//
// The object must not outlive its PhysicsWorld or Animator (main owns both
// longer). Bodies/constraints attach directly through PhysicsWorld::world();
// they are NOT part of the spawn-snapshot bookkeeping.
class Ragdoll final {
public:
    // Seeds every body from the animator's CURRENT pose. Main must have run
    // Animator::update() this frame (the palette on screen is the seed).
    // With `enableSelfCollision` the joint-linked capsules are NOT excluded
    // from each other (the classic ragdoll filters them out): the solver then
    // also resolves their overlap at the joints as contacts. Off by default —
    // the capsule end-caps overlap at every joint by design.
    // `inheritedVelocity` is stamped on EVERY body at seed time — the momentum
    // the player capsule carried at activation (pass PlayerController::velocity(),
    // the walking/jumping inertia). Without it the doll drops dead in place;
    // with it the feet catch the ground while the torso keeps moving, which
    // produces the natural forward trip through the joints. On top of the
    // rigid velocity every part receives ITS OWN velocity from the animation:
    // the animator's last two sampled poses are finite-differenced per bone
    // (seedMomentum), so a waving arm keeps waving and a mid-stride leg keeps
    // cycling into the fall.
    Ragdoll(PhysicsWorld& world, Animator& animator, const glm::mat4& modelToWorld,
        bool enableSelfCollision = false, const glm::vec3& inheritedVelocity = glm::vec3{0.0F});
    ~Ragdoll();

    Ragdoll(const Ragdoll&) = delete;
    Ragdoll& operator=(const Ragdoll&) = delete;

    // Body transforms -> node-local TRS -> animator palette (same
    // composePalette path the clips use). Call once per frame, after the step.
    void update();

    // Joint-space pose tracking only; no root support or balance forces.
    // Limits remain relative to the activation pose. Change settings/targets
    // on the simulation thread before PhysicsWorld::step().
    struct MotorSettings {
        float frequency = 6.0F;
        float damping = 1.0F;
        float maxTorque = 160.0F;
    };
    void setMotorSettings(const MotorSettings& settings);
    void setMotorsEnabled(bool enabled);
    [[nodiscard]] bool motorsEnabled() const { return m_motorsEnabled; }
    // Sample an independent animation target before stepping physics.
    void driveToPose(const Animator& target, const glm::mat4& modelToWorld);
    // Align a pose with a physical part for sensors (0 = hips, 1 = torso).
    [[nodiscard]] glm::mat4 poseToWorld(const Animator& pose, int anchorPart = 0) const;
    void addImpulse(int partIndex, const glm::vec3& impulse);
    void setStandingAssistEnabled(bool enabled) {
        if (enabled != m_standingAssist) {
            m_supported = false;
            for (auto& foot : m_footDrives) {
                foot.planted = false;
                foot.swingTime = 1.0F;
            }
        }
        m_standingAssist = enabled;
    }
    [[nodiscard]] bool standingAssistEnabled() const { return m_standingAssist; }
    [[nodiscard]] bool standingSupported() const { return m_supported; }
    [[nodiscard]] std::array<float, 2> footGroundClearances() const { return m_footClearances; }
    [[nodiscard]] std::array<bool, 2> footGroundContacts() const;
    [[nodiscard]] std::array<bool, 2> footPlantStates() const {
        return {m_footDrives[0].planted, m_footDrives[1].planted};
    }
    [[nodiscard]] std::array<float, 2> ankleTargetClamps() const { return m_ankleTargetClamps; }
    void stepStandingAssist();
    // Non-owning guide; the controller must outlive this ragdoll.
    void setStandingGuide(PlayerController* guide);

    // World position of the pelvis body — camera anchor while ragdolling.
    [[nodiscard]] glm::vec3 hipsPosition() const;

    // Experiment diagnostics: worst world gap between a joint's two anchor
    // points (0.0 when every joint holds exactly), the fastest body, and the
    // current hinge angles.
    [[nodiscard]] float maxJointStretch() const;
    [[nodiscard]] float maxBodySpeed() const;

    // Per-part velocities read straight off the bodies (tests/diagnostics;
    // index = the part table order in Ragdoll.cpp: 0 pelvis, 11 left hand,
    // 14 right hand...). Zero for an out-of-range index.
    [[nodiscard]] glm::vec3 partLinearVelocity(int partIndex) const;
    [[nodiscard]] glm::vec3 partAngularVelocity(int partIndex) const;

    // Current angle of every hinge (rad, joint-table order: left knee, right
    // knee, left elbow, right elbow). 0 = the seed pose; knee flexion (heel
    // backwards) is positive, elbow flexion (hand forwards) is negative.
    // Angles preserve the existing seed-relative sign convention.
    [[nodiscard]] std::vector<float> hingeAngles();
    [[nodiscard]] std::vector<float> hingeTargetAngles() const;
    [[nodiscard]] const std::vector<float>& rawHingeTargets() const { return m_rawHingeTargets; }

    // Debug visualization: world transform + live dimensions of every part
    // collider (capsule axis = local Y, segment = 2*halfCylinder, cap spheres
    // = radius; feet have nonzero boxHalfExtents). Lets the renderer draw the REAL colliders over the skinned
    // corpse to compare visuals against physics.
    struct ColliderSnapshot {
        glm::vec3 center{};
        glm::quat rotation{1.0F, 0.0F, 0.0F, 0.0F};
        float radius = 0.0F;
        float halfCylinder = 0.0F;
        glm::vec3 boxHalfExtents{0.0F};
        glm::vec3 worldHalfExtents{0.0F};
    };
    [[nodiscard]] std::vector<ColliderSnapshot> colliderSnapshots() const;

    // False when the rig was missing a required bone (nothing was attached).
    [[nodiscard]] bool valid() const { return m_valid; }
    [[nodiscard]] size_t bodyCount() const { return m_parts.size(); }

private:
    // One simulated body covering one bone segment [bone .. endBone]: a
    // capsule aligned along the segment, centered on its midpoint.
    struct Part {
        const char* bone = nullptr;    // node this body drives (e.g. "LeftUpLeg")
        const char* endBone = nullptr; // node whose joint closes the segment
        float radius = 0.05F;          // collider radius, world units
        float mass = 1.0F;             // kg

        int nodeIndex = -1;    // resolved at build
        int endNodeIndex = -1; // -1 = synthesize a short stub segment

        // How the driven node's PARENT global resolves per frame (see class
        // comment): the parent node may be driven itself, hang off a driven
        // ancestor through frozen snapshot locals, or be constant.
        int parentNode = -1;
        int parentPart = -1;
        int drivenAncestor = -1;
        glm::mat4 parentRel{1.0F}; // parent global = ancestor global * parentRel
        bool parentIsPart = false;

        // Seed data (fixed at build):
        glm::mat4 boneWorldSeed{1.0F};       // world bone global at seed time
        glm::mat4 bodySeed{1.0F};              // capsule world transform at seed time
        glm::mat4 invBodySeed{1.0F};         // inverse of bodySeed (glm form)
        glm::vec3 dirSeed{0.0F, 1.0F, 0.0F}; // segment direction, world
        glm::vec3 startJoint{0.0F};          // pivot where joints attach, world

        glm::mat4 nodeCurrent{1.0F}; // per-frame back-converted node global

        // Owned Jolt objects; detached from the world in ~Ragdoll.
        JPH::RefConst<JPH::Shape> shape;
        float halfCylinder = 0.0F;
        glm::vec3 boxHalfExtents{0.0F};
        JPH::BodyID body;
    };

    // Joint between a child part and its parent part, pivoting at the
    // child's start joint. Both constraint frames map to the SAME world
    // frame at seed time (ball: X = the child's bone direction; hinge:
    // Z = the body's medio-lateral axis), so every limit is a deviation FROM
    // THE SEED POSE — the pose at activation is always exactly inside its
    // limits, no startup jerk, whatever the clips were doing.
    enum class JointKind {
        Ball,  // cone-twist: swing cone + twist roll around the bone
        Hinge, // one axis with a signed range (knees, elbows)
    };
    struct JointSpec {
        int parentPart = 0;
        int childPart = 0;
        JointKind kind = JointKind::Ball;
        // Ball: cone semi-axes / roll around the bone (rad from seed).
        float swing1 = 0.4F;
        float swing2 = 0.4F;
        float twist = 0.3F;
        // Hinge: allowed angle range around the axis (rad, 0 = seed pose).
        // Axis = the body's right; knee flexion (heel backwards) is POSITIVE
        // and elbow flexion (hand forwards) NEGATIVE on this rig (its DAE
        // bone layout is mirrored; testRagdoll's hinge-sign audit pins the
        // signs). The derivation lives in Ragdoll.cpp buildJoints() above
        // kSpecs; both windows must contain the seed's 0.
        float low = 0.0F;
        float high = 0.0F;
    };

    bool buildPart(Part& part, const glm::mat4& modelToWorld);
    static glm::vec3 partHalfExtents(const Part& part, const glm::quat& rotation);
    void resolveParent(Part& part);
    void buildJoints();
    void setJointMotorTargets(const std::vector<glm::quat>& rotations);
    void fitLegToFoot(size_t foot, const glm::vec3& center, const glm::quat& footRotation, float pelvisHeight,
        std::vector<glm::quat>& rotations);
    // Stamps per-body velocities at seed time: the rigid inheritedVelocity
    // plus every part's own animation velocity, finite-differenced from the
    // animator's last two sampled poses.
    void seedMomentum(const glm::mat4& modelToWorld);

    PhysicsWorld& m_world;
    Animator& m_animator;
    // Joint-linked (adjacent) capsules are ALWAYS excluded from collision —
    // they overlap at the joints by design, and their contacts fight the
    // constraints (plank-like bracing + convulsive jitter). When true, the
    // remaining (non-adjacent) ragdoll parts also collide with each other.
    bool m_selfCollide = false;

    // Diagnostics probe: the two anchor points of one joint (co-located by
    // the solver) plus the bodies that carry them — works for every joint
    // type, so maxJointStretch() needs no per-type casts.
    struct JointProbe {
        JPH::BodyID bodyA;
        JPH::BodyID bodyB;
        JPH::Vec3 pivotInA{};
        JPH::Vec3 pivotInB{};
    };

    std::vector<Part> m_parts;
    JPH::Ref<JPH::GroupFilterTable> m_collisionFilter;
    JPH::CollisionGroup::GroupID m_collisionGroup = 0;
    std::vector<JPH::Ref<JPH::TwoBodyConstraint>> m_joints;
    std::vector<JPH::HingeConstraint*> m_hinges; // non-owning, for hingeAngles()
    std::vector<JointProbe> m_jointProbes;    // non-owning, for maxJointStretch()

    // The body's medio-lateral axis (left shoulder joint -> right shoulder
    // joint, points toward the character's RIGHT): orients the knee/elbow
    // hinge axes so flexion goes the human way in any seed pose.
    glm::vec3 m_characterRight{1.0F, 0.0F, 0.0F};

    // Seed pose: frozen snapshot locals + the node globals they compose to.
    std::vector<Animator::Trs> m_seedLocals;
    std::vector<glm::mat4> m_snapshotGlobals;

    glm::mat4 m_backRoot{1.0F}; // inverse(modelToWorld)
    // Momentum the player capsule carried at activation, stamped on every
    // body at seed time (walking/jumping inertia).
    glm::vec3 m_inheritedVelocity{0.0F};
    PlayerController* m_standingGuide = nullptr;
    glm::vec3 m_guideOrigin{0.0F};
    glm::vec3 m_guidePrevious{0.0F};
    bool m_standingAssist = false;
    bool m_supported = false;
    float m_animatedPelvisOffset = 0.0F;
    std::array<float, 2> m_footClearances{std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity()};
    std::array<JPH::BodyID, 2> m_footGroundBodies;
    std::vector<glm::quat> m_targetRotations;
    std::array<float, 2> m_ankleTargetClamps{};
    struct FootDrive {
        float lift = 0.0F;
        float liftVelocity = 0.0F; // ankle height derivative; independent of shoe pitch
        float swingTime = 1.0F;
        glm::vec3 targetOffset{0.0F};
        glm::vec3 animationVelocity{0.0F};
        glm::vec3 previousCenter{0.0F};
        glm::vec3 anchor{0.0F};
        glm::quat anchorRotation{1.0F, 0.0F, 0.0F, 0.0F};
        bool sampled = false;
        bool planted = false;
    };
    std::array<FootDrive, 2> m_footDrives;
    size_t m_gaitClip = std::numeric_limits<size_t>::max();
    std::array<float, 2> m_gaitMinHeights{};
    MotorSettings m_motorSettings;
    bool m_motorsEnabled = false;
    std::vector<std::pair<int, int>> m_jointParts;
    std::vector<float> m_rawHingeTargets;
    bool m_valid = false;
};

} // namespace engine
