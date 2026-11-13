// FootGrounding.cpp -- the legs' share of the IK pass (see FootGrounding.hpp).
// Mirror of ArmReach.cpp: the sensor sweep through PhysicsWorld::clampSphereTarget,
// the analytic two-bone solve blended into the freshly sampled clips, one
// snapshot/commit pair per frame. The feet run without a key: the one-way
// sensor contract (lift a buried foot, never pull an airborne one down) is
// what lets the walk cycle keep playing underneath.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <optional>
#include <string_view>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <engine/assets/Animator.hpp>
#include <engine/assets/Model.hpp>
#include <engine/core/Log.hpp>
#include <engine/physics/PhysicsWorld.hpp>

#include "FootGrounding.hpp"

namespace game {
namespace {

// Lowercased substring test (capsuleFitFromRig's bone-name matching).
bool contains(std::string_view where, std::string_view what)
{
    const auto found = std::search(where.begin(), where.end(), what.begin(), what.end(),
        [](char a, char b) {
            return std::tolower(static_cast<unsigned char>(a))
                == std::tolower(static_cast<unsigned char>(b));
        });
    return found != where.end();
}

// Short-arc quaternion taking unit vector `from` onto unit vector `to`.
// Local copy of the IkSolver helper (file-local there; the foot roll needs
// the same degenerate fallback) — the codebase keeps such helpers per file
// (see the ragdoll's own copy of `orthogonalized`).
glm::quat rotationBetween(const glm::vec3& from, const glm::vec3& to)
{
    const float d = glm::dot(from, to);
    if (d > 0.9995F) {
        return glm::quat{1.0F, 0.0F, 0.0F, 0.0F};
    }
    if (d < -0.9995F) { // 180 degrees: any axis perpendicular to `from`
        glm::vec3 axis = glm::cross(from, glm::vec3{0.0F, 0.0F, 1.0F});
        axis = glm::length(axis) < 1e-5F ? glm::vec3{1.0F, 0.0F, 0.0F} : glm::normalize(axis);
        return glm::quat{0.0F, axis.x, axis.y, axis.z};
    }
    return glm::normalize(glm::quat{1.0F + d, glm::cross(from, to)});
}

// Pure rotation of the avatar's modelToWorld (translate * yaw * uniform
// fit-scale): the columns of a uniformly scaled basis are the rotated axes,
// so column normalization recovers the rotation exactly. quat_cast on the
// RAW matrix would bake the fit scale into the quaternion.
glm::mat3 orthonormalized(const glm::mat4& modelToWorld)
{
    glm::mat3 rotation{modelToWorld};
    rotation[0] = glm::normalize(rotation[0]);
    rotation[1] = glm::normalize(rotation[1]);
    rotation[2] = glm::normalize(rotation[2]);
    return rotation;
}

} // namespace

bool FootGrounding::attach(const engine::Animator& animator, const engine::Model& model,
    const float scale, const float bindBottomY)
{
    // Leg chains: hip -> knee -> ankle, the ragdoll part table's names.
    const bool chainsOk = m_left.ik.attach(animator, "LeftUpLeg", "LeftLeg", "LeftFoot")
        && m_right.ik.attach(animator, "RightUpLeg", "RightLeg", "RightFoot");

    // Sole geometry from the BIND skeleton. offsetMatrix maps mesh space ->
    // bone space, so its inverse is the bone's bind global in the model's
    // centimeter space (the same relation capsuleFitFromRig reads positions
    // from). The skinned sole is the model's lowest point (the AABB bottom
    // the fit anchors by); in the standing bind the sole points straight
    // down in mesh space, so the Foot-local direction is its bind inverse.
    float soleOffset = 0.0F;
    int footBones = 0;
    for (const auto& [name, info] : model.bones()) {
        if (!contains(name, "foot") && !contains(name, "ankle")) {
            continue;
        }
        const glm::mat4 bindGlobal = glm::inverse(info.offsetMatrix);
        const float bindY = glm::vec3{bindGlobal[3]}.y;
        // Both feet share one offset; the higher ankle is the conservative
        // one (its sole sits higher, so the plant never leaves it sunken).
        soleOffset = glm::max(soleOffset, (bindY - bindBottomY) * scale);
        const glm::vec3 soleDir = glm::normalize(glm::vec3{
            glm::inverse(bindGlobal) * glm::vec4{0.0F, -1.0F, 0.0F, 0.0F}});
        if (contains(name, "left")) {
            m_left.soleDirLocal = soleDir;
        } else if (contains(name, "right")) {
            m_right.soleDirLocal = soleDir;
        }
        ++footBones;
    }

    m_tuning.soleOffset = soleOffset > 1e-3F ? soleOffset : m_tuning.soleOffset;
    if (!chainsOk || footBones == 0) {
        engine::Log::warn("footGrounding: leg chains or foot bones not found — pass stays off");
        m_attached = false;
        return false;
    }
    engine::Log::info("footGrounding: chains ok, sole offset {:.3f} m ({} foot bones)",
        m_tuning.soleOffset, footBones);
    m_attached = true;
    return true;
}

void FootGrounding::resetForRagdoll()
{
    m_left.weight = 0.0F;
    m_right.weight = 0.0F;
    m_tuning.leftWeight = 0.0F;
    m_tuning.rightWeight = 0.0F;
    m_tuning.leftPlanted = false;
    m_tuning.rightPlanted = false;
}

void FootGrounding::update(engine::Animator& animator, const glm::mat4& modelToWorld,
    engine::PhysicsWorld* physics, const float deltaSeconds)
{
    if (!m_attached || !m_tuning.enabled) {
        return;
    }
    updateFoot(animator, modelToWorld, physics, deltaSeconds, m_left, m_tuning.leftWeight,
        m_tuning.leftPlanted, m_tuning.leftPlant);
    updateFoot(animator, modelToWorld, physics, deltaSeconds, m_right, m_tuning.rightWeight,
        m_tuning.rightPlanted, m_tuning.rightPlant);
}

void FootGrounding::updateFoot(engine::Animator& animator, const glm::mat4& modelToWorld,
    engine::PhysicsWorld* physics, const float deltaSeconds, Foot& foot, float& weightOut,
    bool& plantedOut, glm::vec3& plantOut)
{
    // Animated ankle, world meters (the same g_m -> world conversion the
    // solver and ArmReach use).
    const glm::mat4 g2w = engine::TwoBoneIk::gMToWorldMatrix(modelToWorld);
    const int end = foot.ik.chain().end;
    const glm::vec3 ankle = glm::vec3{g2w * animator.nodeGlobalTransform(end)[3]};

    // The one-way sensor: drop a sole-radius sphere from just above the
    // animated ankle straight down onto it. Radius = soleOffset, so the
    // clamped CENTER is exactly an ankle's height above the contact surface
    // (skin + radius / n.y, slope-aware) — the sole plane lands on the
    // terrain, not the ankle joint. Airborne feet find nothing and pass
    // through; buried feet are lifted; props under the foot catch the sweep
    // (the player's own capsule ghost is kinematic -> transparent).
    const glm::vec3 from{ankle.x, ankle.y + m_tuning.sweepLift, ankle.z};
    const engine::PhysicsWorld::TargetClamp clamp = physics
        ? physics->clampSphereTarget(from, ankle, m_tuning.soleOffset)
        : engine::PhysicsWorld::TargetClamp{};

    const float weightTarget = clamp.clamped ? 1.0F : 0.0F;
    const float fadeStep = glm::max(deltaSeconds, 1e-4F) / glm::max(m_tuning.fadeTime, 1e-3F);
    if (foot.weight < weightTarget) {
        foot.weight = glm::min(foot.weight + fadeStep, weightTarget);
    } else {
        foot.weight = glm::max(foot.weight - fadeStep, weightTarget);
    }

    weightOut = foot.weight;
    plantedOut = clamp.clamped;
    plantOut = clamp.position;
    if (foot.weight <= 1e-3F) {
        return; // nothing to fix — the pass is a no-op, the clip keeps playing
    }

    // Slope roll: the Foot node's sole direction (bind local -Y) is steered
    // onto the contact normal as the minimal rotation from the animated
    // orientation (the clip's own foot pose survives; only the up-righting
    // roll is added). Wall-like contacts (n.y <= minNormalY) leave the
    // foot's orientation alone — there is no "sole" to align there.
    std::optional<glm::quat> roll;
    if (clamp.clamped && clamp.hitNormal.y > m_tuning.minNormalY) {
        const glm::mat3 toWorld = orthonormalized(modelToWorld);
        const glm::quat gEndRotation
            = glm::quat_cast(glm::mat3(animator.nodeGlobalTransform(end)));
        const glm::vec3 soleDirGm = gEndRotation * foot.soleDirLocal;
        const glm::vec3 normalGm = glm::transpose(toWorld) * clamp.hitNormal;
        roll = rotationBetween(soleDirGm, normalGm) * gEndRotation;
    }

    std::vector<engine::Animator::Trs> pose = animator.snapshotPose();
    foot.ik.solve(animator, modelToWorld, clamp.position, foot.weight, pose, roll);
    animator.commitPose(pose);
}

} // namespace game
