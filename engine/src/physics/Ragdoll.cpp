#include "engine/physics/Ragdoll.hpp"

#include <array>
#include <cmath>
#include <atomic>
#include <stdexcept>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLockMulti.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/core/Log.hpp"
#include "engine/physics/PhysicsWorld.hpp"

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
        Log::info("ragdoll built: {} bodies, {} joints ({} ball, {} hinge), self-collision: {}",
            m_parts.size(), m_joints.size(), m_joints.size() - m_hinges.size(), m_hinges.size(),
            m_selfCollide ? "on" : "off");
    } catch (...) {
        // A failed constructor has no destructor: detach already registered objects here.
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

    part.shape = new JPH::CapsuleShape(0.5F * cylinder, part.radius);
    const glm::quat axisRotation = yRotationTo(part.dirSeed);
    const glm::vec3 center = 0.5F * (part.startJoint + endJoint);
    part.bodySeed = glm::translate(glm::mat4{1.0F}, center) * glm::mat4_cast(axisRotation);
    part.invBodySeed = glm::inverse(part.bodySeed);
    JPH::BodyCreationSettings settings(part.shape.GetPtr(), toPosition(center),
        JPH::Quat{axisRotation.x, axisRotation.y, axisRotation.z, axisRotation.w},
        JPH::EMotionType::Dynamic, PhysicsLayers::Ragdoll);
    settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    settings.mMassPropertiesOverride.mMass = part.mass;
    settings.mLinearDamping = 0.05F;
    settings.mAngularDamping = 0.85F;
    settings.mFriction = 0.8F;
    settings.mRestitution = 0.05F;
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
        snapshot.radius = part.shape->GetRadius();
        snapshot.halfCylinder = part.shape->GetHalfHeightOfCylinder();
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
        {4, 5, Kind::Ball, 0.45F, 0.45F, 0.25F, 0.0F, 0.0F},    // left ankle
        {0, 6, Kind::Ball, 0.90F, 0.90F, 0.35F, 0.0F, 0.0F},    // right hip
        {6, 7, Kind::Hinge, 0.0F, 0.0F, 0.0F, -0.10F, 2.40F},   // right knee
        {7, 8, Kind::Ball, 0.45F, 0.45F, 0.25F, 0.0F, 0.0F},    // right ankle
        {1, 9, Kind::Ball, 0.90F, 0.90F, 0.35F, 0.0F, 0.0F},    // left shoulder
        {9, 10, Kind::Hinge, 0.0F, 0.0F, 0.0F, -2.50F, 0.10F}, // left elbow
        {10, 11, Kind::Ball, 0.50F, 0.50F, 0.25F, 0.0F, 0.0F},  // left wrist
        {1, 12, Kind::Ball, 0.90F, 0.90F, 0.35F, 0.0F, 0.0F},   // right shoulder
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
    }
    if (!m_selfCollide) {
        for (JPH::uint32 i = 0; i < static_cast<JPH::uint32>(m_parts.size()); ++i) {
            for (JPH::uint32 j = i + 1; j < static_cast<JPH::uint32>(m_parts.size()); ++j) {
                m_collisionFilter->DisableCollision(i, j);
            }
        }
    }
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

} // namespace engine
