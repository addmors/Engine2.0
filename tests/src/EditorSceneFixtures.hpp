#pragma once
#include <engine/scene/SceneDocument.hpp>
#include "SceneHistory.hpp"
#include "Selection.hpp"
#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/matrix_decompose.hpp>
#include <algorithm>
#include <optional>
#include <set>
#include <functional>

namespace editor::detail
{
    inline engine::EntityDescription &entity(engine::SceneDocument &doc, engine::EntityId id)
    {
        for (auto &item : doc.entities)
        {
            if (item.id == id)
            {
                return item;
            }
        }
        throw std::runtime_error("Object no longer exists");
    }
    inline const engine::EntityDescription &entity(const engine::SceneDocument &doc, engine::EntityId id)
    {
        for (const auto &item : doc.entities)
        {
            if (item.id == id)
            {
                return item;
            }
        }
        throw std::runtime_error("Object no longer exists");
    }
    inline engine::EntityId createEntity(engine::SceneDocument &doc)
    {
        engine::EntityDescription item;
        for (const auto *type : {"Name", "Transform"})
        {
            item.components.emplace(type, engine::describe(type));
        }
        const auto id = item.id;
        doc.entities.push_back(std::move(item));
        return id;
    }
    inline std::set<engine::EntityId> subtree(const engine::SceneDocument &doc, engine::EntityId id)
    {
        std::set<engine::EntityId> ids{id};
        bool changed = true;
        while (changed)
        {
            changed = false;
            for (const auto &item : doc.entities)
            {
                if (ids.contains(item.parent))
                {
                    changed |= ids.insert(item.id).second;
                }
            }
        }
        return ids;
    }
    inline void eraseSubtree(engine::SceneDocument &doc, engine::EntityId id)
    {
        const auto ids = subtree(doc, id);
        std::erase_if(doc.entities, [&](const auto &e)
                      { return ids.contains(e.id); });
    }
    inline engine::EntityId duplicateSubtree(engine::SceneDocument &doc, engine::EntityId id)
    {
        const auto ids = subtree(doc, id);
        std::map<engine::EntityId, engine::EntityId> remap;
        for (const auto old : ids)
        {
            remap.emplace(old, engine::EntityId::generate());
        }
        std::vector<engine::EntityDescription> copies;
        for (auto item : doc.entities)
        {
            if (ids.contains(item.id))
            {
                item.id = remap.at(item.id);
                if (remap.contains(item.parent))
                {
                    item.parent = remap.at(item.parent);
                }
                copies.push_back(std::move(item));
            }
        }
        doc.entities.insert(doc.entities.end(), copies.begin(), copies.end());
        return remap.at(id);
    }
    inline void reparent(engine::SceneDocument &doc, engine::EntityId id, engine::EntityId parent)
    {
        auto scene = engine::instantiate(doc.entities);
        SceneHistory history;
        history.attach(scene.get());
        history.reparent(doc, id, parent);
    }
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

// Expected-document helpers used only by CPU tests.
inline engine::SceneDocument applyGroupTransform(const engine::SceneDocument& doc,
    const std::vector<engine::EntityId>& ids, const glm::mat4& delta) {
    auto changes = groupTransformChanges(doc, ids, delta);
    auto candidate = doc;
    for (auto &item : changes) { entity(candidate, item.id) = std::move(item); }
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
