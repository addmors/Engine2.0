#include "engine/scene/systems/TransformSystem.hpp"

#include "engine/scene/Components.hpp"
#include "engine/scene/Descriptions.hpp"
#include "engine/physics/Components.hpp"
#include "engine/physics/ShapeVisuals.hpp"

namespace engine {
namespace {

// Prepends `child` to `parent`'s intrusive child list.
void pushChild(entt::registry& registry, const entt::entity parent, const entt::entity child)
{
    Hierarchy& parentHierarchy = registry.get_or_emplace<Hierarchy>(parent);
    Hierarchy& childHierarchy = registry.get_or_emplace<Hierarchy>(child);

    childHierarchy.prev = entt::null;
    childHierarchy.next = parentHierarchy.firstChild;
    if (parentHierarchy.firstChild != entt::null) {
        if (Hierarchy* first = registry.try_get<Hierarchy>(parentHierarchy.firstChild)) {
            first->prev = child;
        }
    }
    parentHierarchy.firstChild = child;
}

void updateSubtree(entt::registry& registry, const entt::entity entity, const glm::mat4& parentWorld)
{
    const Transform* transform = registry.try_get<Transform>(entity);
    WorldTransform* world = registry.try_get<WorldTransform>(entity);

    glm::mat4 ownWorld = parentWorld;
    if (transform != nullptr) {
        ownWorld *= transform->modelMatrix();
    }
    if (world != nullptr) {
        world->matrix = ownWorld;
    }

    const Hierarchy* hierarchy = registry.try_get<Hierarchy>(entity);
    if (hierarchy == nullptr) {
        return;
    }
    for (entt::entity child = hierarchy->firstChild; child != entt::null;) {
        // The child list can change while recursing (a system may add or
        // remove nodes), so the successor is read before descending.
        const Hierarchy* childHierarchy = registry.try_get<Hierarchy>(child);
        const entt::entity next = childHierarchy != nullptr ? childHierarchy->next : entt::null;
        updateSubtree(registry, child, ownWorld);
        child = next;
    }
}

} // namespace

glm::mat4 worldMatrix(const entt::registry& registry, entt::entity entity)
{
    glm::mat4 result{1.0F};
    // Fit only the primitive itself. Children inherit the pose, not the mesh size.
    if (entity != entt::null && registry.all_of<RigidBody, AssetRef<PrimitiveAsset>>(entity)) {
        const auto& body = registry.get<RigidBody>(entity);
        result = shapeInstanceScale(body.shape, body.extents);
    }
    while (entity != entt::null) {
        const auto* transform = registry.try_get<Transform>(entity);
        const auto* hierarchy = registry.try_get<Hierarchy>(entity);
        // Physics and gameplay systems own these root matrices independently of authoring.
        if ((!hierarchy || hierarchy->parent == entt::null)
            && (registry.all_of<RigidBody>(entity)
            || (!transform && !registry.all_of<EntityDescription>(entity)))) {
            if (const auto* world = registry.try_get<WorldTransform>(entity)) {
                return world->matrix * result;
            }
        }
        if (transform) { result = transform->modelMatrix() * result; }
        entity = hierarchy ? hierarchy->parent : entt::null;
    }
    return result;
}

void attachToParent(entt::registry& registry, const entt::entity child, const entt::entity parent)
{
    if (Hierarchy* childHierarchy = registry.try_get<Hierarchy>(child); childHierarchy != nullptr) {
        detachFromParent(registry, child, *childHierarchy);
    } else {
        (void)registry.emplace<Hierarchy>(child);
    }

    auto& detached = registry.get<Hierarchy>(child);
    detached.parent = detached.prev = detached.next = entt::null;

    if (parent == entt::null) {
        return;
    }
    registry.get_or_emplace<Hierarchy>(child).parent = parent;
    pushChild(registry, parent, child);
}

void detachFromParent(entt::registry& registry, const entt::entity child, const Hierarchy& hierarchy)
{
    if (hierarchy.parent != entt::null) {
        if (Hierarchy* parentHierarchy = registry.try_get<Hierarchy>(hierarchy.parent);
            parentHierarchy != nullptr && parentHierarchy->firstChild == child) {
            parentHierarchy->firstChild = hierarchy.next;
        }
    }
    if (hierarchy.prev != entt::null) {
        if (Hierarchy* prev = registry.try_get<Hierarchy>(hierarchy.prev)) {
            prev->next = hierarchy.next;
        }
    }
    if (hierarchy.next != entt::null) {
        if (Hierarchy* next = registry.try_get<Hierarchy>(hierarchy.next)) {
            next->prev = hierarchy.prev;
        }
    }
}

void updateWorldTransforms(entt::registry& registry)
{
    const auto view = registry.view<Hierarchy>();
    for (const entt::entity entity : view) {
        const Hierarchy* hierarchy = registry.try_get<Hierarchy>(entity);
        if (hierarchy != nullptr && hierarchy->parent != entt::null) {
            continue;
        }
        updateSubtree(registry, entity, glm::mat4{1.0F});
    }
    for (const auto entity : registry.view<Transform, WorldTransform>(entt::exclude<Hierarchy>)) {
        registry.get<WorldTransform>(entity).matrix = registry.get<Transform>(entity).modelMatrix();
    }
}

void updateWorldTransformSubtree(entt::registry& registry, const entt::entity entity)
{
    const auto* hierarchy = registry.try_get<Hierarchy>(entity);
    const auto parentWorld = hierarchy ? worldMatrix(registry, hierarchy->parent) : glm::mat4{1.0F};
    updateSubtree(registry, entity, parentWorld);
}

} // namespace engine
