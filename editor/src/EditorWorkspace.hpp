#pragma once
#include "EditorEvents.hpp"
#include "WorkspaceSettings.hpp"

namespace editor::detail
{
    class EditorWorkspace
    {
    public:
        struct State
        {
            std::string projectName, sceneName;
            bool dirty = false, canUndo = false, canRedo = false;
            bool hasSelection = false, manipulating = false, openGl = false;
            size_t objectCount = 0, assetCount = 0;
            int width = 0, height = 0;
            bool editingMaterial = false;
        };
        struct Callbacks
        {
            std::function<void(Command)> command;
            std::function<void()> undo, redo;
            std::function<void(const std::string &)> create;
            std::function<void()> duplicate, erase, play;
        };
        explicit EditorWorkspace(Callbacks callbacks) : m_callbacks(std::move(callbacks))
        {
        }
        Settings &settings()
        {
            return m_settings;
        }
        const Settings &settings() const
        {
            return m_settings;
        }
        ImGuiID draw(const State &state);

    private:
        void defaultLayout(ImGuiID dock, const ImVec2 &size);
        void menu(const State &state);
        void bars(const State &state);
        Settings m_settings;
        Callbacks m_callbacks;
    };
}
