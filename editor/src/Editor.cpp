#include "Editor.hpp"
#include "EditorStyle.hpp"
#include <engine/core/Log.hpp>

namespace editor
{
    using detail::Command;

    Editor::Editor(engine::ApplicationHost &host,
                   const engine::ProjectContext &project)
        : m_host(host), m_window(host.window()), m_ui(host.ui()), m_renderer(host.renderer()),
          m_document(project, host.renderer()),
          m_viewport(host.window(), host.renderer(),
                     {editCallbacks(), [this](auto id, bool additive) { m_selection.click(id, additive); }}),
          m_workspace({[this](Command command) { request(command); }, [this](bool redo) { m_document.travel(redo); },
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
                           m_document.change([=](auto &doc) { detail::reparent(doc, child, parent); });
                       },
                       [this](const std::string &shape) { m_document.create(m_selection, shape); }}),
          m_inspector(editCallbacks()),
          m_verification({[this](Command command) { request(command); }, [this] { execute(); },
                          [this] { return m_quitting; }, editCallbacks()})
    {
        m_document.onMessage = [this](const auto &text) { message(text); };
        m_document.onPublished = [this](const auto &document) { m_selection.prune(document); };
        m_document.onReset = [this] {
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
        return {[this](detail::DocumentEdit edit) { m_document.change(std::move(edit)); },
                [this](engine::SceneDocument candidate) { m_document.replace(std::move(candidate)); },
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
        const auto dock = m_workspace.draw(workspaceState());
        m_verification.beforeFrame(dock, m_window, m_document, m_selection, m_viewport, m_workspace, m_dialogs);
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
        m_verification.afterRender(m_renderer);
    }

    int Editor::run(unsigned frameLimit, bool verify)
    {
        if (verify)
        {
            m_verification.start(m_renderer.viewportFlipped(), m_workspace);
            frameLimit = 36;
        }
        const auto frames = m_host.run({
            .closeRequested = [this] { request(Command::Exit); },
            .update = [this] { execute(); return !m_quitting; },
            .beforeFrame = [this] { return m_verification.beforeTick(m_window); },
            .suspended = [this] { m_viewport.cancelCameraDrag(); },
            .frame = [this] { frame(); },
            .afterPresent = [this] { m_verification.afterPresent(m_document, m_viewport); }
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
        if (m_verification.enabled())
        {
            engine::Log::info(
                "Editor UI verification passed: docking, hide/restore, resize, persistence, reset, document unchanged");
        }
        return 0;
    }

    int run(engine::ApplicationHost &host, const engine::ProjectContext &project,
            unsigned frameLimit, bool verify)
    {
        Editor editor{host, project};
        return editor.run(frameLimit, verify);
    }
}
