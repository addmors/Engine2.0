#include "engine/physics/PlayerController.hpp"

#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <GLFW/glfw3.h> // key constants (GLFW_INCLUDE_NONE is set engine-wide)

#include <cctype>
#include <optional>
#include <string>
#include <string_view>

#include "engine/assets/Model.hpp"
#include "engine/core/Input.hpp"
#include "engine/core/Log.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/geometry/Aabb.hpp" // generateAabb (fallback fit)

namespace engine {
namespace {

std::string lowercased(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

bool contains(std::string_view haystack, std::string_view needle)
{
    return haystack.find(needle) != std::string_view::npos;
}

// Bone-role name heuristics (rig naming conventions vary wildly).
bool isHeadBone(std::string_view name)
{
    return contains(name, "head") && !contains(name, "top") && !contains(name, "end")
        && !contains(name, "tip") && !contains(name, "hat");
}

bool isHipsBone(std::string_view name)
{
    return contains(name, "hips") || contains(name, "pelvis");
}

bool isFootBone(std::string_view name)
{
    return contains(name, "foot") || contains(name, "ankle");
}

} // namespace

CapsuleFit fitCapsuleY(const Aabb& box, float maxRadius)
{
    const glm::vec3 size = box.halfExtents * 2.0F;
    const float rMax = glm::min(size.x, glm::min(size.z, size.y)) * 0.5F;
    const float radius = glm::min(maxRadius, rMax);
    const float length = glm::max(0.0F, size.y - 2.0F * radius);
    return {radius, length};
}

CapsuleFit capsuleFitFromRig(const Model& model, float scale, float maxRadius)
{
    // Bind-pose bone positions: offsetMatrix maps mesh space -> bone space,
    // so its inverse's translation column is the bone's origin in mesh space.
    // Only the skeleton drives the fit — mesh silhouette outliers (spread
    // T-pose arms) cannot inflate the capsule.
    std::optional<glm::vec3> head, hips, foot;
    std::string headBone, hipsBone, footBone;
    for (const auto& [name, info] : model.bones()) {
        const glm::vec3 pos = glm::vec3(glm::inverse(info.offsetMatrix)[3]) * scale;
        const std::string lower = lowercased(name);
        if (!head && isHeadBone(lower)) {
            head = pos;
            headBone = name;
        }
        if (!hips && isHipsBone(lower)) {
            hips = pos;
            hipsBone = name;
        }
        // Two feet: take the lower one as the ground contact.
        if (isFootBone(lower) && (!foot || pos.y < foot->y)) {
            foot = pos;
            footBone = name;
        }
    }
    engine::Log::info(
        "capsuleFitFromRig: head '{}' ({:.2f}, {:.2f}, {:.2f}), hips '{}' ({:.2f}, {:.2f}, {:.2f}), foot '{}' ({:.2f}, {:.2f}, {:.2f})",
        headBone, head ? head->x : 0.0F, head ? head->y : 0.0F, head ? head->z : 0.0F,
        hipsBone, hips ? hips->x : 0.0F, hips ? hips->y : 0.0F, hips ? hips->z : 0.0F,
        footBone, foot ? foot->x : 0.0F, foot ? foot->y : 0.0F, foot ? foot->z : 0.0F);

    if (head && foot && head->y > foot->y) {
        CapsuleFit fit;
        if (hips) {
            // Half the leg length (hips -> foot) as a body-radius proxy.
            fit.radius = glm::length(*hips - *foot) * 0.5F;
        } else {
            // No hips/pelvis identified: quarter of the joint span as a stand-in.
            fit.radius = (head->y - foot->y) * 0.25F;
        }
        // Vertical span = the MESH's visible height (scaled), NOT the
        // Head-to-Foot joint span. Joint origins sit at the neck and the
        // ankle — a joint-to-joint capsule ends at the chin, above the sole
        // (measured on the dragon: rig span 1.44 vs the 1.8 m silhouette the
        // avatar is scaled to — the visible blue-capsule mismatch). The bones
        // still supply the body radius (arms cannot inflate it); the
        // silhouette supplies the height, so the collider hugs the rendered
        // avatar exactly — feet on the sole, crown at the top.
        const Aabb box = generateAabb(model);
        const Aabb scaled{box.center * scale, box.halfExtents * scale};
        const float bodyHeight = scaled.halfExtents.y * 2.0F;
        fit.radius = glm::clamp(fit.radius, 0.02F, glm::min(maxRadius, bodyHeight * 0.5F));
        fit.height = glm::max(0.0F, bodyHeight - 2.0F * fit.radius); // cylinder part
        engine::Log::info(
            "capsuleFitFromRig: radius {:.3f}, cylinder {:.3f} (total {:.3f}); joint span {:.3f}, visual span {:.3f}",
            fit.radius, fit.height, fit.height + 2.0F * fit.radius, head->y - foot->y, bodyHeight);
        return fit;
    }

    // Rig without identifiable Head/Foot bones: fall back to the mesh AABB.
    engine::Log::warn("capsuleFitFromRig: skeleton roles not identified, falling back to the AABB fit");
    const Aabb box = generateAabb(model);
    const Aabb scaled{box.center * scale, box.halfExtents * scale};
    return fitCapsuleY(scaled, maxRadius);
}

PlayerController::PlayerController(PhysicsWorld& world, glm::vec3 spawnPosition, const CapsuleFit& fit)
    : m_world(world), m_fit(fit)
{
    JPH::CharacterVirtualSettings settings;
    settings.mShape = new JPH::CapsuleShape(0.5F * fit.height, fit.radius);
    settings.mMaxSlopeAngle = glm::radians(45.0F);
    settings.mMaxStrength = m_pushForce;
    // Preserve the former kinematic capsule: pushing is force-limited, but
    // standing on a prop does not add character weight to that prop.
    settings.mMass = 0.0F;
    settings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), fit.height * 0.5F);
    m_controller = std::make_unique<JPH::CharacterVirtual>(&settings,
        JPH::RVec3(spawnPosition.x, spawnPosition.y + halfHeight(), spawnPosition.z),
        JPH::Quat::sIdentity(), 0, world.world());
    m_world.registerCharacter(this);
}

PlayerController::~PlayerController()
{
    m_world.unregisterCharacter(this);
}

void PlayerController::update(const Input& input, float deltaSeconds, glm::vec3 forward, glm::vec3 right)
{
    (void)deltaSeconds;
    glm::vec3 move{0.0F};
    if (input.isDown(GLFW_KEY_W)) move += forward;
    if (input.isDown(GLFW_KEY_S)) move -= forward;
    if (input.isDown(GLFW_KEY_A)) move -= right;
    if (input.isDown(GLFW_KEY_D)) move += right;
    move.y = 0.0F;
    if (glm::dot(move, move) > 0.0F) move = glm::normalize(move);
    m_walkVelocity = move * m_walkSpeed;
    if (m_enabled && input.pressed(GLFW_KEY_SPACE)
        && m_controller->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround
        && m_controller->GetLinearVelocity().GetY() <= m_controller->GetGroundVelocity().GetY() + 0.1F) {
        auto velocity = m_controller->GetLinearVelocity();
        velocity.SetY(m_controller->GetGroundVelocity().GetY() + m_jumpSpeed);
        m_controller->SetLinearVelocity(velocity);
        m_velocity.y = velocity.GetY();
    }
    m_velocity.x = m_walkVelocity.x;
    m_velocity.z = m_walkVelocity.z;
}

void PlayerController::step(float deltaSeconds)
{
    if (!m_enabled) return;
    m_controller->UpdateGroundVelocity();
    JPH::Vec3 velocity = m_controller->GetLinearVelocity();
    const bool supported = m_controller->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
    float vertical = velocity.GetY();
    if (supported && vertical <= m_controller->GetGroundVelocity().GetY() + 0.1F) {
        vertical = m_controller->GetGroundVelocity().GetY();
    }
    vertical = glm::max(-55.0F, vertical - 30.0F * deltaSeconds);
    m_controller->SetLinearVelocity(JPH::Vec3(m_walkVelocity.x, vertical, m_walkVelocity.z));
    m_controller->SetMaxStrength(glm::max(0.0F, m_pushForce));
    JPH::CharacterVirtual::ExtendedUpdateSettings settings;
    settings.mWalkStairsStepUp = JPH::Vec3(0.0F, 0.35F, 0.0F);
    m_controller->ExtendedUpdate(deltaSeconds, JPH::Vec3(0.0F, -30.0F, 0.0F), settings,
        m_world.world()->GetDefaultBroadPhaseLayerFilter(PhysicsLayers::Character),
        m_world.world()->GetDefaultLayerFilter(PhysicsLayers::Character), {}, {}, m_world.tempAllocator());
    velocity = m_controller->GetLinearVelocity();
    m_velocity = {velocity.GetX(), velocity.GetY(), velocity.GetZ()};
}

float PlayerController::halfHeight() const { return m_fit.radius + 0.5F * m_fit.height; }
const CapsuleFit& PlayerController::fit() const { return m_fit; }
glm::vec3 PlayerController::position() const
{
    const auto p = m_controller->GetPosition();
    return {static_cast<float>(p.GetX()), static_cast<float>(p.GetY()), static_cast<float>(p.GetZ())};
}
glm::quat PlayerController::rotation() const
{
    const auto q = m_controller->GetRotation();
    return {q.GetW(), q.GetX(), q.GetY(), q.GetZ()};
}
glm::vec3 PlayerController::velocity() const { return m_velocity; }
void PlayerController::teleport(glm::vec3 position)
{
    m_controller->SetPosition(JPH::RVec3(position.x, position.y, position.z));
    m_controller->SetLinearVelocity(JPH::Vec3::sZero());
    m_velocity = glm::vec3(0.0F);
}
void PlayerController::setEnabled(bool enabled)
{
    if (m_enabled == enabled) return;
    m_enabled = enabled;
    m_walkVelocity = glm::vec3(0.0F);
    m_controller->SetLinearVelocity(JPH::Vec3::sZero());
    m_velocity = glm::vec3(0.0F);
}

} // namespace engine
