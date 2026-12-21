#pragma once
#include <engine/scene/SceneDocument.hpp>
#include <functional>
#include <string>

namespace editor::detail
{
    using DocumentEdit = std::function<void(engine::SceneDocument &)>;

    // Installed by Editor. Components emit edits without knowing their consumers.
    // The change callback consumes its operation synchronously; replace owns its candidate.
    struct EditorEdits
    {
        std::function<void(DocumentEdit)> change;
        std::function<void(engine::SceneDocument)> replace;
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
