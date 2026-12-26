#pragma once

#include <Jolt/Jolt.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyID.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace JPH { class TempAllocator; }

namespace engine {

class Terrain;
class PlayerController;

namespace PhysicsLayers {
inline constexpr JPH::ObjectLayer NonMoving = 0;
inline constexpr JPH::ObjectLayer Moving = 1;
inline constexpr JPH::ObjectLayer Character = 2;
inline constexpr JPH::ObjectLayer Ragdoll = 3;
}

[[nodiscard]] inline JPH::Vec3 toPhysics(glm::vec3 v) { return {v.x, v.y, v.z}; }
[[nodiscard]] inline JPH::Quat toPhysics(glm::quat q) { return {q.x, q.y, q.z, q.w}; }
[[nodiscard]] inline glm::vec3 physicsToGlm(JPH::Vec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
[[nodiscard]] inline glm::quat physicsToGlm(JPH::QuatArg q) { return {q.GetW(), q.GetX(), q.GetY(), q.GetZ()}; }

struct PhysicsBodyDesc {
    enum class Shape { Sphere, Box, Cylinder };
    Shape shape = Shape::Sphere;
    glm::vec3 position{};
    // Sphere: radius x; box: half extents; cylinder: radius x, half height y.
    glm::vec3 extents{};
    float mass = 1.0F;
    glm::vec3 initialVelocity{};
    unsigned layer = 0;
    unsigned mask = 255;
    bool trigger = false;
    glm::quat rotation{1.0F, 0.0F, 0.0F, 0.0F};
};

// Owns the simulation and prop bodies. Ragdolls own their bodies separately.
class PhysicsWorld final {
public:
    PhysicsWorld();
    ~PhysicsWorld();
    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    void setGravity(glm::vec3 gravity);
    JPH::BodyID addStaticTerrain(const Terrain& terrain);
    [[nodiscard]] JPH::BodyID spawnBody(const PhysicsBodyDesc& desc);
    // Body IDs carry a sequence number; stale IDs never release a new body.
    bool destroyBody(JPH::BodyID body);
    void step(float deltaSeconds, const std::function<void(float)>& beforeStep = {});
    struct ContactEvent {
        JPH::BodyID first, second;
        bool entered, trigger;
    };
    // Read after step returns. IDs may refer to removed bodies on exit.
    [[nodiscard]] const std::vector<ContactEvent>& contacts() const;
    struct RayHit {
        JPH::BodyID body;
        glm::vec3 position, normal;
        float fraction;
        bool trigger;
    };
    [[nodiscard]] std::optional<RayHit> raycast(glm::vec3 from, glm::vec3 to,
        unsigned mask = 255, bool includeTriggers = true) const;
    [[nodiscard]] static constexpr float fixedStepTime() { return 1.0F / 120.0F; }

    struct BodySnapshot {
        PhysicsBodyDesc::Shape shape = PhysicsBodyDesc::Shape::Sphere;
        glm::vec3 position{};
        glm::quat rotation{};
        glm::vec3 extents{};
    };
    [[nodiscard]] std::vector<BodySnapshot> snapshots() const;
    [[nodiscard]] size_t bodyCount() const;
    [[nodiscard]] JPH::PhysicsSystem* world();
    [[nodiscard]] JPH::TempAllocator& tempAllocator();

    struct TargetClamp {
        glm::vec3 position{};
        glm::vec3 hitPoint{};
        glm::vec3 hitNormal{};
        // Invalid for static geometry or no hit; valid IDs identify dynamic bodies.
        JPH::BodyID body;
        bool clamped = false;
    };
    [[nodiscard]] TargetClamp clampSphereTarget(glm::vec3 from, glm::vec3 to, float radius);

    // Characters advance once per fixed physics step, before rigid bodies.
    void registerCharacter(PlayerController* character);
    void unregisterCharacter(PlayerController* character);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace engine
