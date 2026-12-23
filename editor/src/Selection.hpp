#pragma once
#include <engine/scene/SceneDocument.hpp>
#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/matrix_decompose.hpp>
#include <algorithm>
#include <set>
#include <cmath>
#include <span>

namespace editor::detail {
struct Selection {
    std::vector<engine::EntityId> ids;
    engine::EntityId active;
    bool contains(engine::EntityId id) const { return std::ranges::find(ids, id) != ids.end(); }
    void clear() { ids.clear(); active = {}; }
    void single(engine::EntityId id) { clear(); if (id) { ids.push_back(id); active = id; } }
    void click(engine::EntityId id, bool additive) {
        if (!additive) { single(id); return; }
        if (!id) { return; }
        if (contains(id)) {
            std::erase(ids, id);
            if (active == id) { active = ids.empty() ? engine::EntityId{} : ids.back(); }
        } else { ids.push_back(id); active = id; }
    }
    void prune(const engine::SceneDocument& doc) {
        std::erase_if(ids, [&](auto id) { return std::ranges::find(doc.entities, id, &engine::EntityDescription::id) == doc.entities.end(); });
        if (!contains(active)) { active = ids.empty() ? engine::EntityId{} : ids.back(); }
    }
};

inline const engine::EntityDescription *findEntity(const engine::SceneDocument &document, engine::EntityId id) {
    const auto found = std::ranges::find(document.entities, id, &engine::EntityDescription::id);
    return found == document.entities.end() ? nullptr : &*found;
}
inline const engine::EntityDescription &requireEntity(const engine::SceneDocument &document, engine::EntityId id) {
    const auto *item = findEntity(document, id);
    if (!item) { throw std::runtime_error("Object no longer exists"); }
    return *item;
}
inline glm::mat4 worldMatrix(const engine::SceneDocument &document, const engine::EntityDescription &entity) {
    glm::mat4 result{1};
    std::set<engine::EntityId> visited;
    const auto *current = &entity;
    while (current) {
        const auto &object = *current;
        if (!visited.insert(object.id).second) { throw std::runtime_error("Hierarchy cycle"); }
        if (const auto found = object.components.find("Transform"); found != object.components.end()) {
            const auto &t = found->second;
            engine::Transform transform;
            transform.setPosition(std::get<glm::vec3>(engine::property(t, "position")));
            transform.setEulerRotation(std::get<glm::vec3>(engine::property(t, "rotation")));
            transform.setScale(std::get<glm::vec3>(engine::property(t, "scale")));
            result = transform.modelMatrix() * result;
        }
        current = object.parent ? &requireEntity(document, object.parent) : nullptr;
    }
    return result;
}
inline glm::mat4 worldMatrix(const engine::SceneDocument &document, engine::EntityId id) {
    return id ? worldMatrix(document, requireEntity(document, id)) : glm::mat4{1};
}
inline std::vector<engine::EntityDescription> groupTransformChanges(const engine::SceneDocument &document,
    std::span<const engine::EntityId> ids, const glm::mat4 &delta) {
    const std::set<engine::EntityId> selected(ids.begin(), ids.end());
    std::vector<engine::EntityDescription> changes;
    for (auto id : selected) {
        auto object = requireEntity(document, id);
        if (!object.components.contains("Transform")) { continue; }
        auto ancestor = object.parent;
        bool inherited = false;
        while (ancestor) {
            if (selected.contains(ancestor) && requireEntity(document, ancestor).components.contains("Transform")) {
                inherited = true; break;
            }
            ancestor = requireEntity(document, ancestor).parent;
        }
        if (inherited) { continue; }
        const auto parentWorld = worldMatrix(document, object.parent);
        if (std::abs(glm::determinant(parentWorld)) < 1e-8F) { throw std::runtime_error("Gizmo parent transform is singular"); }
        const auto local = glm::inverse(parentWorld) * delta * worldMatrix(document, object);
        glm::vec3 scale, translation, skew; glm::quat rotation; glm::vec4 perspective;
        if (!glm::decompose(local, scale, rotation, translation, skew, perspective)
            || glm::length(skew) > 0.0001F) { throw std::runtime_error("Group gizmo would introduce shear"); }
        for (int column = 0; column < 4; ++column) {
            for (int row = 0; row < 4; ++row) {
                if (!std::isfinite(local[column][row])) { throw std::runtime_error("Group gizmo produced a non-finite transform"); }
            }
        }
        auto &transform = object.components.at("Transform");
        engine::setProperty(transform, "position", translation);
        engine::setProperty(transform, "rotation", glm::degrees(glm::eulerAngles(rotation)));
        engine::setProperty(transform, "scale", scale);
        changes.push_back(std::move(object));
    }
    return changes;
}

}
