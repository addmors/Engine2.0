#include "EditorDialogs.hpp"
#include <algorithm>
#include <utility>
#include <imgui_internal.h>

namespace editor::detail
{
    void EditorDialogs::request(Command command, bool dirty)
    {
        if (dirty && (command == Command::New || command == Command::Open || command == Command::Project ||
                      command == Command::Exit))
        {
            m_guarded = command;
            return;
        }
        m_pending = command;
    }

    void EditorDialogs::execute(const Context &context)
    {
        const auto command = std::exchange(m_pending, Command::None);
        try
        {
            if (command == Command::Save && !context.sceneFile.empty())
            {
                m_callbacks.save();
            }
            else if (command == Command::New)
            {
                m_callbacks.newScene();
            }
            else if (command == Command::Exit)
            {
                m_callbacks.quit();
            }
            else if (command != Command::None)
            {
                m_pathCommand = command == Command::Save ? Command::SaveAs : command;
                const auto value =
                    context.sceneFile.empty() ? context.startupScene.string() : context.sceneFile.string();
                std::fill(m_path.begin(), m_path.end(), '\0');
                std::copy_n(value.data(), std::min(value.size(), m_path.size() - 1), m_path.data());
            }
        }
        catch (const std::exception &error)
        {
            m_callbacks.message(error.what());
        }
    }

    void EditorDialogs::draw(const Context &context)
    {
        if (m_guarded != Command::None && m_pathCommand == Command::None && !ImGui::IsPopupOpen("Unsaved scene"))
        {
            ImGui::OpenPopup("Unsaved scene");
        }
        if (ImGui::BeginPopupModal("Unsaved scene", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            ImGui::TextUnformatted("Save your scene before continuing?");
            if (ImGui::Button("Save"))
            {
                try
                {
                    if (context.sceneFile.empty())
                    {
                        m_pending = Command::SaveAs;
                        ImGui::CloseCurrentPopup();
                    }
                    else
                    {
                        m_callbacks.save();
                        m_pending = m_guarded;
                        m_guarded = Command::None;
                        ImGui::CloseCurrentPopup();
                    }
                }
                catch (const std::exception &error)
                {
                    m_callbacks.message(error.what());
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Discard"))
            {
                m_pending = m_guarded;
                m_guarded = Command::None;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel"))
            {
                m_guarded = Command::None;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        if (m_pathCommand != Command::None && !ImGui::IsPopupOpen("File path"))
        {
            ImGui::OpenPopup("File path");
        }
        if (ImGui::BeginPopupModal("File path", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            ImGui::TextUnformatted(m_pathCommand == Command::Project ? "Project file (*.candy.yaml)"
                                                                   : "Scene file (*.scene.yaml)");
            ImGui::TextUnformatted("Enter an absolute path, or a path relative to the current project.");
            ImGui::SetNextItemWidth(620);
            ImGui::InputText("Path", m_path.data(), m_path.size());
            if (ImGui::Button("Continue"))
            {
                try
                {
                    std::filesystem::path file{m_path.data()};
                    if (file.empty())
                    {
                        throw std::runtime_error("Choose a file path");
                    }
                    if (file.is_relative())
                    {
                        file = context.projectFile.parent_path() / file;
                    }
                    if (m_pathCommand == Command::Project)
                    {
                        m_callbacks.openProject(file);
                    }
                    else if (m_pathCommand == Command::Open)
                    {
                        m_callbacks.openScene(file);
                    }
                    else
                    {
                        m_callbacks.saveAs(file);
                        if (m_guarded != Command::None)
                        {
                            m_pending = m_guarded;
                            m_guarded = Command::None;
                        }
                    }
                    m_callbacks.message("File operation completed: " + file.string());
                    m_pathCommand = Command::None;
                    ImGui::CloseCurrentPopup();
                }
                catch (const std::exception &error)
                {
                    m_callbacks.message(error.what());
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel"))
            {
                m_pathCommand = Command::None;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }
}
