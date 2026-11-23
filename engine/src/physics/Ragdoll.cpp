#include "engine/physics/Ragdoll.hpp"

#include <array>
#include <cmath>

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

// btMatrix3x3 stores rows, glm stores columns.
glm::mat4 toGlm(const btTransform& t)
{
    const btMatrix3x3& basis = t.getBasis();
    const btVector3& origin = t.getOrigin();
    glm::mat4 m{1.0F};
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 3; ++row) {
            m[column][row] = basis[row][column];
        }
    }
    m[3] = glm::vec4{origin.x(), origin.y(), origin.z(), 1.0F};
    return m;
}

btVector3 toBt(const glm::vec3& v)
{
    return btVector3{v.x, v.y, v.z};
}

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

// World-space frame whose X axis = `dir`. btConeTwistConstraint twists around
// its frame's X and swings around the perpendicular axes, so with X aligned
// to the bone direction the limits mean: swing = bend away from the bone,
// twist = roll around the bone — for ANY animated pose. The frame is then
// pulled into each body's local space, which keeps the seed pose exactly on
// zero deviation.
btTransform worldTwistFrame(const glm::vec3& dir, const glm::vec3& pivot)
{
    const glm::vec3& x = dir;
    glm::vec3 helper{0.0F, 1.0F, 0.0F};
    if (std::abs(glm::dot(x, helper)) > 0.95F) {
        helper = {0.0F, 0.0F, 1.0F};
    }
    const glm::vec3 y = glm::normalize(glm::cross(helper, x));
    const glm::vec3 z = glm::normalize(glm::cross(x, y));
    btTransform frame;
    frame.setBasis(btMatrix3x3{
        x.x, y.x, z.x, // row 0 = X components of the three basis columns
        x.y, y.y, z.y, //
        x.z, y.z, z.z});
    frame.setOrigin(toBt(pivot));
    return frame;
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

// World-space hinge frame at `pivot`: Z = hinge axis (btHingeConstraint
// rotates around its frame's Z), X = `refDir` orthogonalized in-plane as the
// angle reference. Both bodies receive this SAME world frame, so the seed
// pose sits at exactly 0 rad and setLimit() ranges are seed-relative.
btTransform worldHingeFrame(const glm::vec3& pivot, const glm::vec3& axis,
    const glm::vec3& refDir)
{
    const glm::vec3 z = glm::normalize(axis);
    const glm::vec3 x = orthogonalized(refDir, z);
    const glm::vec3 y = glm::normalize(glm::cross(z, x));
    btTransform frame;
    frame.setBasis(btMatrix3x3{
        x.x, y.x, z.x, // row 0 = X components of the three basis columns
        x.y, y.y, z.y, //
        x.z, y.z, z.z});
    frame.setOrigin(toBt(pivot));
    return frame;
}

} // namespace

Ragdoll::Ragdoll(PhysicsWorld& world, Animator& animator, const glm::mat4& modelToWorld,
    bool enableSelfCollision, const glm::vec3& inheritedVelocity)
    : m_world(world)
    , m_animator(animator)
    , m_selfCollide(enableSelfCollision)
    , m_inheritedVelocity(inheritedVelocity)
{
    // Seed pose: everything the ragdoll does not drive stays on this
    // snapshot (neck, shoulders, fingers...), and the node globals resolve
    // the bone joints the bodies are seeded from.
    m_seedLocals = animator.snapshotPose();
    m_snapshotGlobals.resize(static_cast<size_t>(animator.nodeCount()));
    for (size_t i = 0; i < m_snapshotGlobals.size(); ++i) {
        m_snapshotGlobals[i] = animator.nodeGlobalTransform(static_cast<int>(i));
    }
    m_backRoot = glm::scale(glm::mat4{1.0F}, glm::vec3{0.01F}) * glm::inverse(modelToWorld);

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
}

// Seed-time momentum handover. Base: the rigid `inheritedVelocity` — the
// player capsule's walking/jumping inertia, stamped on every body. On top,
// every part receives the velocity its bones were carrying in the ANIMATION:
// the animator's last two sampled poses are finite-differenced per bone
// joint, so the motion the avatar was visibly doing at activation (a waving
// arm, a mid-stride leg) continues into the ragdoll instead of snapping to
// one uniform glide. Node-space deltas map to world m/s through
// mat3(modelToWorld * S(100)) — the exact linear map that placed the seed
// joints.
void Ragdoll::seedMomentum(const glm::mat4& modelToWorld)
{
    std::vector<glm::vec3> linear(m_parts.size(), m_inheritedVelocity);
    std::vector<glm::vec3> angular(m_parts.size(), glm::vec3{0.0F});

    const std::span<const glm::mat4> previousGlobals = m_animator.previousGlobals();
    const float poseDelta = m_animator.previousDeltaSeconds();
    if (!previousGlobals.empty() && previousGlobals.size() == m_snapshotGlobals.size()
        && poseDelta > 1e-5F) {
        static const glm::mat4 toCentimeters = glm::scale(glm::mat4{1.0F}, glm::vec3{100.0F});
        const glm::mat3 nodeToWorld = glm::mat3(modelToWorld * toCentimeters);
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
        m_parts[i].body->setLinearVelocity(toBt(linear[i]));
        m_parts[i].body->setAngularVelocity(toBt(angular[i]));
    }
    Log::info("ragdoll inherited velocity: {:.2f}, {:.2f}, {:.2f}",
        m_inheritedVelocity.x, m_inheritedVelocity.y, m_inheritedVelocity.z);
}

Ragdoll::~Ragdoll()
{
    // Mirror of Bullet's ragdoll teardown order: constraints first, then
    // bodies, then motion states/shapes (dropped with m_parts).
    for (const auto& joint : m_joints) {
        if (joint != nullptr) {
            m_world.world()->removeConstraint(joint.get());
        }
    }
    m_joints.clear();
    for (Part& part : m_parts) {
        if (part.body != nullptr) {
            m_world.world()->removeRigidBody(part.body.get());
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

    // S(100): assimp wraps the node tree in a 0.01 root scale (see
    // Animator::composePalette) — bone globals must land in the rig's
    // centimeter space before modelToWorld, the matrix drawSkinned uses.
    static const glm::mat4 toCentimeters = glm::scale(glm::mat4{1.0F}, glm::vec3{100.0F});
    part.boneWorldSeed
        = modelToWorld * toCentimeters * m_animator.nodeGlobalTransform(part.nodeIndex);
    part.startJoint = glm::vec3{part.boneWorldSeed[3]}; // a bone's origin IS its joint

    // Segment end = the child joint; defines the capsule's extent.
    glm::vec3 endJoint = part.startJoint;
    if (part.endNodeIndex >= 0) {
        const glm::mat4 endWorld
            = modelToWorld * toCentimeters * m_animator.nodeGlobalTransform(part.endNodeIndex);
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

    part.shape = std::make_unique<btCapsuleShape>(btScalar(part.radius), btScalar(cylinder));
    part.bodySeed.setIdentity();
    const glm::quat axisRotation = yRotationTo(part.dirSeed);
    part.bodySeed.setRotation(btQuaternion(axisRotation.x, axisRotation.y, axisRotation.z, axisRotation.w));
    part.bodySeed.setOrigin(toBt(0.5F * (part.startJoint + endJoint)));
    part.invBodySeed = glm::inverse(toGlm(part.bodySeed));

    btVector3 localInertia(0.0F, 0.0F, 0.0F);
    part.shape->calculateLocalInertia(btScalar(part.mass), localInertia);
    part.motionState = std::make_unique<btDefaultMotionState>(part.bodySeed);
    btRigidBody::btRigidBodyConstructionInfo info(
        btScalar(part.mass), part.motionState.get(), part.shape.get(), localInertia);
    part.body = std::make_unique<btRigidBody>(info);

    // Damping keeps capsules from rolling forever. The sleep thresholds are
    // the default-ish Bullet values (0.3, NOT 0.1): in Bullet a body sleeps
    // when |v|^2 < threshold^2, so a threshold BELOW the default makes it
    // HARDER to fall asleep — a slightly jittering pile would then never
    // settle. 0.3 lets the pile sleep while still requiring it to actually
    // come to rest.
    part.body->setDamping(btScalar(0.05F), btScalar(0.85F));
    part.body->setSleepingThresholds(btScalar(0.3F), btScalar(0.3F));
    part.body->setFriction(btScalar(0.8F));
    part.body->setRestitution(btScalar(0.05F));
    // CCD for thin fast limbs vs. the heightfield's large flat triangles.
    // TEMPORARILY DISABLED while chasing jitter: on tiny parts (hands, feet)
    // the swept sphere is 1.5–2 cm, CCD fires on micro-motion and can feed
    // the oscillation. Re-enable once the ragdoll settles cleanly.
    // part.body->setCcdMotionThreshold(btScalar(0.2F));
    // part.body->setCcdSweptSphereRadius(btScalar(part.radius * 0.5F));

    // DebrisFilter group keeps the ragdoll OFF the player capsule's ghost
    // (CharacterFilter): the bodies are seeded exactly on that capsule, and
    // any ghost pair would shove them away on the first step. Terrain
    // (StaticFilter), spawned props (DefaultFilter) and other ragdoll parts
    // still collide; linked pairs are excluded per joint below (unless
    // self-collision was requested).
    m_world.world()->addRigidBody(part.body.get(),
        btBroadphaseProxy::DebrisFilter,
        btBroadphaseProxy::DefaultFilter | btBroadphaseProxy::StaticFilter
            | btBroadphaseProxy::DebrisFilter);
    return true;
}

// Live capsule geometry for debug rendering: read straight from the bodies
// and shapes, so the visualization can never drift from the simulation.
std::vector<Ragdoll::ColliderSnapshot> Ragdoll::colliderSnapshots() const
{
    std::vector<ColliderSnapshot> result;
    result.reserve(m_parts.size());
    for (const Part& part : m_parts) {
        const btTransform& transform = part.body->getWorldTransform();
        const btQuaternion rotation = transform.getRotation();
        const btVector3& origin = transform.getOrigin();
        ColliderSnapshot snapshot;
        snapshot.center = glm::vec3{origin.x(), origin.y(), origin.z()};
        snapshot.rotation = glm::quat{rotation.w(), rotation.x(), rotation.y(), rotation.z()};
        snapshot.radius = part.shape->getRadius();
        snapshot.halfCylinder = part.shape->getHalfHeight();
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
    // Human-like joint anatomy; every limit is a deviation from the seed pose
    // (0 rad = exactly the pose at activation):
    // - waist/neck: tight cones — the spine barely folds or twists, the head
    //   nods and turns but never spins;
    // - shoulders/hips: generous cones, small roll;
    // - wrists/ankles: small cones;
    // - knees/elbows: HINGES around the body's medio-lateral axis (the
    //   shoulder line) — the shin only folds heel-to-butt, the forearm only
    //   folds hand-to-shoulder; no hyperextension, no backwards bending, no
    //   forearm spin.
    // Hinge angle sign — verified against the vendored Bullet source AND
    // pinned by testRagdoll's hinge-sign audit, which measures the rig
    // handedness from the seed skeleton (keep the two in sync):
    // btHingeConstraint::getHingeAngle() = m_referenceSign * atan2(...), with
    // m_referenceSign = +1 for useReferenceFrameA=false, so a POSITIVE angle
    // = the child frame rotating LEFT-handed around the frame's Z. Our frames
    // put Z along the shoulder line and X down the parent bone (down for a
    // hanging limb). For THIS rig the audit measures:
    //   knee flexion  (heel to butt)     -> getHingeAngle POSITIVE;
    //   elbow flexion (hand to shoulder) -> getHingeAngle NEGATIVE.
    // (The audit's rig-handedness log shows why a textbook "axis = the
    // character's right" derivation does not apply verbatim to this DAE: its
    // Left/Right bone layout is mirrored versus anatomy.)
    // Do NOT "fix" these to look symmetric: swapping them hyperextends the
    // elbow ~143° backwards (hands end up behind the back — the "broken arm"
    // look) and lets the knee bend forwards instead of folding.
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

        // The joint pivots at the child part's start joint (its bone origin).
        const btVector3 pivot = toBt(child.startJoint);
        std::unique_ptr<btTypedConstraint> joint;
        if (spec.kind == Kind::Ball) {
            // Cone around the CHILD's bone direction: both frames map to the
            // same world frame at seed, so the seed sits at exactly zero
            // swing/twist. (Frames on parent.dir/child.dir separately would
            // put the seed pose itself far outside the cone whenever the
            // bones are not collinear — hips, shoulders, ankles.)
            const btTransform frameA
                = parent.bodySeed.inverse() * worldTwistFrame(child.dirSeed, child.startJoint);
            const btTransform frameB
                = child.bodySeed.inverse() * worldTwistFrame(child.dirSeed, child.startJoint);
            auto ball = std::make_unique<btConeTwistConstraint>(
                *parent.body, *child.body, frameA, frameB);
            ball->setLimit(btScalar(spec.swing1), btScalar(spec.swing2), btScalar(spec.twist));
            joint = std::move(ball);
        } else {
            // Hinge around the body's medio-lateral axis, orthogonalized
            // against the parent's bone direction; the shared world frame
            // puts the seed pose at exactly 0 rad. Sign convention: see the
            // big comment above kSpecs. Knee: [-0.10, +2.40] — 2.40 rad of
            // flexion (shin folds heel-to-butt) on the HIGH side, 0.10 rad
            // of straightening margin past the seed. Elbow: [-2.50, +0.10]
            // — 2.50 rad of flexion (forearm folds hand-to-shoulder) on the
            // LOW side, because elbow flexion measures NEGATIVE on this rig.
            // Both windows must CONTAIN the seed's 0 angle: an angle outside
            // [low, high] makes btAngularLimit::test() (it normalizes the
            // deviation from the window center modulo 2π) treat the untouched
            // rest pose itself as a violated limit, and the solver wrestles
            // the joint from the very first step.
            const glm::vec3 axis = orthogonalized(m_characterRight, parent.dirSeed);
            const btTransform frameA
                = parent.bodySeed.inverse() * worldHingeFrame(child.startJoint, axis, parent.dirSeed);
            const btTransform frameB
                = child.bodySeed.inverse() * worldHingeFrame(child.startJoint, axis, parent.dirSeed);
            auto hinge
                = std::make_unique<btHingeConstraint>(*parent.body, *child.body, frameA, frameB);
            hinge->setLimit(btScalar(spec.low), btScalar(spec.high));
            m_hinges.push_back(hinge.get());
            joint = std::move(hinge);
        }

        // The 14 joints get their own solver budget: at the world's default
        // 10 iterations a violent landing (walking inertia) drives impulse
        // spikes through the cone/hinge limits faster than they can correct,
        // and limbs whip past their stops — the "wrenched arms" artifact.
        // The extra iterations only cost time inside these constraints.
        joint->setOverrideNumSolverIterations(20);

        // Diagnostics: both anchor points (co-located while the joint holds).
        m_jointProbes.push_back({parent.body.get(), child.body.get(),
            parent.bodySeed.inverse()(pivot), child.bodySeed.inverse()(pivot)});
        // Adjacent capsules overlap at the joints by design; contacts there
        // fight the constraints (plank-like bracing during the fall +
        // persistent convulsive jitter), so they are ALWAYS excluded from
        // collision, in both modes. m_selfCollide only decides whether the
        // NON-adjacent parts collide (hands resting on the chest, crossed
        // legs) — see below.
        m_world.world()->addConstraint(joint.get(), true);
        m_joints.push_back(std::move(joint));
    }

    if (!m_selfCollide) {
        // Smooth mode: no ragdoll-internal contacts at all. Every pair the
        // constraint refs did not already cover (all non-adjacent parts)
        // goes into the same ignore list. Limbs pass through each other,
        // but no contact ever fights a joint.
        // setIgnoreCollisionCheck asserts on duplicates, which is why the
        // adjacent pairs (already registered above) are skipped here.
        constexpr size_t kPartCount = kSpecs.size() + 1; // + the pelvis root
        static_assert(kPartCount == 15, "adjacency matrix assumes 15 parts");
        bool adjacent[kPartCount][kPartCount]{};
        for (const JointSpec& spec : kSpecs) {
            adjacent[spec.parent][spec.child] = true;
            adjacent[spec.child][spec.parent] = true;
        }
        for (size_t i = 0; i < m_parts.size(); ++i) {
            for (size_t j = i + 1; j < m_parts.size(); ++j) {
                if (!adjacent[i][j]) {
                    m_parts[i].body->setIgnoreCollisionCheck(m_parts[j].body.get(), true);
                }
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
        const btVector3 linear = part.body->getLinearVelocity();
        if (linear.length2() > kMaxSpeed * kMaxSpeed) {
            part.body->setLinearVelocity(linear.normalized() * kMaxSpeed);
        }
        const btVector3 angular = part.body->getAngularVelocity();
        if (angular.length2() > kMaxSpin * kMaxSpin) {
            part.body->setAngularVelocity(angular.normalized() * kMaxSpin);
        }
    }

    // 1) Body transforms -> driven node globals: the rigid delta between the
    // current and the seeded capsule transform, applied to the seeded bone
    // world global, mapped back into the node space composePalette works in.
    for (Part& part : m_parts) {
        btTransform bodyNow;
        part.body->getMotionState()->getWorldTransform(bodyNow);
        const glm::mat4 delta = toGlm(bodyNow) * part.invBodySeed;
        part.g_mCurrent = m_backRoot * (delta * part.boneWorldSeed);
    }

    // 2) Driven node locals = inverse(parent global) * own global; everything
    // else keeps the seed pose (fingers, neck, shoulders...). Then one
    // composePalette pass rebuilds the skinning matrices.
    std::vector<Animator::Trs> locals = m_seedLocals;
    for (Part& part : m_parts) {
        glm::mat4 parentGlobal{1.0F};
        if (part.parentIsPart) {
            parentGlobal = m_parts[static_cast<size_t>(part.parentPart)].g_mCurrent;
        } else if (part.drivenAncestor >= 0) {
            parentGlobal
                = m_parts[static_cast<size_t>(part.drivenAncestor)].g_mCurrent * part.parentRel;
        } else if (part.parentNode >= 0) {
            parentGlobal = m_snapshotGlobals[static_cast<size_t>(part.parentNode)];
        }
        locals[static_cast<size_t>(part.nodeIndex)]
            = Animator::decomposeTrs(glm::inverse(parentGlobal) * part.g_mCurrent);
    }
    m_animator.overridePose(locals);
}

glm::vec3 Ragdoll::hipsPosition() const
{
    if (m_parts.empty() || m_parts.front().body == nullptr) {
        return glm::vec3{0.0F};
    }
    btTransform transform;
    m_parts.front().body->getMotionState()->getWorldTransform(transform);
    const btVector3& origin = transform.getOrigin();
    return {origin.x(), origin.y(), origin.z()};
}

float Ragdoll::maxJointStretch() const
{
    float worst = 0.0F;
    for (const JointProbe& probe : m_jointProbes) {
        // World gap between the two anchor points of one joint: 0.0 while
        // the joint holds exactly, growing when the solver lets the pair
        // drift apart (contacts fighting the constraint).
        const btVector3 pivotA = probe.bodyA->getWorldTransform()(probe.pivotInA);
        const btVector3 pivotB = probe.bodyB->getWorldTransform()(probe.pivotInB);
        worst = glm::max(worst, (pivotA - pivotB).length());
    }
    return worst;
}

float Ragdoll::maxBodySpeed() const
{
    float worst = 0.0F;
    for (const Part& part : m_parts) {
        if (part.body != nullptr) {
            worst = glm::max(worst, part.body->getLinearVelocity().length());
        }
    }
    return worst;
}

glm::vec3 Ragdoll::partLinearVelocity(int partIndex) const
{
    if (partIndex < 0 || partIndex >= static_cast<int>(m_parts.size())
        || m_parts[static_cast<size_t>(partIndex)].body == nullptr) {
        return glm::vec3{0.0F};
    }
    const btVector3 velocity = m_parts[static_cast<size_t>(partIndex)].body->getLinearVelocity();
    return {velocity.x(), velocity.y(), velocity.z()};
}

glm::vec3 Ragdoll::partAngularVelocity(int partIndex) const
{
    if (partIndex < 0 || partIndex >= static_cast<int>(m_parts.size())
        || m_parts[static_cast<size_t>(partIndex)].body == nullptr) {
        return glm::vec3{0.0F};
    }
    const btVector3 velocity = m_parts[static_cast<size_t>(partIndex)].body->getAngularVelocity();
    return {velocity.x(), velocity.y(), velocity.z()};
}

std::vector<float> Ragdoll::hingeAngles()
{
    std::vector<float> angles;
    angles.reserve(m_hinges.size());
    for (btHingeConstraint* hinge : m_hinges) {
        angles.push_back(static_cast<float>(hinge->getHingeAngle()));
    }
    return angles;
}

} // namespace engine