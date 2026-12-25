#pragma once
#include "Selection.hpp"
#include <functional>

namespace editor::detail
{
    class EditorHierarchy
    {
    public:
        struct Callbacks
        {
            std::function<void(engine::EntityId, bool)> select;
            std::function<void(engine::EntityId, engine::EntityId)> reparent;
            std::function<void(const std::string &)> create;
        };
        explicit EditorHierarchy(Callbacks callbacks) : m_callbacks(std::move(callbacks))
        {
        }
        void draw(bool &visible, bool locked, const engine::SceneDocument &document, const Selection &selection);

    private:
        void createMenu();
        void tree(const engine::SceneDocument &document, const Selection &selection, engine::EntityId parent = {});
        Callbacks m_callbacks;
    };
}
