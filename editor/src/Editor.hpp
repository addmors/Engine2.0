#pragma once
#include "EditorAssets.hpp"
#include "EditorConsole.hpp"
#include "EditorDialogs.hpp"
#include "EditorDocument.hpp"
#include "EditorHierarchy.hpp"
#include "EditorInspector.hpp"
#include "EditorViewport.hpp"
#include "EditorWorkspace.hpp"
#include <engine/application/ApplicationHost.hpp>

namespace editor
{
    class Editor
    {
    public:
        Editor(engine::ApplicationHost &host,
               const engine::ProjectContext &project);
        Editor(const Editor &) = delete;
        Editor &operator=(const Editor &) = delete;
        int run(unsigned frameLimit);

    private:
        detail::EditorEdits editCallbacks();
        detail::EditorDialogs::Context dialogContext() const;
        detail::EditorWorkspace::State workspaceState() const;
        void request(detail::Command command);
        void execute();
        void frame();
        void gameFrame();
        void stopGame();
        void message(const std::string &text);

        engine::ApplicationHost &m_host;
        engine::Window &m_window;
        engine::Ui &m_ui;
        engine::SceneRenderer &m_renderer;
        detail::Selection m_selection;
        detail::EditorDocument m_document;
        detail::EditorViewport m_viewport;
        std::unique_ptr<engine::RuntimeWorld> m_game;
        bool m_playRequested = false;
        detail::EditorWorkspace m_workspace;
        detail::EditorDialogs m_dialogs;
        detail::EditorHierarchy m_hierarchy;
        detail::EditorInspector m_inspector;
        detail::EditorAssets m_assets;
        detail::EditorConsole m_console;
        bool m_quitting = false;
    };

    int run(engine::ApplicationHost &, const engine::ProjectContext &, unsigned frameLimit);
}
