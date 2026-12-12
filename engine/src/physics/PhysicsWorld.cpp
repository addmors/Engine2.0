#include "engine/physics/PhysicsWorld.hpp"

#include <algorithm>

#include <BulletCollision/CollisionShapes/btBoxShape.h>
#include <BulletCollision/CollisionShapes/btCylinderShape.h>
#include <BulletCollision/CollisionShapes/btHeightfieldTerrainShape.h>
#include <BulletCollision/CollisionShapes/btSphereShape.h>
#include <glm/gtc/type_ptr.hpp>

#include "engine/core/Log.hpp"
#include "engine/scene/Terrain.hpp"

namespace {

// Convex-cast filter for the IK hand sensor: static geometry and dynamic
// props block the reach; kinematic objects are transparent. Inverted
// GroundSnapCallback (PlayerController.cpp), which wants ONLY static/
// kinematic for grounding. Skipping kinematics keeps the player's own
// capsule ghost from blocking its character's hand; ragdoll parts are
// dynamic and out of scope (IK is skipped while a ragdoll is active).
class HandSweepCallback final : public btCollisionWorld::ClosestConvexResultCallback {
public:
    HandSweepCallback(const btVector3& from, const btVector3& to)
        : btCollisionWorld::ClosestConvexResultCallback(from, to)
    {
    }

    btScalar addSingleResult(btCollisionWorld::LocalConvexResult& convexResult,
        bool normalInWorldSpace) override
    {
        if (convexResult.m_hitCollisionObject->isKinematicObject()) {
            return 0.0F; // keep searching
        }
        return ClosestConvexResultCallback::addSingleResult(convexResult, normalInWorldSpace);
    }
};

// Overlap probe for the already-inside case: a sweep that STARTS inside a
// convex shape reports nothing, so a prop that slid over the hand (or a
// target that ended up past a face between two frames) would let the reach
// sink into the collider. This only answers "is anything solid overlapping
// the probe sphere".
class HandContactCallback final : public btCollisionWorld::ContactResultCallback {
public:
    btScalar addSingleResult(btManifoldPoint&, const btCollisionObjectWrapper*, int, int,
        const btCollisionObjectWrapper* object1Wrap, int, int) override
    {
        if (!object1Wrap->getCollisionObject()->isKinematicObject()) {
            hit = true;
        }
        return 0.0F;
    }

    bool hit = false;
};

} // namespace

namespace engine {

PhysicsWorld::PhysicsWorld()
    : m_collisionConfig()
    , m_dispatcher(&m_collisionConfig)
    , m_broadphase()
    , m_solver()
    , m_world(std::make_unique<btDiscreteDynamicsWorld>(&m_dispatcher, &m_broadphase, &m_solver, &m_collisionConfig))
{
    m_world->setGravity(btVector3(0.0F, -9.81F, 0.0F));
    // Required for every btPairCachingGhostObject (the kinematic character):
    // the pair cache only notifies ghosts about overlaps through this
    // callback. Without it the ghost's overlapping list stays empty and
    // btKinematicCharacterController's sweeps never hit anything (infinite
    // fall). Same call as in Bullet's CharacterDemo.
    m_broadphase.getOverlappingPairCache()->setInternalGhostPairCallback(&m_ghostPairCallback);
    Log::info("physics world initialized (Bullet 3.25)");
}

PhysicsWorld::~PhysicsWorld()
{
    // Explicit teardown in the order Bullet requires:
    // world first, then bodies, then their motion states/shapes/data.
    m_world.reset();
    m_bodies.clear();
    m_motionStates.clear();
    m_shapes.clear();
    m_heightfieldBuffers.clear();
}

void PhysicsWorld::setGravity(glm::vec3 gravity)
{
    m_world->setGravity(btVector3(gravity.x, gravity.y, gravity.z));
}

void PhysicsWorld::addStaticTerrain(const Terrain& terrain)
{
    if (terrain.heights().empty() || terrain.resolution() < 2) {
        Log::error("addStaticTerrain: terrain has no height data ({}x{}), skipping collider",
            terrain.resolution(), terrain.resolution());
        return;
    }

    // Owned copy for the IK sensor's analytic heightfield clamp — the exact
    // height query a sweep over the heightfield cannot reliably offer (see
    // clampSphereTarget). Copied, not referenced: callers may pass a local.
    m_terrain.emplace(terrain);

    const size_t resolution = terrain.resolution();
    const float spacing = terrain.worldSize() / static_cast<float>(resolution - 1);

    // Bullet requires a mutable raw pointer -> keep our own copy alive.
    m_heightfieldBuffers.emplace_back(terrain.heights().begin(), terrain.heights().end());
    std::vector<float>& heights = m_heightfieldBuffers.back();

    auto shape = std::make_unique<btHeightfieldTerrainShape>(
        static_cast<int>(resolution), static_cast<int>(resolution), heights.data(),
        1.0F, terrain.minHeight(), terrain.maxHeight(),
        1 /* up axis Y */, PHY_FLOAT, false);
    shape->setLocalScaling(btVector3(spacing, 1.0F, spacing));

    // Diagnostic: verify the collider occupies the expected world volume.
    {
        btVector3 aabbMin(0, 0, 0);
        btVector3 aabbMax(0, 0, 0);
        shape->getAabb(btTransform::getIdentity(), aabbMin, aabbMax);
        Log::info("heightfield aabb: [{:.1f} .. {:.1f}] x [{:.1f} .. {:.1f}] x [{:.1f} .. {:.1f}]",
            aabbMin.x(), aabbMax.x(), aabbMin.y(), aabbMax.y(), aabbMin.z(), aabbMax.z());
    }

    btTransform groundTransform;
    groundTransform.setIdentity();
    groundTransform.setOrigin(btVector3(0.0F, (terrain.minHeight() + terrain.maxHeight()) / 2.0F, 0.0F));

    auto motionState = std::make_unique<btDefaultMotionState>(groundTransform);
    btRigidBody::btRigidBodyConstructionInfo info(0.0F, motionState.get(), shape.get(), btVector3(0, 0, 0));
    auto body = std::make_unique<btRigidBody>(info);
    body->setFriction(1.0F);

    m_world->addRigidBody(body.get());

    m_shapes.push_back(std::move(shape));
    m_motionStates.push_back(std::move(motionState));
    m_bodies.push_back(std::move(body));

    Log::info("terrain collider added: {}x{} heightfield, spacing {:.2f}", resolution, resolution, spacing);
}

btRigidBody* PhysicsWorld::spawnBody(const PhysicsBodyDesc& desc)
{
    std::unique_ptr<btCollisionShape> shape;
    switch (desc.shape) {
    case PhysicsBodyDesc::Shape::Sphere:
        shape = std::make_unique<btSphereShape>(desc.extents.x);
        break;
    case PhysicsBodyDesc::Shape::Box:
        shape = std::make_unique<btBoxShape>(btVector3(desc.extents.x, desc.extents.y, desc.extents.z));
        break;
    case PhysicsBodyDesc::Shape::Cylinder:
        shape = std::make_unique<btCylinderShape>(btVector3(desc.extents.x, desc.extents.y, desc.extents.x));
        // Bullet's default 4 cm margin on a 50 cm-radius cylinder rounds the
        // cap rim into a fillet: the first contact after a drop lands on that
        // rounded edge instead of the flat cap, so upright cylinders tip over
        // from solver noise and contacts feel detached from the visual. 1 cm
        // keeps the collision surface ~ on the mesh; setMargin() preserves the
        // with-margin size, so the collider stays exactly {radius, halfHeight}.
        static_cast<btCylinderShape*>(shape.get())->setMargin(0.01F);
        break;
    }

    btTransform start;
    start.setIdentity();
    start.setOrigin(btVector3(desc.position.x, desc.position.y, desc.position.z));

    auto motionState = std::make_unique<btDefaultMotionState>(start);
    btVector3 localInertia(0.0F, 0.0F, 0.0F);
    if (desc.mass > 0.0F) {
        shape->calculateLocalInertia(desc.mass, localInertia);
    }

    btRigidBody::btRigidBodyConstructionInfo info(desc.mass, motionState.get(), shape.get(), localInertia);
    auto body = std::make_unique<btRigidBody>(info);
    body->setLinearVelocity(btVector3(desc.initialVelocity.x, desc.initialVelocity.y, desc.initialVelocity.z));
    body->setUserIndex(static_cast<int>(desc.shape)); // shape kind for snapshot grouping

    // Contact feel per shape. Round bodies (sphere/cylinder) "flexed" forever:
    // restitution 0.3 kept micro-bouncing them off the bumpy heightfield, and
    // Bullet has no rolling friction, so a spinning ball or a tipped cylinder
    // rolled on indefinitely. Rough them up instead: friction 1.0 (the terrain
    // collider also uses 1.0 and Bullet combines friction multiplicatively, so
    // contacts run at full grip), almost no bounce, and angular damping as
    // the rolling resistance Bullet itself lacks.
    switch (desc.shape) {
    case PhysicsBodyDesc::Shape::Sphere:
    case PhysicsBodyDesc::Shape::Cylinder:
        body->setFriction(1.0F);
        body->setRestitution(0.05F);
        body->setDamping(0.0F, 0.5F); // (linear, angular) angular = rolling resistance
        break;
    case PhysicsBodyDesc::Shape::Box:
        body->setFriction(0.7F);
        body->setRestitution(0.3F);
        break;
    }

    // CCD for the props too: they spawn high (up to 15 m) and hit ~15-17 m/s
    // — 0.26-0.29 m per step, which tunnels straight through the ragdoll's
    // thin limb capsules (4-11 cm radius). The corpse bodies carry CCD
    // themselves; without it here the props sail inside the corpse instead
    // of landing on it (and through each other when stacked).
    const float minHalfExtent = desc.shape == PhysicsBodyDesc::Shape::Sphere
        ? desc.extents.x
        : desc.shape == PhysicsBodyDesc::Shape::Cylinder
        // Cylinder extents are {radius, halfHeight, unused} (the shape is
        // built as {x, y, x}): min() must skip the unused axis, else the swept
        // radius is 0, CCD stays off and fast cylinders tunnel into props.
        ? glm::min(desc.extents.x, desc.extents.y)
        : glm::min(desc.extents.x, glm::min(desc.extents.y, desc.extents.z));
    body->setCcdMotionThreshold(btScalar(0.2F)); // engage past ~12 m/s at 60 Hz
    body->setCcdSweptSphereRadius(btScalar(0.5F * minHalfExtent));

    btRigidBody* raw = body.get();
    m_world->addRigidBody(raw);

    m_shapes.push_back(std::move(shape));
    m_motionStates.push_back(std::move(motionState));
    m_bodies.push_back(std::move(body));
    return raw;
}

bool PhysicsWorld::destroyBody(btRigidBody* body)
{
    if (body == nullptr) {
        return false;
    }
    const auto it = std::find_if(m_bodies.begin(), m_bodies.end(),
        [body](const std::unique_ptr<btRigidBody>& owned) { return owned.get() == body; });
    if (it == m_bodies.end()) {
        return false; // not ours (ragdoll parts attach themselves)
    }

    m_world->removeRigidBody(body);
    // Resolve the companions BEFORE the body dies: after removal from the
    // dynamics world the body is still alive but we are about to free it.
    const auto eraseOwned = [](auto& vec, auto* ptr) {
        const auto found = std::find_if(vec.begin(), vec.end(),
            [ptr](const auto& owned) { return owned.get() == ptr; });
        if (found != vec.end()) {
            vec.erase(found);
        }
    };
    eraseOwned(m_shapes, body->getCollisionShape());
    eraseOwned(m_motionStates, body->getMotionState());
    m_bodies.erase(it); // destroys the body itself, last
    return true;
}

void PhysicsWorld::step(float deltaSeconds)
{
    constexpr int maxSubSteps = 5;
    m_world->stepSimulation(btScalar(deltaSeconds), maxSubSteps, btScalar(fixedStepTime()));
}

std::vector<PhysicsWorld::BodySnapshot> PhysicsWorld::snapshots() const
{
    std::vector<BodySnapshot> out;
    out.reserve(m_bodies.size());

    for (const auto& body : m_bodies) {
        if (body->getMass() <= 0.0F) {
            continue; // static geometry is drawn by dedicated renderers
        }
        btTransform transform;
        body->getMotionState()->getWorldTransform(transform);

        BodySnapshot snapshot;
        snapshot.shape = static_cast<PhysicsBodyDesc::Shape>(body->getUserIndex());
        const btVector3& origin = transform.getOrigin();
        snapshot.position = {origin.x(), origin.y(), origin.z()};
        const btQuaternion& rotation = transform.getRotation();
        // btQuaternion's ctor/accessors are (x, y, z, w) but glm::quat's
        // four-scalar ctor is (w, x, y, z) — feeding bt's components in bt's
        // order scrambled every snapshot rotation. Invisible on flat ground
        // (identity scrambles into a 180-degree Z turn and all three prop
        // shapes are symmetric under it), but on a slope the rendered prop is
        // arbitrarily tilted — the box/cylinder-on-a-hillside symptom.
        snapshot.rotation = {rotation.w(), rotation.x(), rotation.y(), rotation.z()};

        // Collider dimensions, read back from the live shape so the snapshot
        // cannot lie about them. getHalfExtentsWithMargin() reconstructs the
        // constructor's half-extents (Bullet embeds the collision margin
        // inside them), so this is exactly what the collider occupies.
        const btCollisionShape* collider = body->getCollisionShape();
        switch (snapshot.shape) {
        case PhysicsBodyDesc::Shape::Sphere:
            snapshot.extents = {
                static_cast<const btSphereShape*>(collider)->getRadius(), 0.0F, 0.0F};
            break;
        case PhysicsBodyDesc::Shape::Box:
        case PhysicsBodyDesc::Shape::Cylinder: {
            const btVector3 half = snapshot.shape == PhysicsBodyDesc::Shape::Box
                ? static_cast<const btBoxShape*>(collider)->getHalfExtentsWithMargin()
                : static_cast<const btCylinderShape*>(collider)->getHalfExtentsWithMargin();
            snapshot.extents = {half.x(), half.y(), half.z()};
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

    // 1) Analytic terrain clamp: sample along the segment and stop at the
    // first point that dips under the heightmap. The lift is radius- AND
    // slope-aware — a sphere resting on the surface keeps its center at
    // radius / n.y above the ground (n.y = cos of the slope), not at a fixed
    // skin: a skin-only lift sinks the ball radius - skin into the terrain
    // AND leaves the next frame's sweep starting from a penetrating center,
    // where Bullet's heightfield cast reports nothing and the burial sticks.
    // Exact against heightAt()/normalAt() — the sweep below stays only as a
    // backstop (convex casts are unreliable over heightfield polygons).
    if (m_terrain.has_value()) {
        constexpr int samples = 24;
        constexpr float skin = 0.01F;
        for (int i = 1; i <= samples; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(samples);
            const glm::vec3 p = from + (to - from) * t;
            const float ground = m_terrain->heightAt(p.x, p.z);
            const glm::vec3 normal = m_terrain->normalAt(p.x, p.z);
            const float clearance = skin + radius / glm::max(normal.y, 0.25F);
            if (p.y < ground + clearance) {
                result.position = glm::vec3{p.x, ground + clearance, p.z};
                result.hitPoint = glm::vec3{p.x, ground, p.z};
                result.hitNormal = normal;
                result.clamped = true;
                break;
            }
        }
    }

    // 2) Props (heightfield included as a backstop): sweep the hand sphere
    // from `from` toward the terrain-clamped target; the FIRST surface
    // crossed wins, whatever moves under it right now (the sweep reads live
    // body transforms, so moving props block automatically). Braced init:
    // parens would most-vexing-parse into a function declaration.
    btSphereShape sphere{btScalar(radius)};
    btTransform start;
    start.setIdentity();
    start.setOrigin(btVector3{from.x, from.y, from.z});
    btTransform end;
    end.setIdentity();
    end.setOrigin(btVector3{result.position.x, result.position.y, result.position.z});
    HandSweepCallback sweep(start.getOrigin(), end.getOrigin());
    m_world->convexSweepTest(&sphere, start, end, sweep);
    if (sweep.hasHit()) {
        const btVector3& normal = sweep.m_hitNormalWorld;
        result.hitPoint = {sweep.m_hitPointWorld.x(), sweep.m_hitPointWorld.y(), sweep.m_hitPointWorld.z()};
        result.hitNormal = {normal.x(), normal.y(), normal.z()};
        result.position = from + (result.position - from) * sweep.m_closestHitFraction;
        // The callback reports a const object; the world owns non-const
        // bodies, so peel the const for the impulse path. Statics carry no
        // impulse target (terrain / static props -> nullptr).
        btCollisionObject* object = const_cast<btCollisionObject*>(sweep.m_hitCollisionObject);
        result.body = object->isStaticObject() ? nullptr : btRigidBody::upcast(object);
        result.clamped = true;
    }

    // 3) Already-inside probe (only when nothing clamped this frame): if the
    // final position overlaps something solid, hold at `from` — the hand's
    // previous position, outside by construction. A prop that moved onto the
    // reach, or a target that landed past a face between two frames, can no
    // longer pull the hand deeper into the collider. This Bullet's
    // contactTest probes a registered-ish btCollisionObject, not a bare shape.
    if (!result.clamped) {
        btCollisionObject probeObject;
        probeObject.setCollisionShape(&sphere);
        probeObject.setWorldTransform(end);
        HandContactCallback contact;
        m_world->contactTest(&probeObject, contact);
        if (contact.hit) {
            result.position = from;
            result.clamped = true;
            result.body = nullptr; // a held hand does not punch
        }
    }

    return result;
}

} // namespace engine
