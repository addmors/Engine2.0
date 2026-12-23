#pragma once
#include <engine/scene/SceneDocument.hpp>
#include <functional>
#include <string>

namespace editor::detail
{
    // Installed by Editor. Components emit edits without knowing their consumers.
    // Explicit component operations are applied after UI traversal.
    struct EditorEdits
    {
        std::function<void(engine::EntityId, engine::ComponentDescription)> addComponent;
        std::function<void(engine::EntityId, std::string)> removeComponent;
        std::function<void(engine::EntityId, engine::ComponentDescription)> setComponent;
        std::function<void(engine::EntityId, engine::EntityId)> reparent;
        std::function<void()> begin;
        std::function<void()> end;
        std::function<void(const std::string &)> message;
    };

    enum class Command
    {
        None,
        New,
        Open,
        Project,
        Save,
        SaveAs,
        Exit
    };

    inline std::string entityName(const engine::EntityDescription &entity)
    {
        const auto found = entity.components.find("Name");
        return found == entity.components.end() ? entity.id.value.string()
                                                : std::get<std::string>(engine::property(found->second, "value"));
    }
}
