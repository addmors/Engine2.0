#pragma once
#include <engine/scene/SceneDocument.hpp>
#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/matrix_decompose.hpp>
#include <algorithm>
#include <optional>
#include <set>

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
    inline glm::mat4 worldMatrix(const engine::SceneDocument &doc, engine::EntityId id)
    {
        glm::mat4 result{1};
        std::set<engine::EntityId> visited;
        while (id)
        {
            if (!visited.insert(id).second)
            {
                throw std::runtime_error("Hierarchy cycle");
            }
            const auto it = std::ranges::find(doc.entities, id, &engine::EntityDescription::id);
            if (it == doc.entities.end())
            {
                throw std::runtime_error("Missing parent");
            }
            const auto &t = it->components.at("Transform");
            engine::Transform transform;
            transform.setPosition(std::get<glm::vec3>(engine::property(t, "position")));
            transform.setEulerRotation(std::get<glm::vec3>(engine::property(t, "rotation")));
            transform.setScale(std::get<glm::vec3>(engine::property(t, "scale")));
            transform.computeModelMatrix();
            result = transform.modelMatrix() * result;
            id = it->parent;
        }
        return result;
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
        if (subtree(doc, id).contains(parent))
        {
            throw std::runtime_error("Parent would create a cycle");
        }
        const auto local = glm::inverse(worldMatrix(doc, parent)) * worldMatrix(doc, id);
        glm::vec3 scale, translation, skew;
        glm::quat rotation;
        glm::vec4 perspective;
        if (!glm::decompose(local, scale, rotation, translation, skew, perspective) || glm::length(skew) > 0.0001F)
        {
            throw std::runtime_error("Reparenting would introduce shear");
        }
        auto candidate = doc;
        auto &object = entity(candidate, id);
        object.parent = parent;
        auto &t = object.components.at("Transform");
        engine::setProperty(t, "position", translation);
        engine::setProperty(t, "rotation", glm::degrees(glm::eulerAngles(rotation)));
        engine::setProperty(t, "scale", scale);
        engine::validate(candidate.entities);
        doc = std::move(candidate);
    }
    class SceneHistory
    {
        std::vector<engine::SceneDocument> past, future;
        std::optional<engine::SceneDocument> start;

    public:
        bool canUndo() const { return !past.empty(); }
        bool canRedo() const { return !future.empty(); }
        void clear()
        {
            past.clear();
            future.clear();
            start.reset();
        }
        void begin(const engine::SceneDocument &doc)
        {
            if (!start)
            {
                start = doc;
            }
        }
        void commit(const engine::SceneDocument &doc)
        {
            if (start && *start != doc)
            {
                past.push_back(*start);
                future.clear();
            }
            start.reset();
        }
        void cancel(engine::SceneDocument &doc)
        {
            if (start)
            {
                doc = *start;
                start.reset();
            }
        }
        void apply(engine::SceneDocument &doc, engine::SceneDocument candidate)
        {
            engine::validate(candidate.entities);
            if (candidate == doc)
            {
                return;
            }
            if (!start)
            {
                past.push_back(doc);
                future.clear();
            }
            doc = std::move(candidate);
        }
        void undo(engine::SceneDocument &doc)
        {
            commit(doc);
            if (canUndo())
            {
                future.push_back(doc);
                doc = std::move(past.back());
                past.pop_back();
            }
        }
        void redo(engine::SceneDocument &doc)
        {
            commit(doc);
            if (canRedo())
            {
                past.push_back(doc);
                doc = std::move(future.back());
                future.pop_back();
            }
        }
    };
}
