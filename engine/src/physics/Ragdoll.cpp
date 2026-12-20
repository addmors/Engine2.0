#include "engine/physics/Ragdoll.hpp"

#include <array>
#include <cmath>
#include <atomic>
#include <stdexcept>
#include <string_view>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Body/BodyLockMulti.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/core/Log.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/physics/PlayerController.hpp"

namespace engine {
namespace {

// One capsule per part; the segment = [bone joint .. endBone joint] of the
// rig, so bodies always match wherever the clips (or the seed pose) put the
// skeleton. Masses sum to ~79 kg for the 1.8 m avatar.
struct PartDef {
    const char* bone;
    const char* endBone;
    float radius; // world units
    float mass;   // kg
};

// Order = parents before children (indices referenced by the joint table).
constexpr std::array<PartDef, 15> kPartDefs{{
    {"Hips", "Spine", 0.11F, 14.0F},                 // 0 pelvis
    {"Spine", "Head", 0.12F, 22.0F},                 // 1 torso (Spine..Spine2 rigid)
    {"Head", "HeadTop_End", 0.085F, 5.0F},           // 2 head
    {"LeftUpLeg", "LeftLeg", 0.075F, 9.0F},          // 3 left thigh
    {"LeftLeg", "LeftFoot", 0.06F, 5.0F},            // 4 left shin
    {"LeftFoot", "LeftToeBase", 0.045F, 1.2F},       // 5 left foot
    {"RightUpLeg", "RightLeg", 0.075F, 9.0F},        // 6 right thigh
    {"RightLeg", "RightFoot", 0.06F, 5.0F},          // 7 right shin
    {"RightFoot", "RightToeBase", 0.045F, 1.2F},     // 8 right foot
    {"LeftArm", "LeftForeArm", 0.05F, 2.2F},         // 9 left upper arm
    {"LeftForeArm", "LeftHand", 0.045F, 1.4F},       // 10 left forearm
    {"LeftHand", "LeftHandMiddle1", 0.035F, 0.4F},   // 11 left hand (fingers stay posed)
    {"RightArm", "RightForeArm", 0.05F, 2.2F},       // 12 right upper arm
    {"RightForeArm", "RightHand", 0.045F, 1.4F},     // 13 right forearm
    {"RightHand", "RightHandMiddle1", 0.035F, 0.4F}, // 14 right hand (fingers stay posed)
}};

glm::mat4 toGlm(JPH::RMat44Arg t)
{
    const auto q = t.GetQuaternion();
    const auto v = t.GetTranslation();
    return glm::translate(glm::mat4{1.0F}, glm::vec3{v.GetX(), v.GetY(), v.GetZ()})
        * glm::mat4_cast(glm::quat{q.GetW(), q.GetX(), q.GetY(), q.GetZ()});
}
JPH::Vec3 toJolt(const glm::vec3& v) { return {v.x, v.y, v.z}; }
JPH::RVec3 toPosition(const glm::vec3& v) { return {v.x, v.y, v.z}; }

// Quaternion rotating +Y onto `dir` (short arc): capsule bodies use +Y as
// their axis, so this orients the collider along the bone segment.
glm::quat yRotationTo(const glm::vec3& dir)
{
    const glm::vec3 up{0.0F, 1.0F, 0.0F};
    const float d = glm::dot(up, dir);
    if (d > 0.9995F) {
        return glm::quat{1.0F, 0.0F, 0.0F, 0.0F};
    }
    if (d < -0.9995F) { // 180 degrees: any axis perpendicular to +Y
        return glm::angleAxis(glm::pi<float>(), glm::vec3{0.0F, 0.0F, 1.0F});
    }
    const glm::vec3 axis = glm::cross(up, dir);
    return glm::normalize(glm::quat{1.0F + d, axis.x, axis.y, axis.z});
}

// `v` projected onto the plane perpendicular to `ref` and normalized; when
// `v` is (nearly) parallel to `ref`, any perpendicular to `ref` is returned.
glm::vec3 orthogonalized(const glm::vec3& v, const glm::vec3& ref)
{
    glm::vec3 out = v - ref * glm::dot(v, ref);
    if (glm::length(out) < 1e-5F) {
        const glm::vec3 helper = std::abs(ref.y) < 0.95F ? glm::vec3{0.0F, 1.0F, 0.0F}
                                                         : glm::vec3{1.0F, 0.0F, 0.0F};
        out = helper - ref * glm::dot(helper, ref);
    }
    return glm::normalize(out);
}

} // namespace

Ragdoll::Ragdoll(PhysicsWorld& world, Animator& animator, const glm::mat4& modelToWorld,
    bool enableSelfCollision, const glm::vec3& inheritedVelocity)
    : m_world(world)
    , m_animator(animator)
    , m_selfCollide(enableSelfCollision)
    , m_inheritedVelocity(inheritedVelocity)
{
    static std::atomic<JPH::uint32> nextGroup{0};
    m_collisionGroup = nextGroup.fetch_add(1);
    if (m_collisionGroup == JPH::CollisionGroup::cInvalidGroup) {
        throw std::runtime_error("Ragdoll collision group IDs exhausted");
    }
    // One subgroup per part; this filters individual limb pairs, not object layers.
    m_collisionFilter = new JPH::GroupFilterTable(static_cast<JPH::uint>(kPartDefs.size()));
    // Seed pose: everything the ragdoll does not drive stays on this
    // snapshot (neck, shoulders, fingers...), and the node globals resolve
    // the bone joints the bodies are seeded from.
    m_seedLocals = animator.snapshotPose();
    m_snapshotGlobals.resize(static_cast<size_t>(animator.nodeCount()));
    for (size_t i = 0; i < m_snapshotGlobals.size(); ++i) {
        m_snapshotGlobals[i] = animator.nodeGlobalTransform(static_cast<int>(i));
    }
    m_backRoot = glm::inverse(modelToWorld);

    try {
        for (const PartDef& def : kPartDefs) {
            Part& part = m_parts.emplace_back();
            part.bone = def.bone;
            part.endBone = def.endBone;
            part.radius = def.radius;
            part.mass = def.mass;
            if (!buildPart(part, modelToWorld)) {
                return; // m_valid stays false; the destructor detaches what exists
            }
        }

        for (Part& part : m_parts) {
            resolveParent(part);
        }

        // Medio-lateral body axis from the shoulder line (left shoulder joint ->
        // right shoulder joint, toward the character's right): the knee/elbow
        // hinges flex around it, human-style, in whatever pose the seed is.
        if (m_parts.size() > 12) {
            const glm::vec3 leftToRight = m_parts[12].startJoint - m_parts[9].startJoint;
            if (glm::length(leftToRight) > 1e-5F) {
                m_characterRight = glm::normalize(leftToRight);
            }
        }

        buildJoints();
        // Momentum handover: the capsule's rigid velocity plus every part's own
        // animation velocity (see seedMomentum).
        seedMomentum(modelToWorld);

        m_valid = true;
        m_world.registerRagdoll(this);
        Log::info("ragdoll built: {} bodies, {} joints ({} ball, {} hinge), self-collision: {}",
            m_parts.size(), m_joints.size(), m_joints.size() - m_hinges.size(), m_hinges.size(),
            m_selfCollide ? "on" : "off");
    } catch (...) {
        m_world.unregisterRagdoll(this);
        for (const auto& joint : m_joints) {
            m_world.world()->RemoveConstraint(joint.GetPtr());
        }
        m_joints.clear();
        auto& bodies = m_world.world()->GetBodyInterface();
        for (Part& part : m_parts) {
            if (!part.body.IsInvalid()) {
                bodies.RemoveBody(part.body);
                bodies.DestroyBody(part.body);
                part.body = JPH::BodyID{};
            }
        }
        throw;
    }

}

// Seed-time momentum handover. Base: the rigid `inheritedVelocity` — the
// player capsule's walking/jumping inertia, stamped on every body. On top,
// every part receives the velocity its bones were carrying in the ANIMATION:
// the animator's last two sampled poses are finite-differenced per bone
// joint, so the motion the avatar was visibly doing at activation (a waving
// arm, a mid-stride leg) continues into the ragdoll instead of snapping to
// one uniform glide. Node-space deltas map to world m/s through
// mat3(modelToWorld) — the exact linear map that placed the seed joints.
void Ragdoll::seedMomentum(const glm::mat4& modelToWorld)
{
    std::vector<glm::vec3> linear(m_parts.size(), m_inheritedVelocity);
    std::vector<glm::vec3> angular(m_parts.size(), glm::vec3{0.0F});

    const std::span<const glm::mat4> previousGlobals = m_animator.previousGlobals();
    const float poseDelta = m_animator.previousDeltaSeconds();
    if (!previousGlobals.empty() && previousGlobals.size() == m_snapshotGlobals.size()
        && poseDelta > 1e-5F) {
        const glm::mat3 nodeToWorld = glm::mat3(modelToWorld);
        const float rate = 1.0F / poseDelta;

        // Beyond any plausible body motion: the clip's loop seam or an IK
        // plant snap teleports bones between samples, and differencing that
        // jump would fabricate velocities — the animation component drops
        // out entirely (the rigid capsule velocity still applies).
        constexpr float kMaxPartSpeed = 15.0F; // m/s relative to the character
        constexpr float kMaxPartSpin = 25.0F;  // rad/s

        std::vector<glm::vec3> animLinear(m_parts.size(), glm::vec3{0.0F});
        std::vector<glm::vec3> animAngular(m_parts.size(), glm::vec3{0.0F});
        bool plausible = true;
        for (size_t i = 0; i < m_parts.size(); ++i) {
            const Part& part = m_parts[i];
            const auto jointVelocity = [&](int nodeIndex) {
                const glm::vec3 delta
                    = glm::vec3{m_snapshotGlobals[static_cast<size_t>(nodeIndex)][3]}
                    - glm::vec3{previousGlobals[static_cast<size_t>(nodeIndex)][3]};
                return nodeToWorld * (delta * rate); // node units -> world m/s
            };
            const glm::vec3 startVelocity = jointVelocity(part.nodeIndex);
            glm::vec3 endVelocity = startVelocity;
            glm::vec3 spin{0.0F};
            if (part.endNodeIndex >= 0) {
                endVelocity = jointVelocity(part.endNodeIndex);
                // The segment moves as one rigid bone: its rotation rate comes
                // from the direction change of [start .. end]. The twist roll
                // around the bone axis is below perception — skipped.
                const glm::vec3 segmentNow
                    = glm::vec3{m_snapshotGlobals[static_cast<size_t>(part.endNodeIndex)][3]}
                    - glm::vec3{m_snapshotGlobals[static_cast<size_t>(part.nodeIndex)][3]};
                const glm::vec3 segmentBefore
                    = glm::vec3{previousGlobals[static_cast<size_t>(part.endNodeIndex)][3]}
                    - glm::vec3{previousGlobals[static_cast<size_t>(part.nodeIndex)][3]};
                if (glm::dot(segmentNow, segmentNow) > 1e-12F
                    && glm::dot(segmentBefore, segmentBefore) > 1e-12F) {
                    const glm::vec3 dirNow = glm::normalize(segmentNow);
                    const glm::vec3 dirBefore = glm::normalize(segmentBefore);
                    const glm::vec3 axis = glm::cross(dirBefore, dirNow);
                    const float axisLength = glm::length(axis);
                    if (axisLength > 1e-6F) {
                        const float angle = std::acos(glm::clamp(glm::dot(dirBefore, dirNow),
                            -1.0F, 1.0F));
                        if (angle * rate < kMaxPartSpin) {
                            spin = glm::normalize(nodeToWorld * (axis / axisLength))
                                * (angle * rate);
                        }
                    }
                }
            }
            // The body's center rides the segment midpoint: one rigid bone
            // makes the midpoint velocity the exact average of the joints'.
            animLinear[i] = 0.5F * (startVelocity + endVelocity);
            animAngular[i] = spin;
            plausible = plausible && glm::length(animLinear[i]) < kMaxPartSpeed;
        }

        if (plausible) {
            float peakLinear = 0.0F;
            float peakSpin = 0.0F;
            for (size_t i = 0; i < m_parts.size(); ++i) {
                linear[i] += animLinear[i];
                angular[i] = animAngular[i];
                peakLinear = glm::max(peakLinear, glm::length(animLinear[i]));
                peakSpin = glm::max(peakSpin, glm::length(animAngular[i]));
            }
            Log::info("ragdoll animation momentum: peak part {:.2f} m/s, {:.2f} rad/s",
                peakLinear, peakSpin);
        } else {
            Log::info("ragdoll animation momentum: implausible pose delta, skipped");
        }
    }

    for (size_t i = 0; i < m_parts.size(); ++i) {
        m_world.world()->GetBodyInterface().SetLinearVelocity(m_parts[i].body, toJolt(linear[i]));
        m_world.world()->GetBodyInterface().SetAngularVelocity(m_parts[i].body, toJolt(angular[i]));
    }
    Log::info("ragdoll inherited velocity: {:.2f}, {:.2f}, {:.2f}",
        m_inheritedVelocity.x, m_inheritedVelocity.y, m_inheritedVelocity.z);
}

Ragdoll::~Ragdoll()
{
    m_world.unregisterRagdoll(this);
    for (const auto& joint : m_joints) {
        m_world.world()->RemoveConstraint(joint.GetPtr());
    }
    m_joints.clear();
    auto& bodies = m_world.world()->GetBodyInterface();
    for (Part& part : m_parts) {
        if (!part.body.IsInvalid()) {
            bodies.RemoveBody(part.body);
            bodies.DestroyBody(part.body);
        }
    }
    m_parts.clear();
}

bool Ragdoll::buildPart(Part& part, const glm::mat4& modelToWorld)
{
    part.nodeIndex = m_animator.nodeIndexForBone(part.bone);
    if (part.nodeIndex < 0) {
        Log::error("Ragdoll: bone '{}' not found in the rig", part.bone);
        return false;
    }
    part.endNodeIndex = part.endBone != nullptr ? m_animator.nodeIndexForBone(part.endBone) : -1;

    // Bone globals are already in the rig's node space (the loader applies no
    // assimp unit wrap — see Animator::composePose), and modelToWorld is the
    // matrix drawSkinned uses, so the seed world matrix is a plain product.
    part.boneWorldSeed
        = modelToWorld * m_animator.nodeGlobalTransform(part.nodeIndex);
    part.startJoint = glm::vec3{part.boneWorldSeed[3]}; // a bone's origin IS its joint

    // Segment end = the child joint; defines the capsule's extent.
    glm::vec3 endJoint = part.startJoint;
    if (part.endNodeIndex >= 0) {
        const glm::mat4 endWorld
            = modelToWorld * m_animator.nodeGlobalTransform(part.endNodeIndex);
        endJoint = glm::vec3{endWorld[3]};
    } else {
        // Missing end bone: short stub along the bone's world X axis.
        endJoint += glm::mat3(part.boneWorldSeed) * glm::vec3{0.06F, 0.0F, 0.0F};
    }
    const glm::vec3 segment = endJoint - part.startJoint;
    const float length = glm::length(segment);
    part.dirSeed = length > 1e-5F
        ? segment / length
        : glm::normalize(glm::mat3(part.boneWorldSeed) * glm::vec3{1.0F, 0.0F, 0.0F});
    const float cylinder = glm::max(length - 2.0F * part.radius, 0.01F);

    const bool foot = part.bone == std::string_view{"LeftFoot"} || part.bone == std::string_view{"RightFoot"};
    part.halfCylinder = 0.5F * cylinder;
    glm::quat axisRotation = yRotationTo(part.dirSeed);
    glm::vec3 center = 0.5F * (part.startJoint + endJoint);
    if (foot) {
        // Keep the sole level: the ankle-to-toe segment slopes down through
        // the shoe and is not the sole's forward axis.
        const auto forward = orthogonalized(part.dirSeed, glm::vec3{0, 1, 0});
        const auto right = glm::cross(glm::vec3{0, 1, 0}, forward);
        axisRotation = glm::quat_cast(glm::mat3{right, forward, glm::cross(right, forward)});
        part.boxHalfExtents = {part.radius, length * 0.5F, part.radius};
        // Joint endpoints omit the heel behind the ankle and the toe tips.
        // Fit the entire visible foot in the collider's own frame instead.
        const auto vertices = m_animator.skinnedVerticesForBone(part.bone);
        if (!vertices.empty()) {
            const auto inverseRotation = glm::inverse(axisRotation);
            glm::vec3 low{std::numeric_limits<float>::max()};
            glm::vec3 high{std::numeric_limits<float>::lowest()};
            for (const auto& vertex : vertices) {
                const auto local = inverseRotation * (glm::vec3{modelToWorld * glm::vec4{vertex, 1.0F}} - center);
                low = glm::min(low, local);
                high = glm::max(high, local);
            }
            center += axisRotation * (0.5F * (low + high));
            // Cover Jolt's rounded box corners as well as solver penetration slop.
            part.boxHalfExtents = glm::max(0.5F * (high - low) + glm::vec3{0.01F}, glm::vec3{0.015F});
        }
        part.shape = new JPH::BoxShape(toJolt(part.boxHalfExtents), 0.005F);
    } else {
        part.shape = new JPH::CapsuleShape(part.halfCylinder, part.radius);
    }
    part.bodySeed = glm::translate(glm::mat4{1.0F}, center) * glm::mat4_cast(axisRotation);
    part.invBodySeed = glm::inverse(part.bodySeed);
    JPH::BodyCreationSettings settings(part.shape.GetPtr(), toPosition(center),
        JPH::Quat{axisRotation.x, axisRotation.y, axisRotation.z, axisRotation.w},
        JPH::EMotionType::Dynamic, PhysicsLayers::Ragdoll);
    settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    settings.mMassPropertiesOverride.mMass = part.mass;
    settings.mLinearDamping = 0.05F;
    settings.mAngularDamping = 0.85F;
    settings.mFriction = foot ? 1.5F : 0.8F;
    settings.mRestitution = foot ? 0.0F : 0.05F;
    // Sleeping uses the default Jolt thresholds.
    settings.mCollisionGroup = JPH::CollisionGroup(m_collisionFilter.GetPtr(), m_collisionGroup,
        static_cast<JPH::uint32>(m_parts.size() - 1));
    part.body = m_world.world()->GetBodyInterface().CreateAndAddBody(settings, JPH::EActivation::Activate);
    if (part.body.IsInvalid()) {
        Log::error("Ragdoll: body capacity exhausted");
        return false;
    }
    return true;
}

// Live capsule geometry for debug rendering: read straight from the bodies
// and shapes, so the visualization can never drift from the simulation.
glm::vec3 Ragdoll::partHalfExtents(const Part& part, const glm::quat& rotation)
{
    if (part.boxHalfExtents.x > 0.0F) {
        const auto basis = glm::mat3_cast(rotation);
        return glm::abs(basis[0]) * part.boxHalfExtents.x
            + glm::abs(basis[1]) * part.boxHalfExtents.y
            + glm::abs(basis[2]) * part.boxHalfExtents.z;
    }
    return glm::abs(rotation * glm::vec3{0, 1, 0}) * part.halfCylinder + part.radius;
}

std::vector<Ragdoll::ColliderSnapshot> Ragdoll::colliderSnapshots() const
{
    std::vector<ColliderSnapshot> result;
    result.reserve(m_parts.size());
    for (const Part& part : m_parts) {
        const auto& bodies = m_world.world()->GetBodyInterface();
        const auto origin = bodies.GetPosition(part.body);
        const auto rotation = bodies.GetRotation(part.body);
        ColliderSnapshot snapshot;
        snapshot.center = {origin.GetX(), origin.GetY(), origin.GetZ()};
        snapshot.rotation = {rotation.GetW(), rotation.GetX(), rotation.GetY(), rotation.GetZ()};
        snapshot.radius = part.radius;
        snapshot.halfCylinder = part.halfCylinder;
        snapshot.boxHalfExtents = part.boxHalfExtents;
        snapshot.worldHalfExtents = partHalfExtents(part, snapshot.rotation);
        result.push_back(snapshot);
    }
    return result;
}

void Ragdoll::resolveParent(Part& part)
{
    part.parentNode = m_animator.nodeParentIndex(part.nodeIndex);
    if (part.parentNode < 0) {
        return; // root chain: parent global is identity
    }

    // Direct part parent (e.g. Leg -> UpLeg)?
    for (size_t i = 0; i < m_parts.size(); ++i) {
        if (m_parts[i].nodeIndex == part.parentNode) {
            part.parentIsPart = true;
            part.parentPart = static_cast<int>(i);
            return;
        }
    }

    // Nearest driven ancestor (e.g. Head -> Neck -> ... -> Spine[torso part]):
    // its frozen snapshot offset composes the parent's current global.
    int ancestor = m_animator.nodeParentIndex(part.parentNode);
    while (ancestor >= 0) {
        for (size_t i = 0; i < m_parts.size(); ++i) {
            if (m_parts[i].nodeIndex == ancestor) {
                part.drivenAncestor = static_cast<int>(i);
                part.parentRel = glm::inverse(m_snapshotGlobals[static_cast<size_t>(ancestor)])
                    * m_snapshotGlobals[static_cast<size_t>(part.parentNode)];
                return;
            }
        }
        ancestor = m_animator.nodeParentIndex(ancestor);
    }
    // No driven ancestor (root chain above the hips): the parent global is
    // the constant snapshot global — nothing more to precompute.
}

void Ragdoll::buildJoints()
{
    enum class Kind {
        Ball,  // cone-twist: swing cone + twist roll around the bone
        Hinge, // one axis with a signed range (knees, elbows)
    };
    struct JointSpec {
        int parent;
        int child;
        Kind kind;
        float swing1;
        float swing2;
        float twist;
        float low;
        float high;
    };
    constexpr std::array<JointSpec, 14> kSpecs{{
        {0, 1, Kind::Ball, 0.50F, 0.50F, 0.30F, 0.0F, 0.0F},    // waist
        {1, 2, Kind::Ball, 0.55F, 0.55F, 0.40F, 0.0F, 0.0F},    // neck
        {0, 3, Kind::Ball, 0.90F, 0.90F, 0.35F, 0.0F, 0.0F},    // left hip
        {3, 4, Kind::Hinge, 0.0F, 0.0F, 0.0F, -0.10F, 2.40F},   // left knee
        {4, 5, Kind::Ball, 0.75F, 0.75F, 0.35F, 0.0F, 0.0F},    // left ankle
        {0, 6, Kind::Ball, 0.90F, 0.90F, 0.35F, 0.0F, 0.0F},    // right hip
        {6, 7, Kind::Hinge, 0.0F, 0.0F, 0.0F, -0.10F, 2.40F},   // right knee
        {7, 8, Kind::Ball, 0.75F, 0.75F, 0.35F, 0.0F, 0.0F},    // right ankle
        {1, 9, Kind::Ball, 1.65F, 1.65F, 0.60F, 0.0F, 0.0F},    // left shoulder: allow forward reach
        {9, 10, Kind::Hinge, 0.0F, 0.0F, 0.0F, -2.50F, 0.10F}, // left elbow
        {10, 11, Kind::Ball, 0.50F, 0.50F, 0.25F, 0.0F, 0.0F},  // left wrist
        {1, 12, Kind::Ball, 1.65F, 1.65F, 0.60F, 0.0F, 0.0F},   // right shoulder
        {12, 13, Kind::Hinge, 0.0F, 0.0F, 0.0F, -2.50F, 0.10F}, // right elbow
        {13, 14, Kind::Ball, 0.50F, 0.50F, 0.25F, 0.0F, 0.0F},  // right wrist
    }};

    m_joints.reserve(kSpecs.size());
    for (const JointSpec& spec : kSpecs) {
        const Part& parent = m_parts[static_cast<size_t>(spec.parent)];
        const Part& child = m_parts[static_cast<size_t>(spec.child)];

        const JPH::BodyID ids[]{parent.body, child.body};
        JPH::BodyLockMultiWrite lock(m_world.world()->GetBodyLockInterface(), ids, 2);
        JPH::Body* bodyA = lock.GetBody(0);
        JPH::Body* bodyB = lock.GetBody(1);
        if (bodyA == nullptr || bodyB == nullptr) {
            throw std::runtime_error("Ragdoll constraint body unavailable");
        }
        JPH::Ref<JPH::TwoBodyConstraint> joint;
        if (spec.kind == Kind::Ball) {
            JPH::SwingTwistConstraintSettings settings;
            settings.mPosition1 = settings.mPosition2 = toPosition(child.startJoint);
            settings.mTwistAxis1 = settings.mTwistAxis2 = toJolt(child.dirSeed);
            const glm::vec3 helper = std::abs(child.dirSeed.y) > 0.95F
                ? glm::vec3{0, 0, 1} : glm::vec3{0, 1, 0};
            settings.mPlaneAxis1 = settings.mPlaneAxis2 = toJolt(glm::normalize(glm::cross(helper, child.dirSeed)));
            settings.mNormalHalfConeAngle = spec.swing1;
            settings.mPlaneHalfConeAngle = spec.swing2;
            settings.mTwistMinAngle = -spec.twist;
            settings.mTwistMaxAngle = spec.twist;
            settings.mNumVelocityStepsOverride = 20;
            joint = settings.Create(*bodyA, *bodyB);
        } else {
            JPH::HingeConstraintSettings settings;
            settings.mPoint1 = settings.mPoint2 = toPosition(child.startJoint);
            // Negation preserves the original left-handed diagnostic angle convention.
            const glm::vec3 axis = -orthogonalized(m_characterRight, parent.dirSeed);
            settings.mHingeAxis1 = settings.mHingeAxis2 = toJolt(axis);
            settings.mNormalAxis1 = settings.mNormalAxis2 = toJolt(orthogonalized(parent.dirSeed, axis));
            settings.mLimitsMin = spec.low;
            settings.mLimitsMax = spec.high;
            settings.mNumVelocityStepsOverride = 20;
            auto* hinge = static_cast<JPH::HingeConstraint*>(settings.Create(*bodyA, *bodyB));
            m_hinges.push_back(hinge);
            joint = hinge;
        }
        m_jointProbes.push_back({parent.body, child.body,
            toJolt(glm::vec3{parent.invBodySeed * glm::vec4{child.startJoint, 1.0F}}),
            toJolt(glm::vec3{child.invBodySeed * glm::vec4{child.startJoint, 1.0F}})});
        m_collisionFilter->DisableCollision(static_cast<JPH::uint32>(spec.parent), static_cast<JPH::uint32>(spec.child));
        m_world.world()->AddConstraint(joint.GetPtr());
        m_joints.push_back(joint);
        m_jointParts.emplace_back(spec.parent, spec.child);
    }
    if (!m_selfCollide) {
        for (JPH::uint32 i = 0; i < static_cast<JPH::uint32>(m_parts.size()); ++i) {
            for (JPH::uint32 j = i + 1; j < static_cast<JPH::uint32>(m_parts.size()); ++j) {
                m_collisionFilter->DisableCollision(i, j);
            }
        }
    }
}

void Ragdoll::setMotorSettings(const MotorSettings& settings)
{
    if (!std::isfinite(settings.frequency) || !std::isfinite(settings.damping)
        || !std::isfinite(settings.maxTorque)) {
        return;
    }
    m_motorSettings.frequency = glm::clamp(settings.frequency, 0.1F, 20.0F);
    m_motorSettings.damping = glm::clamp(settings.damping, 0.1F, 2.0F);
    m_motorSettings.maxTorque = glm::clamp(settings.maxTorque, 0.0F, 500.0F);
    setMotorsEnabled(m_motorsEnabled);
}

void Ragdoll::setMotorsEnabled(bool enabled)
{
    m_motorsEnabled = enabled && m_valid;
    const auto state = m_motorsEnabled ? JPH::EMotorState::Position : JPH::EMotorState::Off;
    const auto configure = [&](JPH::MotorSettings& settings, float frequencyScale, float torqueScale) {
        settings.mSpringSettings.mFrequency = glm::min(20.0F, m_motorSettings.frequency * frequencyScale);
        settings.mSpringSettings.mDamping = m_motorSettings.damping;
        settings.SetTorqueLimit(m_motorSettings.maxTorque * torqueScale);
    };
    for (size_t index = 0; index < m_joints.size(); ++index) {
        const auto& joint = m_joints[index];
        const int child = m_jointParts[index].second;
        const bool leg = child >= 3 && child <= 8;
        // Upper-body joints need enough authority to resist torso turn inertia.
        // Keep finite torque limits even with a stiff spring.
        const bool core = child == 1 || child == 3 || child == 6;
        const bool neck = child == 2;
        const bool wrist = child == 11 || child == 14;
        const bool shoulder = child == 9 || child == 12;
        const float frequencyScale = neck || child >= 9 ? 3.0F : 2.0F;
        const float torqueScale = core || shoulder ? 3.0F : leg ? 2.0F : neck ? 1.5F : wrist ? 1.0F : 2.0F;
        if (joint->GetSubType() == JPH::EConstraintSubType::Hinge) {
            auto* hinge = static_cast<JPH::HingeConstraint*>(joint.GetPtr());
            configure(hinge->GetMotorSettings(), frequencyScale, torqueScale);
            hinge->SetMotorState(state);
        } else {
            auto* ball = static_cast<JPH::SwingTwistConstraint*>(joint.GetPtr());
            configure(ball->GetSwingMotorSettings(), frequencyScale, torqueScale);
            configure(ball->GetTwistMotorSettings(), frequencyScale, torqueScale);
            ball->SetSwingMotorState(state);
            ball->SetTwistMotorState(state);
        }
    }
    if (m_motorsEnabled) {
        for (const auto& part : m_parts) {
            m_world.world()->GetBodyInterface().ActivateBody(part.body);
        }
    }
}

glm::mat4 Ragdoll::poseToWorld(const Animator& pose, int anchorPart) const
{
    if (!m_valid || pose.nodeCount() != m_animator.nodeCount() || anchorPart < 0
        || static_cast<size_t>(anchorPart) >= m_parts.size()) return glm::inverse(m_backRoot);
    const auto& part = m_parts[static_cast<size_t>(anchorPart)];
    return toGlm(m_world.world()->GetBodyInterface().GetWorldTransform(part.body))
        * part.invBodySeed * part.boneWorldSeed * glm::inverse(pose.nodeGlobalTransform(part.nodeIndex));
}

void Ragdoll::driveToPose(const Animator& target, const glm::mat4& modelToWorld)
{
    if (!m_valid || !m_motorsEnabled || target.nodeCount() != m_animator.nodeCount()) {
        return;
    }
    m_targetRotations.clear();
    for (const Part& part : m_parts) {
        const glm::mat4 desired = modelToWorld * target.nodeGlobalTransform(part.nodeIndex)
            * glm::inverse(part.boneWorldSeed) * part.bodySeed;
        auto q = Animator::decomposeTrs(desired).rotation;
        // Imported clips may animate joint translations as well as rotations.
        // Aim capsules at their sampled end joints, preserving the bone's
        // twist. Foot boxes follow the bone delta: their axis is the sole's
        // forward direction rather than the sloping ankle-to-toe segment.
        if (part.endNodeIndex >= 0 && part.boxHalfExtents.x == 0.0F) {
            const glm::vec3 start{(modelToWorld * target.nodeGlobalTransform(part.nodeIndex))[3]};
            const glm::vec3 end{(modelToWorld * target.nodeGlobalTransform(part.endNodeIndex))[3]};
            const glm::vec3 segment = end - start;
            if (glm::dot(segment, segment) > 1e-10F) {
                const glm::vec3 from = q * glm::vec3{0, 1, 0};
                const glm::vec3 to = glm::normalize(segment);
                const float dot = glm::clamp(glm::dot(from, to), -1.0F, 1.0F);
                const glm::vec3 cross = glm::cross(from, to);
                const glm::quat correction = dot > -0.9999F
                    ? glm::normalize(glm::quat{1.0F + dot, cross.x, cross.y, cross.z})
                    : yRotationTo(to) * glm::conjugate(yRotationTo(from));
                q = glm::normalize(correction * q);
            }
        }
        if (m_targetRotations.empty()) {
            m_animatedPelvisOffset = glm::clamp(desired[3].y - part.bodySeed[3].y, -0.15F, 0.15F);
        }
        m_targetRotations.push_back(q);
    }
    m_rawHingeTargets.clear();
    const glm::vec3 pelvisTarget{(modelToWorld * target.nodeGlobalTransform(m_parts[0].nodeIndex)
        * glm::inverse(m_parts[0].boneWorldSeed) * m_parts[0].bodySeed)[3]};
    if (m_gaitClip != target.currentClip()) {
        const auto gait = target.measureGait(target.currentClip(), 1.0F);
        m_gaitMinHeights = {gait.leftMinHeight, gait.rightMinHeight};
        m_gaitClip = target.currentClip();
        for (auto& drive : m_footDrives) {
            drive.planted = false;
            drive.swingTime = 1.0F;
        }
    }
    for (size_t foot = 0; foot < 2; ++foot) {
        const Part& part = m_parts[foot == 0 ? 5 : 8];
        const glm::vec3 start{(modelToWorld * target.nodeGlobalTransform(part.nodeIndex))[3]};
        const glm::vec3 center = start - m_targetRotations[foot == 0 ? 5 : 8]
            * glm::vec3{part.invBodySeed * glm::vec4{part.startJoint, 1.0F}};
        auto& drive = m_footDrives[foot];
        // Stance is a phase of the authored gait, independent of the pelvis
        // support height. Otherwise lowering the pelvis can glue both feet,
        // and a clip with a different root height never plants either one.
        const float ankleHeight = target.nodeGlobalTransform(part.nodeIndex)[3].y;
        drive.lift = glm::max(0.0F, (ankleHeight - m_gaitMinHeights[foot])
            * glm::length(glm::vec3{modelToWorld[1]}));
        const float dt = target.previousDeltaSeconds();
        const auto previous = target.previousGlobals();
        // Use the same ankle trajectory for both lift and gait phase. The
        // fitted shoe center can rise while the ankle descends due to pitch.
        drive.liftVelocity = !previous.empty() && dt > 0.0F
            ? (modelToWorld * (target.nodeGlobalTransform(part.nodeIndex)[3]
                - previous[static_cast<size_t>(part.nodeIndex)][3])).y / dt : 0.0F;
        drive.animationVelocity = drive.sampled && dt > 0.0F
            ? (center - drive.previousCenter) / dt : glm::vec3{0.0F};
        drive.previousCenter = center;
        drive.targetOffset = center - pelvisTarget;
        drive.sampled = true;
    }
    setJointMotorTargets(m_targetRotations);
}

void Ragdoll::setJointMotorTargets(const std::vector<glm::quat>& rotations)
{
    m_rawHingeTargets.clear();
    for (size_t i = 0; i < m_joints.size(); ++i) {
        const auto [parent, child] = m_jointParts[i];
        const auto qa = rotations[static_cast<size_t>(parent)];
        const auto qb = rotations[static_cast<size_t>(child)];
        JPH::Quat a(qa.x, qa.y, qa.z, qa.w);
        const JPH::Quat b(qb.x, qb.y, qb.z, qb.w);
        if ((child == 5 || child == 8) && m_standingAssist && m_supported
            && m_footDrives[child == 5 ? 0 : 1].planted) {
            // Hold the sole in world space even while the shin is still
            // converging to its IK target. Using the target shin here rolls
            // the planted foot by the shin's tracking error.
            a = m_world.world()->GetBodyInterface().GetRotation(m_parts[static_cast<size_t>(parent)].body);
        }
        auto* joint = m_joints[i].GetPtr();
        const auto tuneStance = [&](JPH::MotorSettings& settings) {
            if (child < 3 || child > 8) return;
            const bool stance = m_standingAssist && m_supported && m_footDrives[child <= 5 ? 0 : 1].planted;
            const float scale = stance ? (child == 5 || child == 8 ? 3.0F : 1.0F) : 2.0F;
            settings.mSpringSettings.mFrequency = glm::min(20.0F, m_motorSettings.frequency * scale);
            settings.mSpringSettings.mDamping = m_motorSettings.damping;
        };
        if (joint->GetSubType() == JPH::EConstraintSubType::Hinge) {
            auto* hinge = static_cast<JPH::HingeConstraint*>(joint);
            tuneStance(hinge->GetMotorSettings());
            const auto axis = a * hinge->GetLocalSpaceHingeAxis1();
            const auto n1 = a * hinge->GetLocalSpaceNormalAxis1();
            const auto n2 = b * hinge->GetLocalSpaceNormalAxis2();
            const float angle = std::atan2(axis.Dot(n1.Cross(n2)), n1.Dot(n2));
            m_rawHingeTargets.push_back(angle);
            hinge->SetTargetAngle(angle);
        } else {
            auto* ball = static_cast<JPH::SwingTwistConstraint*>(joint);
            tuneStance(ball->GetSwingMotorSettings());
            tuneStance(ball->GetTwistMotorSettings());
            const auto relative = a.Conjugated() * b;
            ball->SetTargetOrientationBS(relative);
            if (child == 5 || child == 8) {
                const auto requested = ball->GetConstraintToBody1().Conjugated() * relative * ball->GetConstraintToBody2();
                m_ankleTargetClamps[child == 5 ? 0 : 1] = 2.0F * std::acos(glm::clamp(
                    std::abs(requested.Dot(ball->GetTargetOrientationCS())), 0.0F, 1.0F));
            }
        }
    }
}

void Ragdoll::fitLegToFoot(size_t foot, const glm::vec3& center, const glm::quat& footRotation, float pelvisHeight,
    std::vector<glm::quat>& rotations)
{
    const size_t thigh = foot == 0 ? 3 : 6;
    const size_t shin = thigh + 1;
    const size_t sole = thigh + 2;
    auto& bodies = m_world.world()->GetBodyInterface();
    const auto pelvis = bodies.GetWorldTransform(m_parts[0].body);
    glm::vec3 hip{(toGlm(pelvis) * m_parts[0].invBodySeed
        * glm::vec4{m_parts[thigh].startJoint, 1.0F})};
    // Solve from the supported height, otherwise IK accepts a sagging pelvis
    // by bending the knees further and removes the legs' load-bearing action.
    hip.y += pelvisHeight - static_cast<float>(pelvis.GetTranslation().GetY());
    const glm::vec3 ankle = center + footRotation * glm::vec3{m_parts[sole].invBodySeed
        * glm::vec4{m_parts[sole].startJoint, 1.0F}};
    const float upper = glm::length(m_parts[shin].startJoint - m_parts[thigh].startJoint);
    const float lower = glm::length(m_parts[sole].startJoint - m_parts[shin].startJoint);
    const glm::vec3 offset = ankle - hip;
    const float reach = glm::length(offset);
    if (reach < 1e-5F || upper < 1e-5F || lower < 1e-5F) return;
    const glm::vec3 direction = offset / reach;
    const float distance = glm::clamp(reach, std::abs(upper - lower) + 1e-4F, upper + lower - 1e-4F);
    const float along = (upper * upper + distance * distance - lower * lower) / (2.0F * distance);
    const auto seedPelvis = Animator::decomposeTrs(m_parts[0].bodySeed).rotation;
    const glm::vec3 right = m_targetRotations[0] * glm::conjugate(seedPelvis) * m_characterRight;
    const glm::vec3 pole = orthogonalized(glm::cross(right, direction), direction);
    const glm::vec3 knee = hip + direction * along
        + pole * std::sqrt(glm::max(0.0F, upper * upper - along * along));
    const auto aim = [](const glm::quat& rotation, const glm::vec3& segment) {
        const glm::vec3 from = rotation * glm::vec3{0, 1, 0};
        const glm::vec3 to = glm::normalize(segment);
        const float dot = glm::clamp(glm::dot(from, to), -1.0F, 1.0F);
        return dot > -0.9999F
            ? glm::normalize(glm::quat{1.0F + dot, glm::cross(from, to)} * rotation)
            : yRotationTo(to);
    };
    rotations[thigh] = aim(rotations[thigh], knee - hip);
    rotations[shin] = aim(rotations[shin], hip + direction * distance - knee);
    // Both knee frames must share the same hinge axis. A short-arc aim alone
    // also changes twist, which leaves the hinge fighting the IK target.
    const auto* hinge = m_hinges[foot];
    const auto alignHinge = [&](glm::quat rotation, JPH::Vec3Arg localAxis) {
        const glm::vec3 segment = rotation * glm::vec3{0, 1, 0};
        const auto a = rotation * glm::vec3{localAxis.GetX(), localAxis.GetY(), localAxis.GetZ()};
        const glm::vec3 from = orthogonalized(a, segment);
        const glm::vec3 to = orthogonalized(-right, segment);
        const float angle = std::atan2(glm::dot(segment, glm::cross(from, to)), glm::dot(from, to));
        return glm::normalize(glm::angleAxis(angle, segment) * rotation);
    };
    rotations[thigh] = alignHinge(rotations[thigh], hinge->GetLocalSpaceHingeAxis1());
    rotations[shin] = alignHinge(rotations[shin], hinge->GetLocalSpaceHingeAxis2());
    rotations[sole] = footRotation;
    const auto q = pelvis.GetQuaternion();
    rotations[0] = {q.GetW(), q.GetX(), q.GetY(), q.GetZ()};
}

void Ragdoll::setStandingGuide(PlayerController* guide)
{
    m_standingGuide = guide;
    m_guideOrigin = guide != nullptr ? guide->position() : glm::vec3{0.0F};
    m_guidePrevious = m_guideOrigin;
}

std::array<bool, 2> Ragdoll::footGroundContacts() const
{
    std::array<bool, 2> result{};
    if (!m_valid) return result;
    for (size_t foot = 0; foot < result.size(); ++foot) {
        result[foot] = !m_footGroundBodies[foot].IsInvalid()
            && m_world.world()->WereBodiesInContact(m_parts[foot == 0 ? 5 : 8].body, m_footGroundBodies[foot]);
    }
    return result;
}

// External bounded assistance, evaluated once per fixed physics substep.
void Ragdoll::stepStandingAssist()
{
    m_supported = false;
    m_footClearances.fill(std::numeric_limits<float>::infinity());
    m_footGroundBodies.fill(JPH::BodyID{});
    if (!m_valid || !m_motorsEnabled || !m_standingAssist) {
        return;
    }
    auto& bodies = m_world.world()->GetBodyInterface();
    const auto position = bodies.GetPosition(m_parts[0].body);
    glm::vec3 target{m_parts[0].bodySeed[3]};
    target.y += m_animatedPelvisOffset;
    glm::vec3 guideVelocity{0.0F};
    if (m_standingGuide != nullptr) {
        target += m_standingGuide->position() - m_guideOrigin;
        guideVelocity = (m_standingGuide->position() - m_guidePrevious) / PhysicsWorld::fixedStepTime();
        m_guidePrevious = m_standingGuide->position();
        const float speed = glm::length(guideVelocity);
        if (speed > 8.0F) guideVelocity *= 8.0F / speed;
    }
    const glm::vec3 current{position.GetX(), position.GetY(), position.GetZ()};
    const glm::vec3 deviation = current - target;
    // Walking needs room for the acceleration transient; vertical collapse
    // still disables support instead of pulling a fallen body upright.
    if (std::abs(deviation.y) > 0.65F
        || glm::length(glm::vec2{deviation.x, deviation.z}) > (m_standingGuide ? 1.5F : 0.65F)) {
        return;
    }
    class FloorFilter final : public JPH::ObjectLayerFilter {
    public:
        bool ShouldCollide(JPH::ObjectLayer layer) const override {
            return layer == PhysicsLayers::NonMoving || layer == PhysicsLayers::Moving;
        }
    } filter;
    JPH::RayCastResult hit;
    const JPH::RRayCast ray(position, JPH::Vec3(0, -1.8F, 0));
    if (!m_world.world()->GetNarrowPhaseQuery().CastRay(ray, hit, {}, filter)) {
        return;
    }
    // Capsule soles, rather than the skin mesh anchor, determine how far
    // the support target must descend for a real stance contact.
    for (size_t foot = 0; foot < 2; ++foot) {
        const Part& part = m_parts[foot == 0 ? 5 : 8];
        const auto center = bodies.GetPosition(part.body);
        const auto q = bodies.GetRotation(part.body);
        const float bottom = static_cast<float>(center.GetY())
            - partHalfExtents(part, glm::quat{q.GetW(), q.GetX(), q.GetY(), q.GetZ()}).y;
        JPH::RayCastResult floor;
        const JPH::RRayCast footRay(center + JPH::RVec3(0, 0.25F, 0), JPH::Vec3(0, -1.0F, 0));
        if (m_world.world()->GetNarrowPhaseQuery().CastRay(footRay, floor, {}, filter)) {
            m_footGroundBodies[foot] = floor.mBodyID;
            const float floorY = static_cast<float>(footRay.GetPointOnRay(floor.mFraction).GetY());
            m_footClearances[foot] = bottom - floorY;
        }
    }
    const float stanceGap = std::min(m_footClearances[0], m_footClearances[1]);
    if (stanceGap < 0.5F) target.y -= glm::clamp(stanceGap, -0.08F, 0.18F);
    const auto rotation = bodies.GetRotation(m_parts[0].body);
    const auto seed = Animator::decomposeTrs(m_parts[0].bodySeed).rotation;
    const JPH::Quat desired(seed.x, seed.y, seed.z, seed.w);
    if ((rotation * JPH::Vec3::sAxisY()).Dot(desired * JPH::Vec3::sAxisY()) < 0.5F) {
        return;
    }
    m_supported = true;
    const auto bounded = [](JPH::Vec3 v, float limit) {
        return v.LengthSq() > limit * limit ? v.Normalized() * limit : v;
    };
    float mass = 0;
    for (const auto& part : m_parts) mass += part.mass;
    const auto velocity = bodies.GetLinearVelocity(m_parts[0].body);
    // Leave substantial weight on the stance legs instead of suspending the
    // whole character from its pelvis. Motors and planted feet carry the rest.
    // Track animated pelvis height more closely without stiffening horizontal
    // locomotion or unloading the feet through additional gravity compensation.
    const auto force = toJolt(target-current) * JPH::Vec3(2200.0F, 4400.0F, 2200.0F)
        - (velocity - toJolt(guideVelocity)) * JPH::Vec3(400.0F, 560.0F, 400.0F)
        - m_world.world()->GetGravity() * (mass * 0.55F);
    bodies.AddForce(m_parts[0].body, bounded(force, 2400.0F));
    if (m_motorSettings.maxTorque > 0.0F && m_targetRotations.size() == m_parts.size()) {
        auto rotations = m_targetRotations;
        for (size_t foot = 0; foot < 2; ++foot) {
            auto& drive = m_footDrives[foot];
            if (!drive.sampled || !std::isfinite(m_footClearances[foot])) {
                drive.planted = false;
                continue;
            }
            const size_t index = foot == 0 ? 5 : 8;
            const Part& part = m_parts[index];
            const auto footPosition = bodies.GetPosition(part.body);
            const glm::vec3 center{footPosition.GetX(), footPosition.GetY(), footPosition.GetZ()};
            const auto footQ = bodies.GetRotation(part.body);
            const float extent = partHalfExtents(part,
                glm::quat{footQ.GetW(), footQ.GetX(), footQ.GetY(), footQ.GetZ()}).y;
            const float floorY = center.y - extent - m_footClearances[foot];
            glm::vec3 desiredFoot = target + drive.targetOffset;
            // Keep the sole level near touchdown and takeoff. Pitching the
            // extended heel before the foot has lifted creates a second contact.
            const auto forward = orthogonalized(m_targetRotations[index] * glm::vec3{0, 1, 0}, glm::vec3{0, 1, 0});
            const auto right = glm::cross(glm::vec3{0, 1, 0}, forward);
            const auto level = glm::quat_cast(glm::mat3{right, forward, glm::cross(right, forward)});
            const auto swingRotation = glm::slerp(level, m_targetRotations[index],
                glm::smoothstep(0.04F, 0.10F, drive.lift));
            float targetExtent = partHalfExtents(part, swingRotation).y;
            const float desiredGap = drive.lift;
            desiredFoot.y = floorY + targetExtent + desiredGap;
            if (drive.planted && desiredGap > 0.015F && drive.liftVelocity > 0.025F) {
                drive.planted = false;
                drive.swingTime = 0.0F;
            }
            // Actual touchdown ends the swing even if motor lag puts the
            // authored ankle above its clip minimum at that instant.
            if (!drive.planted && m_footClearances[foot] < 0.025F
                && drive.liftVelocity <= 0.05F) {
                drive.planted = true;
                drive.anchor = center;
                const auto q = bodies.GetRotation(part.body);
                drive.anchorRotation = {q.GetW(), q.GetX(), q.GetY(), q.GetZ()};
                const auto forward = orthogonalized(drive.anchorRotation * glm::vec3{0, 1, 0}, glm::vec3{0, 1, 0});
                const auto footRight = glm::cross(glm::vec3{0, 1, 0}, forward);
                drive.anchorRotation = glm::quat_cast(glm::mat3{footRight, forward, glm::cross(footRight, forward)});
            }
            glm::vec3 desiredVelocity = guideVelocity + drive.animationVelocity;
            if (drive.planted) {
                targetExtent = partHalfExtents(part, drive.anchorRotation).y;
                desiredFoot.y = floorY + targetExtent;
                desiredFoot.x = drive.anchor.x;
                desiredFoot.z = drive.anchor.z;
                desiredVelocity = glm::vec3{0.0F};
            } else {
                // Lift the entire sole clear before advancing it. A timer
                // alone drags the extended heel across the floor on backsteps.
                if (drive.swingTime > 0.0F || m_footClearances[foot] > 0.015F) {
                    drive.swingTime += PhysicsWorld::fixedStepTime();
                }
                const float takeoff = glm::smoothstep(0.0F, 0.14F, drive.swingTime)
                    * glm::smoothstep(0.015F, 0.05F, m_footClearances[foot]);
                desiredFoot.x = glm::mix(drive.anchor.x, desiredFoot.x, takeoff);
                desiredFoot.z = glm::mix(drive.anchor.z, desiredFoot.z, takeoff);
                desiredVelocity.x *= takeoff;
                desiredVelocity.z *= takeoff;
                desiredFoot.y += 0.04F * glm::smoothstep(0.0F, 0.035F, drive.lift);
            }
            desiredFoot.y = glm::max(desiredFoot.y, floorY + targetExtent + 0.002F);
            fitLegToFoot(foot, desiredFoot,
                drive.planted ? drive.anchorRotation : swingRotation, target.y, rotations);
            // Apply equal and opposite bounded forces: stance load still
            // reaches the ground through contacts, with no world attachment.
            const auto footForce = bounded(toJolt(desiredFoot - center) * 4000.0F
                - (bodies.GetLinearVelocity(part.body) - toJolt(desiredVelocity)) * 300.0F,
                glm::min(1200.0F, m_motorSettings.maxTorque * 7.5F));
            bodies.AddForce(part.body, footForce);
            bodies.AddForce(m_parts[0].body, -footForce);
        }
        setJointMotorTargets(rotations);
    }
    for (int i = 0; i < 2; ++i) {
        const auto& part = m_parts[static_cast<size_t>(i)];
        const auto q = bodies.GetRotation(part.body);
        const auto seedQ = m_targetRotations.size() == m_parts.size()
            ? m_targetRotations[static_cast<size_t>(i)] : Animator::decomposeTrs(part.bodySeed).rotation;
        auto error = JPH::Quat(seedQ.x, seedQ.y, seedQ.z, seedQ.w) * q.Conjugated();
        if (error.GetW() < 0) error = -error;
        const JPH::Vec3 vector(error.GetX(), error.GetY(), error.GetZ());
        bodies.AddTorque(part.body, bounded(vector * 500.0F
            - bodies.GetAngularVelocity(part.body) * 55.0F, 180.0F));
    }
}

void Ragdoll::addImpulse(int partIndex, const glm::vec3& impulse)
{
    if (!m_valid || partIndex < 0 || partIndex >= static_cast<int>(m_parts.size())
        || !std::isfinite(impulse.x) || !std::isfinite(impulse.y) || !std::isfinite(impulse.z)) {
        return;
    }
    m_world.world()->GetBodyInterface().AddImpulse(m_parts[static_cast<size_t>(partIndex)].body, toJolt(impulse));
}

void Ragdoll::update()
{
    if (!m_valid) {
        return;
    }

    // Spike guards: a hard landing feeds huge impulse spikes through the
    // joints, leaving limbs SPINNING far beyond any plausible body motion
    // (the "wrenched arms" look). The caps only engage on spikes — a normal
    // tumble lives far below them (falls reach ~11 m/s, body turns ~10 rad/s).
    constexpr float kMaxSpeed = 40.0F; // m/s
    constexpr float kMaxSpin = 20.0F;  // rad/s (~3 rev/s)
    for (Part& part : m_parts) {
        const auto linear = m_world.world()->GetBodyInterface().GetLinearVelocity(part.body);
        if (linear.LengthSq() > kMaxSpeed * kMaxSpeed) {
            m_world.world()->GetBodyInterface().SetLinearVelocity(part.body, linear.Normalized() * kMaxSpeed);
        }
        const auto angular = m_world.world()->GetBodyInterface().GetAngularVelocity(part.body);
        if (angular.LengthSq() > kMaxSpin * kMaxSpin) {
            m_world.world()->GetBodyInterface().SetAngularVelocity(part.body, angular.Normalized() * kMaxSpin);
        }
    }

    // 1) Body transforms -> driven node globals: the rigid delta between the
    // current and the seeded capsule transform, applied to the seeded bone
    // world global, mapped back into node space.
    for (Part& part : m_parts) {
        const auto bodyNow = m_world.world()->GetBodyInterface().GetWorldTransform(part.body);
        const glm::mat4 delta = toGlm(bodyNow) * part.invBodySeed;
        part.nodeCurrent = m_backRoot * (delta * part.boneWorldSeed);
    }

    // 2) Driven node locals = inverse(parent global) * own global; everything
    // else keeps the seed pose (fingers, neck, shoulders...). Then one
    // composePalette pass rebuilds the skinning matrices.
    std::vector<Animator::Trs> locals = m_seedLocals;
    for (Part& part : m_parts) {
        glm::mat4 parentGlobal{1.0F};
        if (part.parentIsPart) {
            parentGlobal = m_parts[static_cast<size_t>(part.parentPart)].nodeCurrent;
        } else if (part.drivenAncestor >= 0) {
            parentGlobal
                = m_parts[static_cast<size_t>(part.drivenAncestor)].nodeCurrent * part.parentRel;
        } else if (part.parentNode >= 0) {
            parentGlobal = m_snapshotGlobals[static_cast<size_t>(part.parentNode)];
        }
        locals[static_cast<size_t>(part.nodeIndex)]
            = Animator::decomposeTrs(glm::inverse(parentGlobal) * part.nodeCurrent);
    }
    m_animator.overridePose(locals);
}

glm::vec3 Ragdoll::hipsPosition() const
{
    if (m_parts.empty() || m_parts.front().body.IsInvalid()) {
        return glm::vec3{0.0F};
    }
    const auto origin = m_world.world()->GetBodyInterface().GetPosition(m_parts.front().body);
    return {origin.GetX(), origin.GetY(), origin.GetZ()};
}

float Ragdoll::maxJointStretch() const
{
    float worst = 0.0F;
    for (const JointProbe& probe : m_jointProbes) {
        // World gap between the two anchor points of one joint: 0.0 while
        // the joint holds exactly, growing when the solver lets the pair
        // drift apart (contacts fighting the constraint).
        const auto pivotA = m_world.world()->GetBodyInterface().GetWorldTransform(probe.bodyA) * probe.pivotInA;
        const auto pivotB = m_world.world()->GetBodyInterface().GetWorldTransform(probe.bodyB) * probe.pivotInB;
        worst = glm::max(worst, (pivotA - pivotB).Length());
    }
    return worst;
}

float Ragdoll::maxBodySpeed() const
{
    float worst = 0.0F;
    for (const Part& part : m_parts) {
        if (!part.body.IsInvalid()) {
            worst = glm::max(worst, m_world.world()->GetBodyInterface().GetLinearVelocity(part.body).Length());
        }
    }
    return worst;
}

glm::vec3 Ragdoll::partLinearVelocity(int partIndex) const
{
    if (partIndex < 0 || partIndex >= static_cast<int>(m_parts.size())
        || m_parts[static_cast<size_t>(partIndex)].body.IsInvalid()) {
        return glm::vec3{0.0F};
    }
    const auto velocity = m_world.world()->GetBodyInterface().GetLinearVelocity(m_parts[static_cast<size_t>(partIndex)].body);
    return {velocity.GetX(), velocity.GetY(), velocity.GetZ()};
}

glm::vec3 Ragdoll::partAngularVelocity(int partIndex) const
{
    if (partIndex < 0 || partIndex >= static_cast<int>(m_parts.size())
        || m_parts[static_cast<size_t>(partIndex)].body.IsInvalid()) {
        return glm::vec3{0.0F};
    }
    const auto velocity = m_world.world()->GetBodyInterface().GetAngularVelocity(m_parts[static_cast<size_t>(partIndex)].body);
    return {velocity.GetX(), velocity.GetY(), velocity.GetZ()};
}

std::vector<float> Ragdoll::hingeAngles()
{
    std::vector<float> angles;
    angles.reserve(m_hinges.size());
    for (JPH::HingeConstraint* hinge : m_hinges) {
        angles.push_back(static_cast<float>(hinge->GetCurrentAngle()));
    }
    return angles;
}

std::vector<float> Ragdoll::hingeTargetAngles() const
{
    std::vector<float> result;
    for (auto* hinge : m_hinges) result.push_back(hinge->GetTargetAngle());
    return result;
}

} // namespace engine
