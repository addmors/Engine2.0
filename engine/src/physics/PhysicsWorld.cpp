#include "engine/physics/PhysicsWorld.hpp"

#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>

#include "engine/core/Log.hpp"
#include "engine/physics/PlayerController.hpp"
#include "engine/assets/Terrain.hpp"

namespace engine {
namespace {

// Registration is process-wide; simultaneous worlds share its lifetime.
struct Runtime {
    Runtime()
    {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory;
        JPH::RegisterTypes();
    }
    ~Runtime()
    {
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
};
std::shared_ptr<Runtime> acquireRuntime()
{
    static auto runtime = std::make_shared<Runtime>();
    return runtime;
}

// Keep the existing two-bit role. Zero upper bits mean layer 0, all enabled,
// including for terrain, characters and ragdolls created outside spawnBody.
unsigned role(JPH::ObjectLayer layer) { return layer & 3U; }
unsigned layerBit(JPH::ObjectLayer layer) { return 1U << ((layer >> 2) & 7U); }
unsigned allowed(JPH::ObjectLayer layer) { return (layer >> 5) ^ 255U; }

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return 2; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override
    {
        return JPH::BroadPhaseLayer(role(layer) == PhysicsLayers::NonMoving ? 0 : 1);
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override
    {
        return layer.GetValue() == 0 ? "Static" : "Moving";
    }
#endif
};
class ObjectPairs final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override
    {
        if (role(a) == PhysicsLayers::NonMoving && role(b) == PhysicsLayers::NonMoving) return false;
        if ((role(a) == PhysicsLayers::Character && role(b) == PhysicsLayers::Ragdoll)
            || (role(b) == PhysicsLayers::Character && role(a) == PhysicsLayers::Ragdoll)) return false;
        return (allowed(a) & layerBit(b)) && (allowed(b) & layerBit(a));
    }
};
class ObjectBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broad) const override
    {
        return role(layer) != PhysicsLayers::NonMoving || broad.GetValue() == 1;
    }
};
class RayBodies final : public JPH::BodyFilter {
public:
    RayBodies(unsigned mask, bool triggers) : m_mask(mask), m_triggers(triggers) {}
    bool ShouldCollideLocked(const JPH::Body& body) const override
    {
        return (m_mask & layerBit(body.GetObjectLayer())) && (m_triggers || !body.IsSensor());
    }
private:
    unsigned m_mask;
    bool m_triggers;
};

// Jolt runs callbacks on worker threads with bodies locked. Only collect IDs,
// coalescing multiple subshape contacts into one enter/exit per body pair.
class Contacts final : public JPH::ContactListener {
public:
    void OnContactAdded(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold&,
                        JPH::ContactSettings&) override
    {
        const auto key = pair(a.GetID(), b.GetID());
        std::lock_guard lock(m_mutex);
        auto& state = m_active[key];
        if (state.m_count++ == 0) {
            state.m_trigger = a.IsSensor() || b.IsSensor();
            m_events.push_back({key.first, key.second, true, state.m_trigger});
        }
    }
    void OnContactRemoved(const JPH::SubShapeIDPair& ids) override
    {
        const auto key = pair(ids.GetBody1ID(), ids.GetBody2ID());
        std::lock_guard lock(m_mutex);
        const auto it = m_active.find(key);
        if (it != m_active.end() && --it->second.m_count == 0) {
            m_events.push_back({key.first, key.second, false, it->second.m_trigger});
            m_active.erase(it);
        }
    }
    std::vector<PhysicsWorld::ContactEvent> m_events;
private:
    using Pair = std::pair<JPH::BodyID, JPH::BodyID>;
    static Pair pair(JPH::BodyID a, JPH::BodyID b) { return a < b ? Pair{a, b} : Pair{b, a}; }
    struct State { unsigned m_count = 0; bool m_trigger = false; };
    std::map<Pair, State> m_active;
    std::mutex m_mutex;
};

class HandBodies final : public JPH::BodyFilter {
public:
    bool ShouldCollideLocked(const JPH::Body& body) const override
    {
        return !body.IsKinematic() && !body.IsSensor();
    }
};
}

struct PhysicsWorld::Impl {
    // Runtime and filters must outlive every Jolt object referencing them.
    std::shared_ptr<Runtime> runtime = acquireRuntime();
    BroadPhaseLayers broadLayers;
    ObjectPairs objectPairs;
    ObjectBroadPhase objectBroad;
    JPH::TempAllocatorImpl allocator{16 * 1024 * 1024};
    JPH::JobSystemThreadPool jobs{JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers,
        static_cast<int>(std::clamp(std::thread::hardware_concurrency(), 2U, 5U) - 1U)};
    Contacts m_contacts;
    JPH::PhysicsSystem system;
    std::vector<JPH::BodyID> bodies;
    std::vector<PlayerController*> characters;
    std::vector<std::pair<JPH::BodyID, Terrain>> terrains;
    double remainder = 0.0;

    Impl()
    {
        system.Init(65536, 0, 65536, 16384, broadLayers, objectBroad, objectPairs);
        system.SetContactListener(&m_contacts);
        system.SetGravity(JPH::Vec3(0.0F, -9.81F, 0.0F));
    }
    ~Impl()
    {
        auto& interface = system.GetBodyInterface();
        for (JPH::BodyID id : bodies) {
            interface.RemoveBody(id);
            interface.DestroyBody(id);
        }
    }
};

PhysicsWorld::PhysicsWorld() : m_impl(std::make_unique<Impl>())
{
    Log::info("physics world initialized (Jolt 5.3.0)");
}
PhysicsWorld::~PhysicsWorld() = default;
JPH::PhysicsSystem* PhysicsWorld::world() { return &m_impl->system; }
JPH::TempAllocator& PhysicsWorld::tempAllocator() { return m_impl->allocator; }
size_t PhysicsWorld::bodyCount() const { return m_impl->bodies.size(); }
void PhysicsWorld::setGravity(glm::vec3 gravity) { m_impl->system.SetGravity(toPhysics(gravity)); }

JPH::BodyID PhysicsWorld::addStaticTerrain(const Terrain& terrain)
{
    if (terrain.heights().empty() || terrain.resolution() < 2) {
        throw std::runtime_error("addStaticTerrain: terrain has no height data");
    }
    Terrain sensor = terrain;
    m_impl->terrains.reserve(m_impl->terrains.size() + 1);
    const auto resolution = static_cast<JPH::uint32>(terrain.resolution());
    const auto sampleCount = std::max(4U, (resolution + 1U) & ~1U);
    const float half = terrain.worldSize() * 0.5F;
    const float spacing = terrain.worldSize() / static_cast<float>(resolution - 1);
    // Jolt's main diagonal becomes the mesh's anti-diagonal after a quarter
    // turn. Rotate the samples inversely so world-space heights stay fixed.
    std::vector<float> heights(static_cast<size_t>(sampleCount) * sampleCount,
        JPH::HeightFieldShapeConstants::cNoCollisionValue);
    const auto source = terrain.heights();
    for (JPH::uint32 z = 0; z < resolution; ++z)
        for (JPH::uint32 x = 0; x < resolution; ++x)
            heights[static_cast<size_t>(z) * sampleCount + x]
                = source[static_cast<size_t>(resolution - 1 - x) * resolution + z];
    JPH::HeightFieldShapeSettings settings(heights.data(),
        JPH::Vec3(-half, 0.0F, -half), JPH::Vec3(spacing, 1.0F, spacing), sampleCount);
    const auto shape = settings.Create();
    if (shape.HasError()) throw std::runtime_error(shape.GetError().c_str());
    JPH::BodyCreationSettings bodySettings(shape.Get(), JPH::RVec3::sZero(),
        JPH::Quat::sRotation(JPH::Vec3::sAxisY(), 0.5F * JPH::JPH_PI),
        JPH::EMotionType::Static, PhysicsLayers::NonMoving);
    bodySettings.mFriction = 1.0F;
    if (m_impl->bodies.size() == m_impl->bodies.capacity()) {
        m_impl->bodies.reserve(std::max(size_t{1}, m_impl->bodies.capacity() * 2));
    }
    const JPH::BodyID id = m_impl->system.GetBodyInterface().CreateAndAddBody(
        bodySettings, JPH::EActivation::DontActivate);
    if (id.IsInvalid()) throw std::runtime_error("Jolt terrain body capacity exhausted");
    m_impl->bodies.push_back(id);
    m_impl->terrains.emplace_back(id, std::move(sensor));
    Log::info("terrain collider added: {}x{} heightfield, spacing {:.2f}", resolution, resolution, spacing);
    return id;
}

JPH::BodyID PhysicsWorld::spawnBody(const PhysicsBodyDesc& desc)
{
    if (desc.layer > 7 || desc.mask > 255) throw std::invalid_argument("Invalid physics layer or mask");
    JPH::RefConst<JPH::Shape> shape;
    switch (desc.shape) {
    case PhysicsBodyDesc::Shape::Sphere:
        shape = new JPH::SphereShape(desc.extents.x);
        break;
    case PhysicsBodyDesc::Shape::Box:
        shape = new JPH::BoxShape(toPhysics(desc.extents),
            std::min(0.01F, 0.5F * std::min({desc.extents.x, desc.extents.y, desc.extents.z})));
        break;
    case PhysicsBodyDesc::Shape::Cylinder:
        shape = new JPH::CylinderShape(desc.extents.y, desc.extents.x,
            std::min(0.01F, 0.5F * std::min(desc.extents.x, desc.extents.y)));
        break;
    }
    const bool dynamic = desc.mass > 0.0F;
    const auto layer = static_cast<JPH::ObjectLayer>((dynamic ? PhysicsLayers::Moving : PhysicsLayers::NonMoving)
        | (desc.layer << 2) | ((255U ^ desc.mask) << 5));
    JPH::BodyCreationSettings settings(shape, toPhysics(desc.position), toPhysics(desc.rotation),
        dynamic ? JPH::EMotionType::Dynamic : JPH::EMotionType::Static, layer);
    settings.mIsSensor = desc.trigger;
    settings.mUserData = static_cast<JPH::uint64>(desc.shape);
    settings.mLinearVelocity = toPhysics(desc.initialVelocity);
    if (dynamic) {
        settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        settings.mMassPropertiesOverride.mMass = desc.mass;
        if (!desc.trigger) settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
    }
    settings.mLinearDamping = 0.0F;
    settings.mAngularDamping = desc.shape == PhysicsBodyDesc::Shape::Box ? 0.0F : 0.5F;
    settings.mFriction = desc.shape == PhysicsBodyDesc::Shape::Box ? 0.7F : 1.0F;
    settings.mRestitution = desc.shape == PhysicsBodyDesc::Shape::Box ? 0.3F : 0.05F;
    if (m_impl->bodies.size() == m_impl->bodies.capacity()) {
        m_impl->bodies.reserve(std::max(size_t{1}, m_impl->bodies.capacity() * 2));
    }
    const JPH::BodyID id = m_impl->system.GetBodyInterface().CreateAndAddBody(settings,
        dynamic ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
    if (id.IsInvalid()) throw std::runtime_error("Jolt prop body capacity exhausted");
    m_impl->bodies.push_back(id);
    return id;
}

bool PhysicsWorld::destroyBody(JPH::BodyID body)
{
    const auto it = std::find(m_impl->bodies.begin(), m_impl->bodies.end(), body);
    if (body.IsInvalid() || it == m_impl->bodies.end()) return false;
    auto& interface = m_impl->system.GetBodyInterface();
    interface.RemoveBody(body);
    interface.DestroyBody(body);
    m_impl->bodies.erase(it);
    std::erase_if(m_impl->terrains, [body](const auto& sensor) { return sensor.first == body; });
    return true;
}
void PhysicsWorld::registerCharacter(PlayerController* character)
{
    if (std::find(m_impl->characters.begin(), m_impl->characters.end(), character) == m_impl->characters.end())
        m_impl->characters.push_back(character);
}
void PhysicsWorld::unregisterCharacter(PlayerController* character)
{
    std::erase(m_impl->characters, character);
}
void PhysicsWorld::step(float deltaSeconds, const std::function<void(float)>& beforeStep)
{
    m_impl->m_contacts.m_events.clear();
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0F) return;
    constexpr double fixed = static_cast<double>(fixedStepTime());
    // The float frame cap rounds just below five double-precision ticks.
    m_impl->remainder += deltaSeconds >= 5 * fixedStepTime() ? 5 * fixed : deltaSeconds;
    const double requested = std::floor(m_impl->remainder / fixed);
    m_impl->remainder -= requested * fixed;
    const int steps = static_cast<int>(requested);
    for (int i = 0; i < steps; ++i) {
        if (beforeStep) beforeStep(fixedStepTime());
        for (PlayerController* character : m_impl->characters) character->step(fixedStepTime());
        const auto error = m_impl->system.Update(fixedStepTime(), 1, &m_impl->allocator, &m_impl->jobs);
        if (error != JPH::EPhysicsUpdateError::None)
            throw std::runtime_error("Jolt physics update capacity exhausted");
    }
}

const std::vector<PhysicsWorld::ContactEvent>& PhysicsWorld::contacts() const
{
    return m_impl->m_contacts.m_events;
}

std::optional<PhysicsWorld::RayHit> PhysicsWorld::raycast(glm::vec3 from, glm::vec3 to,
    unsigned mask, bool includeTriggers) const
{
    const auto delta = to - from;
    const float lengthSquared = glm::dot(delta, delta);
    if (!std::isfinite(lengthSquared) || lengthSquared <= 0.0F) return std::nullopt;
    const auto& system = m_impl->system;
    const JPH::RRayCast ray{toPhysics(from), toPhysics(delta)};
    JPH::RayCastResult hit;
    if (!system.GetNarrowPhaseQuery().CastRay(ray, hit, {}, {}, RayBodies{mask, includeTriggers}))
        return std::nullopt;
    JPH::BodyLockRead lock(system.GetBodyLockInterface(), hit.mBodyID);
    if (!lock.Succeeded()) return std::nullopt;
    const auto point = ray.GetPointOnRay(hit.mFraction);
    const auto normal = lock.GetBody().GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, point);
    return RayHit{hit.mBodyID, physicsToGlm(point), physicsToGlm(normal), hit.mFraction, lock.GetBody().IsSensor()};
}

std::vector<PhysicsWorld::BodySnapshot> PhysicsWorld::snapshots() const
{
    std::vector<BodySnapshot> out;
    const auto& system = m_impl->system;
    for (JPH::BodyID id : m_impl->bodies) {
        JPH::BodyLockRead lock(system.GetBodyLockInterface(), id);
        if (!lock.Succeeded() || !lock.GetBody().IsDynamic()) continue;
        const auto& body = lock.GetBody();
        BodySnapshot snapshot;
        snapshot.shape = static_cast<PhysicsBodyDesc::Shape>(body.GetUserData());
        snapshot.position = physicsToGlm(body.GetPosition());
        snapshot.rotation = physicsToGlm(body.GetRotation());
        const JPH::Shape* shape = body.GetShape();
        switch (snapshot.shape) {
        case PhysicsBodyDesc::Shape::Sphere:
            snapshot.extents = {static_cast<const JPH::SphereShape*>(shape)->GetRadius(), 0.0F, 0.0F};
            break;
        case PhysicsBodyDesc::Shape::Box:
            snapshot.extents = physicsToGlm(static_cast<const JPH::BoxShape*>(shape)->GetHalfExtent());
            break;
        case PhysicsBodyDesc::Shape::Cylinder: {
            const auto* cylinder = static_cast<const JPH::CylinderShape*>(shape);
            snapshot.extents = {cylinder->GetRadius(), cylinder->GetHalfHeight(), cylinder->GetRadius()};
            break;
        }
        }
        out.push_back(snapshot);
    }
    return out;
}

PhysicsWorld::TargetClamp PhysicsWorld::clampSphereTarget(glm::vec3 from, glm::vec3 to, float radius)
{
    TargetClamp result;
    result.position = to;
    // Preserve the existing IK terrain sensor; the IK solver itself is unchanged.
    for (const auto& sensor : m_impl->terrains) {
        const auto& terrain = sensor.second;
        const glm::vec3 segmentEnd = result.position;
        constexpr int samples = 24;
        constexpr float skin = 0.01F;
        for (int i = 1; i <= samples; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(samples);
            const glm::vec3 p = from + (segmentEnd - from) * t;
            const float half = terrain.worldSize() * 0.5F;
            if (std::abs(p.x) > half || std::abs(p.z) > half) { continue; }
            const float ground = terrain.heightAt(p.x, p.z);
            const glm::vec3 normal = terrain.normalAt(p.x, p.z);
            const float clearance = skin + radius / glm::max(normal.y, 0.25F);
            if (p.y < ground + clearance) {
                result.position = {p.x, ground + clearance, p.z};
                result.hitPoint = {p.x, ground, p.z};
                result.hitNormal = normal;
                result.clamped = true;
                break;
            }
        }
    }
    JPH::SphereShape sphere(radius);
    const HandBodies filter;
    const JPH::RShapeCast cast(&sphere, JPH::Vec3::sReplicate(1.0F),
        JPH::RMat44::sTranslation(toPhysics(from)), toPhysics(result.position - from));
    JPH::ShapeCastSettings settings;
    settings.mReturnDeepestPoint = true;
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> sweep;
    m_impl->system.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), sweep,
        {}, {}, filter);
    if (sweep.HadHit()) {
        const auto& hit = sweep.mHit;
        result.hitPoint = physicsToGlm(hit.mContactPointOn2);
        result.hitNormal = physicsToGlm(-hit.mPenetrationAxis.NormalizedOr(JPH::Vec3::sAxisY()));
        result.position = from + (result.position - from) * hit.mFraction;
        const auto& interface = m_impl->system.GetBodyInterface();
        if (interface.GetMotionType(hit.mBodyID2) == JPH::EMotionType::Dynamic) result.body = hit.mBodyID2;
        result.clamped = true;
    }
    if (!result.clamped) {
        JPH::AnyHitCollisionCollector<JPH::CollideShapeCollector> overlap;
        m_impl->system.GetNarrowPhaseQuery().CollideShape(&sphere, JPH::Vec3::sReplicate(1.0F),
            JPH::RMat44::sTranslation(toPhysics(result.position)), JPH::CollideShapeSettings{},
            JPH::RVec3::sZero(), overlap, {}, {}, filter);
        if (overlap.HadHit()) {
            result.position = from;
            result.clamped = true;
        }
    }
    return result;
}

} // namespace engine
