#pragma once
#include "SceneCommands.hpp"
#include <cmath>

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

inline std::vector<engine::EntityId> selectionRoots(const engine::SceneDocument& doc,
    const std::vector<engine::EntityId>& ids) {
    const std::set<engine::EntityId> selected(ids.begin(), ids.end());
    std::vector<engine::EntityId> roots;
    for (auto id : selected) {
        auto parent = entity(doc, id).parent;
        bool inherited = false;
        while (parent) {
            if (selected.contains(parent)) { inherited = true; break; }
            parent = entity(doc, parent).parent;
        }
        if (!inherited) { roots.push_back(id); }
    }
    return roots;
}

// Apply the same world-space delta to selected hierarchy roots exactly once.
inline engine::SceneDocument applyGroupTransform(const engine::SceneDocument& doc,
    const std::vector<engine::EntityId>& ids, const glm::mat4& delta) {
    auto candidate = doc;
    for (const auto id : selectionRoots(doc, ids)) {
        const auto& object = entity(doc, id);
        const auto parentWorld = worldMatrix(doc, object.parent);
        if (std::abs(glm::determinant(parentWorld)) < 1e-8F) { throw std::runtime_error("Gizmo parent transform is singular"); }
        const auto local = glm::inverse(parentWorld) * delta * worldMatrix(doc, id);
        glm::vec3 scale, translation, skew; glm::quat rotation; glm::vec4 perspective;
        if (!glm::decompose(local, scale, rotation, translation, skew, perspective)
            || glm::length(skew) > 0.0001F) { throw std::runtime_error("Group gizmo would introduce shear"); }
        for (int column = 0; column < 4; ++column) {
            for (int row = 0; row < 4; ++row) {
                if (!std::isfinite(local[column][row])) { throw std::runtime_error("Group gizmo produced a non-finite transform"); }
            }
        }
        auto& transform = entity(candidate, id).components.at("Transform");
        engine::setProperty(transform, "position", translation);
        engine::setProperty(transform, "rotation", glm::degrees(glm::eulerAngles(rotation)));
        engine::setProperty(transform, "scale", scale);
    }
    engine::validate(candidate.entities);
    return candidate;
}
inline engine::SceneDocument transformSelection(const engine::SceneDocument& doc,
    const std::vector<engine::EntityId>& ids, engine::EntityId anchor, const glm::mat4& manipulated) {
    const auto original = worldMatrix(doc, anchor);
    if (std::abs(glm::determinant(original)) < 1e-8F) { throw std::runtime_error("Gizmo anchor transform is singular"); }
    return applyGroupTransform(doc, ids, manipulated * glm::inverse(original));
}
}
