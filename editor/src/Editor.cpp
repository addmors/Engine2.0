#include "Editor.hpp"
#include "EditorStyle.hpp"
#include <engine/core/Log.hpp>

namespace editor
{
    using detail::Command;

    Editor::Editor(engine::ApplicationHost &host,
                   const engine::ProjectContext &project)
        : m_host(host), m_window(host.window()), m_ui(host.ui()), m_renderer(host.sceneRenderer()),
          m_document(project, host.sceneRenderer()),
          m_viewport(host.window(), host.sceneRenderer(),
                     {editCallbacks(), [this](auto id, bool additive) { m_selection.click(id, additive); }}),
          m_workspace({[this](Command command) { request(command); },
                       [this] { m_document.undo(); }, [this] { m_document.redo(); },
                       [this](const std::string &shape) { m_document.create(m_selection, shape); },
                       [this] { m_document.duplicateSelection(m_selection); },
                       [this] { m_document.deleteSelection(m_selection); }}),
          m_dialogs({[this] { m_document.save(); }, [this] { m_document.newScene(); }, [this] { m_quitting = true; },
                     [this](const auto &file) { m_document.saveAs(file); },
                     [this](const auto &file) { m_document.openScene(file); },
                     [this](const auto &file) {
                         m_workspace.settings().save();
                         m_document.openProject(file);
                         m_workspace.settings().load(m_document.project().cacheRoot);
                         ImGui::ClearIniSettings();
                         m_workspace.settings().reset = true;
                     },
                     [this](const auto &text) { message(text); }}),
          m_hierarchy({[this](auto id, bool additive) { m_selection.click(id, additive); },
                       [this](auto child, auto parent) {
                           m_document.reparent(child, parent);
                       },
                       [this](const std::string &shape) { m_document.create(m_selection, shape); }}),
          m_inspector(editCallbacks())
    {
        m_document.m_onMessage = [this](const auto &text) { message(text); };
        m_document.m_onChanged = [this] { m_selection.prune(m_document.data()); };
        m_document.m_onReset = [this] {
            m_selection.clear();
            m_viewport.stop();
        };
        detail::applyEditorStyle();
        ImGui::GetIO().IniFilename = nullptr;
        m_workspace.settings().load(project.cacheRoot);
        m_workspace.settings().reset = true;
        message("Opened project: " + project.name);
    }

    detail::EditorEdits Editor::editCallbacks()
    {
        return {[this](auto id, auto component) { m_document.addComponent(id, std::move(component)); },
                [this](auto id, auto type) { m_document.removeComponent(id, std::move(type)); },
                [this](auto id, auto component) { m_document.setComponent(id, std::move(component)); },
                [this](auto id, auto parent) { m_document.reparent(id, parent); },
                [this] { m_document.beginEdit(); }, [this] { m_document.endEdit(); },
                [this](const auto &text) { message(text); }};
    }

    detail::EditorDialogs::Context Editor::dialogContext() const
    {
        return {m_document.file(), m_document.project().file, m_document.project().startupScene, m_document.modified()};
    }

    detail::EditorWorkspace::State Editor::workspaceState() const
    {
        return {m_document.project().name,
                m_document.data().name,
                m_document.modified(),
                m_document.canUndo(),
                m_document.canRedo(),
                bool(m_selection.active),
                m_viewport.manipulating(),
                m_renderer.viewportFlipped(),
                m_document.data().entities.size(),
                m_document.assets().records().size(),
                m_viewport.width(),
                m_viewport.height()};
    }

    void Editor::message(const std::string &text)
    {
        m_console.push(text);
    }
    void Editor::request(Command command)
    {
        m_dialogs.request(command, m_document.modified());
    }
    void Editor::execute()
    {
        m_dialogs.execute(dialogContext());
    }

    void Editor::frame()
    {
        m_selection.prune(m_document.data());
        m_ui.beginFrame();
        m_viewport.beginFrame();
        m_workspace.draw(workspaceState());
        auto &visible = m_workspace.settings().visible;
        m_hierarchy.draw(visible[1], m_document.data(), m_selection);
        m_inspector.draw(visible[2], m_document.data(), m_document.assets(), m_selection);
        m_assets.draw(visible[3], m_document.assets());
        m_console.draw(visible[4]);
        m_viewport.draw(visible[0], m_document.data(), m_selection);
        m_dialogs.draw(dialogContext());
        m_document.flushEdits(ImGui::IsAnyItemActive() || m_viewport.manipulating());
        m_viewport.render(m_document.scene(), m_selection);
        m_renderer.renderUi(m_ui);
    }

    int Editor::run(unsigned frameLimit)
    {
        const auto frames = m_host.run({
            .closeRequested = [this] { request(Command::Exit); },
            .update = [this] { execute(); return !m_quitting; },
            .suspended = [this] { m_viewport.cancelCameraDrag(); },
            .frame = [this] { frame(); }
        }, frameLimit);
        try
        {
            m_workspace.settings().save();
        }
        catch (const std::exception &error)
        {
            engine::Log::error("{}", error.what());
        }
        engine::Log::info("Editor closed after {} frames", frames);
        return 0;
    }

    int run(engine::ApplicationHost &host, const engine::ProjectContext &project,
            unsigned frameLimit)
    {
        Editor editor{host, project};
        return editor.run(frameLimit);
    }
}
