#include "EditorVerification.hpp"
#include "EditorDocument.hpp"
#include "EditorViewport.hpp"
#include "EditorWorkspace.hpp"
#include "EditorDialogs.hpp"
#include "EditorStyle.hpp"
#include <algorithm>
#include <engine/core/Log.hpp>

namespace editor::detail
{
    void EditorVerification::start(bool openGl, EditorWorkspace &workspace)
    {
        m_enabled = true;
        captureRoot = openGl ? "artifacts/imguizmo/gl" : "artifacts/imguizmo/vulkan";
        std::filesystem::create_directories(captureRoot);
        workspace.settings().load(std::filesystem::absolute(captureRoot) / "cache");
        workspace.settings().reset = true;
        ImGui::ClearIniSettings();
    }

    bool EditorVerification::beforeTick(engine::Window &window)
    {
        if (!m_enabled || verifyFrame != 21 || minimizePhase >= 2) { return true; }
        if (minimizePhase == 0)
        {
            glfwIconifyWindow(window.handle());
            minimizePhase = 1;
        }
        else
        {
            if (!glfwGetWindowAttrib(window.handle(), GLFW_ICONIFIED))
            {
                throw std::runtime_error("Window did not minimize");
            }
            glfwRestoreWindow(window.handle());
            minimizePhase = 2;
            engine::Log::info("Editor verification: native minimize/restore; no rendering while minimized");
        }
        return false;
    }

    void EditorVerification::afterRender(engine::Renderer &renderer) const
    {
        if (m_enabled && (verifyFrame == 4 || verifyFrame == 11 || verifyFrame == 15 || verifyFrame == 31))
        {
            if (!renderer.saveScreenshot(captureRoot + "/layout-" + std::to_string(verifyFrame) + ".png"))
            {
                throw std::runtime_error("Editor screenshot failed");
            }
        }
    }

    void EditorVerification::afterPresent(const EditorDocument &document, const EditorViewport &viewport)
    {
        if (!m_enabled)
        {
            return;
        }
        if ((verifyFrame == 16 || verifyFrame == 17) && (viewport.width() || viewport.height()))
        {
            throw std::runtime_error("Hidden viewport must have no render extent");
        }
        if (document.modified())
        {
            throw std::runtime_error("Workspace changes modified the scene");
        }
        ++verifyFrame;
    }

    void EditorVerification::beforeFrame(ImGuiID dock, engine::Window &window, EditorDocument &document,
                                         Selection &selection, EditorViewport &viewport, EditorWorkspace &workspace,
                                         EditorDialogs &dialogs)
    {
        auto &settings = workspace.settings();
        if (m_enabled)
        {
            if (verifyFrame == 8)
            {
                const auto *hierarchyWindow = ImGui::FindWindowByName(panels[1]);
                const auto *assetsWindow = ImGui::FindWindowByName(panels[3]);
                if (!hierarchyWindow || !assetsWindow || !hierarchyWindow->DockId || !assetsWindow->DockId)
                {
                    throw std::runtime_error("Default docking missing");
                }
                ImGuiID remaining = hierarchyWindow->DockId;
                const auto extra = ImGui::DockBuilderSplitNode(remaining, ImGuiDir_Down, 0.45F, nullptr, &remaining);
                ImGui::DockBuilderDockWindow(panels[4], extra);
                ImGui::DockBuilderFinish(dock);
                selection.single(document.data().entities.empty() ? engine::EntityId{}
                                                                  : document.data().entities.front().id);
            }
            if (verifyFrame == 10)
            {
                viewport.setToolMode(1);
            }
            if (verifyFrame == 14)
            {
                viewport.setToolMode(2);
            }
            if (verifyFrame == 19)
            {
                viewport.setToolMode(0);
            }
            if (verifyFrame == 12)
            {
                settings.visible[2] = false;
            }
            if (verifyFrame == 14)
            {
                settings.visible[2] = true;
            }
            if (verifyFrame == 16)
            {
                settings.visible[0] = false;
            }
            if (verifyFrame == 18)
            {
                settings.visible[0] = true;
            }
            if (verifyFrame == 20)
            {
                glfwSetWindowSize(window.handle(), 1280, 800);
            }
            if (verifyFrame == 23)
            {
                settings.save();
                Settings loaded;
                loaded.load(std::filesystem::absolute(captureRoot) / "cache");
                if (loaded.reset || loaded.visible != settings.visible)
                {
                    throw std::runtime_error("Workspace persistence failed");
                }
                ImGui::ClearIniSettings();
                ImGui::LoadIniSettingsFromMemory(loaded.layout.data(), loaded.layout.size());
            }
            if (verifyFrame == 24)
            {
                const auto before = document.data();
                auto edited = before;
                const auto added = detail::createEntity(edited);
                detail::entity(edited, added).components.emplace("Primitive", engine::describe("Primitive"));
                std::ranges::sort(edited.entities, {}, &engine::EntityDescription::id);
                m_callbacks.edits.begin();
                m_callbacks.edits.replace(edited);
                m_callbacks.edits.end();
                document.flushEdits(false);
                if (document.data() != edited || !document.modified())
                {
                    throw std::runtime_error("Create command failed");
                }
                auto duplicated = edited;
                const auto copy = detail::duplicateSubtree(duplicated, added);
                detail::reparent(duplicated, copy, added);
                std::ranges::sort(duplicated.entities, {}, &engine::EntityDescription::id);
                m_callbacks.edits.begin();
                m_callbacks.edits.change([&](auto &candidate) { candidate = duplicated; });
                m_callbacks.edits.end();
                document.flushEdits(false);
                selection.single(copy);
                document.travel(false);
                if (selection.active || !selection.ids.empty())
                {
                    throw std::runtime_error("Undo did not notify selection of the removed object");
                }
                document.travel(false);
                if (document.data() != before)
                {
                    throw std::runtime_error("Undo chain failed");
                }
                document.travel(true);
                document.travel(true);
                if (document.data() != duplicated)
                {
                    throw std::runtime_error("Redo chain failed");
                }
                const auto original = document.data();
                const auto savedFile = std::filesystem::absolute(captureRoot) / "saved.scene.yaml";
                document.saveAs(savedFile);
                m_callbacks.request(Command::Save);
                m_callbacks.execute();
                document.openScene(savedFile);
                if (document.data() != original || document.modified())
                {
                    throw std::runtime_error("Editor Save/reopen failed");
                }
                selection.single(added);
                m_callbacks.request(Command::New);
                m_callbacks.execute();
                if (!document.modified() || !document.data().entities.empty() || selection.active ||
                    !selection.ids.empty() || viewport.manipulating())
                {
                    throw std::runtime_error("New scene failed");
                }
                m_callbacks.request(Command::Exit);
                if (!dialogs.guarding(Command::Exit) || m_callbacks.quitting())
                {
                    throw std::runtime_error("Unsaved document protection failed");
                }
                dialogs.cancel();

                document.openScene(savedFile);
            }
            if (verifyFrame == 28)
            {
                settings.reset = true;
            }
        }
    }
}
