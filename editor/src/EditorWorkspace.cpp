#include "EditorWorkspace.hpp"
#include "EditorStyle.hpp"
#include <algorithm>

namespace editor::detail
{
    ImGuiID EditorWorkspace::draw(const State &state)
    {
        menu(state);
        bars(state);
        const auto *viewport = ImGui::GetMainViewport();
        const auto dock = ImGui::GetID("CandyWorkspace");
        if (m_settings.reset)
        {
            defaultLayout(dock, viewport->WorkSize);
        }
        ImGui::DockSpaceOverViewport(dock, viewport, workspaceFlags);
        return dock;
    }

    void EditorWorkspace::defaultLayout(ImGuiID dock, const ImVec2 &size)
    {
        ImGui::DockBuilderRemoveNode(dock);
        ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace | workspaceFlags);
        ImGui::DockBuilderSetNodeSize(dock, size);
        ImGuiID center = dock;
        const auto left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.20F, nullptr, &center);
        const auto right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.26F, nullptr, &center);
        const auto bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.27F, nullptr, &center);
        ImGui::DockBuilderDockWindow(panels[Viewport], center);
        ImGui::DockBuilderDockWindow(panels[Hierarchy], left);
        ImGui::DockBuilderDockWindow(panels[Inspector], right);
        ImGui::DockBuilderDockWindow(panels[Assets], bottom);
        ImGui::DockBuilderDockWindow(panels[Console], bottom);
        ImGui::DockBuilderFinish(dock);
        m_settings.visible.fill(true);
        m_settings.reset = false;
    }

    void EditorWorkspace::menu(const State &state)
    {
        if (ImGui::BeginMainMenuBar())
        {
            ImGui::TextColored(accent, "C A N D Y");
            ImGui::Dummy({12, 0});
            if (ImGui::BeginMenu("File"))
            {
                if (ImGui::MenuItem("Open Project...", "Ctrl+Shift+O"))
                {
                    m_callbacks.command(Command::Project);
                }
                ImGui::Separator();
                if (ImGui::MenuItem("New Scene", "Ctrl+N"))
                {
                    m_callbacks.command(Command::New);
                }
                if (ImGui::MenuItem("Open Scene...", "Ctrl+O"))
                {
                    m_callbacks.command(Command::Open);
                }
                if (ImGui::MenuItem("Save Scene", "Ctrl+S"))
                {
                    m_callbacks.command(Command::Save);
                }
                if (ImGui::MenuItem("Save Scene As...", "Ctrl+Shift+S"))
                {
                    m_callbacks.command(Command::SaveAs);
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Exit", "Alt+F4"))
                {
                    m_callbacks.command(Command::Exit);
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Edit"))
            {
                if (ImGui::MenuItem("Undo", "Ctrl+Z", false, state.canUndo))
                {
                    m_callbacks.undo();
                }
                if (ImGui::MenuItem("Redo", "Ctrl+Y", false, state.canRedo))
                {
                    m_callbacks.redo();
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Selection"))
            {
                for (const auto *shape : {"box", "sphere", "cylinder"})
                {
                    if (ImGui::MenuItem((std::string{"Create "} + shape).c_str()))
                    {
                        m_callbacks.create(shape);
                    }
                }
                if (ImGui::MenuItem("Create Object"))
                {
                    m_callbacks.create({});
                }
                if (ImGui::MenuItem("Duplicate subtree", "Ctrl+D", false, state.hasSelection))
                {
                    m_callbacks.duplicate();
                }
                if (ImGui::MenuItem("Delete subtree", "Delete", false, state.hasSelection))
                {
                    m_callbacks.erase();
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("View"))
            {
                for (size_t i = 0; i < panels.size(); ++i)
                {
                    ImGui::MenuItem(panels[i], nullptr, &m_settings.visible[i]);
                }
                if (ImGui::MenuItem("Reset Layout"))
                {
                    m_settings.reset = true;
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Help"))
            {
                ImGui::TextUnformatted("Candy Editor | RMB orbit | MMB pan | Wheel zoom");
                ImGui::TextUnformatted("Shift+click adds/removes objects. Drag gizmo to transform the group.");
                ImGui::EndMenu();
            }
            ImGui::BeginDisabled(state.manipulating || state.editingMaterial);
            if (ImGui::Button("Play")) { m_callbacks.play(); }
            ImGui::EndDisabled();
            const float projectWidth = ImGui::CalcTextSize(state.projectName.c_str()).x;
            if (ImGui::GetContentRegionAvail().x > projectWidth + 30)
            {
                ImGui::SetCursorPosX(ImGui::GetWindowWidth() - projectWidth - 22);
                ImGui::TextDisabled("%s", state.projectName.c_str());
            }
            ImGui::EndMainMenuBar();
        }
        if (state.editingMaterial) { return; }
        const auto &io = ImGui::GetIO();
        if (!io.WantTextInput && !ImGui::IsAnyItemActive() && !state.manipulating &&
            !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) && ImGui::IsKeyPressed(ImGuiKey_Delete, false) &&
            state.hasSelection)
        {
            m_callbacks.erase();
        }
        if (!io.WantTextInput && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) && io.KeyCtrl)
        {
            if (ImGui::IsKeyPressed(ImGuiKey_Z, false))
            {
                if (io.KeyShift) { m_callbacks.redo(); }
                else { m_callbacks.undo(); }
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Y, false))
            {
                m_callbacks.redo();
            }
            if (ImGui::IsKeyPressed(ImGuiKey_D, false) && state.hasSelection)
            {
                m_callbacks.duplicate();
            }
            if (ImGui::IsKeyPressed(ImGuiKey_N, false))
            {
                m_callbacks.command(Command::New);
            }
            if (ImGui::IsKeyPressed(ImGuiKey_O, false))
            {
                m_callbacks.command(io.KeyShift ? Command::Project : Command::Open);
            }
            if (ImGui::IsKeyPressed(ImGuiKey_S, false))
            {
                m_callbacks.command(io.KeyShift ? Command::SaveAs : Command::Save);
            }
        }
    }

    void EditorWorkspace::bars(const State &state)
    {
        const auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                           ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoScrollbar;
        auto *viewport = ImGui::GetMainViewport();
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{16, 8});
        if (ImGui::BeginViewportSideBar("##SceneToolbar", viewport, ImGuiDir_Up, 46.0F, flags))
        {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(mint, "SCENE");
            ImGui::SameLine(0, 20);
            ImGui::Text("%s%s", state.sceneName.c_str(), state.dirty ? " *" : "");
            ImGui::SameLine(0, 20);
            ImGui::TextDisabled("%s", state.dirty ? "Unsaved changes" : "All changes saved");
            const float actionsWidth = 230;
            if (ImGui::GetWindowWidth() - actionsWidth > ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + 20)
            {
                ImGui::SameLine(ImGui::GetWindowWidth() - actionsWidth);
                if (ImGui::Button("Open", {80, 0}))
                {
                    m_callbacks.command(Command::Open);
                }
                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.25F, 0.42F, 0.36F, 1});
                if (ImGui::Button("Save scene", {120, 0}))
                {
                    m_callbacks.command(Command::Save);
                }
                ImGui::PopStyleColor();
            }
        }
        ImGui::End();
        ImGui::PopStyleVar();
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{16, 5});
        if (ImGui::BeginViewportSideBar("##WorkspaceStatus", viewport, ImGuiDir_Down, 29.0F, flags))
        {
            ImGui::TextColored(mint, "EDITOR");
            ImGui::SameLine(0, 22);
            ImGui::TextDisabled("%zu objects", state.objectCount);
            ImGui::SameLine(0, 22);
            ImGui::TextDisabled("%zu assets", state.assetCount);
            const std::string info = std::string{state.openGl ? "OpenGL 4.6" : "Vulkan 1.4"} + "   /   " +
                                     std::to_string(state.width) + " x " + std::to_string(state.height);
            const float infoWidth = ImGui::CalcTextSize(info.c_str()).x;
            if (ImGui::GetWindowWidth() - infoWidth - 18 > ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + 24)
            {
                ImGui::SameLine(ImGui::GetWindowWidth() - infoWidth - 18);
                ImGui::TextDisabled("%s", info.c_str());
            }
        }
        ImGui::End();
        ImGui::PopStyleVar();
    }

}
