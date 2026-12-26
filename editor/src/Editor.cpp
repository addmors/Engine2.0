#include "Editor.hpp"
#include "EditorStyle.hpp"
#include <engine/core/Log.hpp>
#include <utility>

namespace editor
{
    using detail::Command;
    using enum detail::Panel;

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
                       [this] { m_document.deleteSelection(m_selection); },
                       [this] { m_playRequested = true; }}),
          m_dialogs({[this] { m_document.save(); }, [this] { m_document.newScene(); }, [this] { m_quitting = true; },
                     [this](const auto &file) { m_document.saveAs(file); },
                     [this](const auto &file) { m_document.openScene(file); },
                     [this](const auto &file) {
                         m_workspace.settings().save();
                         m_document.openProject(file);
                         m_assets.reset();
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
          m_inspector(editCallbacks(), [this](const engine::AssetId &id) {
              m_assets.select(m_document, id);
              m_workspace.settings().visible[Viewport] = true;
          })
    {
        m_document.m_onMessage = [this](const auto &text) { message(text); };
        m_document.m_onChanged = [this] { m_selection.prune(m_document.data()); };
        m_document.m_onReset = [this] {
            m_selection.clear();
            m_assets.closeMaterial();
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
                m_viewport.height(),
                bool(m_assets.selectedMaterial())};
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

    void Editor::stopGame()
    {
        m_game.reset();
        m_host.input().resetState();
    }

    void Editor::gameFrame()
    {
        bool stop = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (ImGui::BeginMainMenuBar())
        {
            ImGui::TextUnformatted("GAME");
            if (ImGui::Button(m_game->paused() ? "Resume" : "Pause"))
            {
                m_game->pause(!m_game->paused());
                m_host.input().resetState();
            }
            ImGui::BeginDisabled(!m_game->paused());
            if (ImGui::Button("Step")) { m_game->step(); }
            ImGui::EndDisabled();
            if (ImGui::Button("Stop")) { stop = true; }
            ImGui::TextDisabled("Esc to stop  |  Editing and Undo locked");
            ImGui::EndMainMenuBar();
        }
        ImGui::DockSpaceOverViewport(ImGui::GetID("CandyWorkspace"), ImGui::GetMainViewport(),
                                     ImGuiDockNodeFlags_KeepAliveOnly);
        m_viewport.drawGame(m_host.input(), m_game->paused());
        if (!stop) { m_game->advance(ImGui::GetIO().DeltaTime); }
        m_viewport.render(m_game->instance(), {}, nullptr, true);
        m_renderer.renderUi(m_ui);
        if (stop) { stopGame(); }
    }

    void Editor::frame()
    {
        m_selection.prune(m_document.data());
        m_ui.beginFrame();
        if (m_game) { gameFrame(); return; }
        m_viewport.beginFrame();
        m_workspace.draw(workspaceState());
        auto &visible = m_workspace.settings().visible;
        m_assets.draw(visible[Assets], bool(m_assets.selectedMaterial()), m_document,
                      [this](const auto &text) { message(text); });
        if (m_assets.selectedMaterial())
        {
            visible[Viewport] = true;
            visible[Inspector] = true;
            m_assets.drawMaterial(m_document);
        }
        else
        {
            m_inspector.draw(visible[Inspector], m_document.data(), m_document.assets(), m_selection);
        }
        const bool editingMaterial = bool(m_assets.selectedMaterial());
        m_hierarchy.draw(visible[Hierarchy], editingMaterial, m_document.data(), m_selection);
        m_console.draw(visible[Console], editingMaterial);
        m_viewport.draw(visible[Viewport], m_document, m_selection, m_assets);
        m_dialogs.draw(dialogContext());
        m_document.flushEdits(ImGui::IsAnyItemActive() || m_viewport.manipulating());
        const auto material = m_assets.selectedMaterial() && visible[Viewport]
            ? std::optional{m_assets.materialPreview(m_document)} : std::nullopt;
        m_viewport.render(m_document.scene(), m_selection, material ? &*material : nullptr);
        m_renderer.renderUi(m_ui);
    }

    int Editor::run(unsigned frameLimit)
    {
        const auto frames = m_host.run({
            .closeRequested = [this] { stopGame(); request(Command::Exit); },
            .update = [this] { execute(); return !m_quitting; },
            .suspended = [this] { m_viewport.cancelCameraDrag(); m_host.input().resetState(); },
            .frame = [this] { frame(); },
            .afterPresent = [this] {
                if (!std::exchange(m_playRequested, false)) { return; }
                try
                {
                    m_game = m_document.play();
                    m_host.input().resetState();
                    m_viewport.startGame();
                }
                catch (const std::exception &error) { message(error.what()); }
            }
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
