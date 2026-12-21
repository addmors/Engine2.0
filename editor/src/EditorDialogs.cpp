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
            guarded = command;
            return;
        }
        pending = command;
    }

    void EditorDialogs::execute(const Context &context)
    {
        const auto command = std::exchange(pending, Command::None);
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
                pathCommand = command == Command::Save ? Command::SaveAs : command;
                const auto value =
                    context.sceneFile.empty() ? context.startupScene.string() : context.sceneFile.string();
                std::fill(path.begin(), path.end(), '\0');
                std::copy_n(value.data(), std::min(value.size(), path.size() - 1), path.data());
            }
        }
        catch (const std::exception &error)
        {
            m_callbacks.message(error.what());
        }
    }

    void EditorDialogs::draw(const Context &context)
    {
        if (guarded != Command::None && pathCommand == Command::None && !ImGui::IsPopupOpen("Unsaved scene"))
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
                        pending = Command::SaveAs;
                        ImGui::CloseCurrentPopup();
                    }
                    else
                    {
                        m_callbacks.save();
                        pending = guarded;
                        guarded = Command::None;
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
                pending = guarded;
                guarded = Command::None;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel"))
            {
                guarded = Command::None;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        if (pathCommand != Command::None && !ImGui::IsPopupOpen("File path"))
        {
            ImGui::OpenPopup("File path");
        }
        if (ImGui::BeginPopupModal("File path", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            ImGui::TextUnformatted(pathCommand == Command::Project ? "Project file (*.candy.yaml)"
                                                                   : "Scene file (*.scene.yaml)");
            ImGui::TextUnformatted("Enter an absolute path, or a path relative to the current project.");
            ImGui::SetNextItemWidth(620);
            ImGui::InputText("Path", path.data(), path.size());
            if (ImGui::Button("Continue"))
            {
                try
                {
                    std::filesystem::path file{path.data()};
                    if (file.empty())
                    {
                        throw std::runtime_error("Choose a file path");
                    }
                    if (file.is_relative())
                    {
                        file = context.projectFile.parent_path() / file;
                    }
                    if (pathCommand == Command::Project)
                    {
                        m_callbacks.openProject(file);
                    }
                    else if (pathCommand == Command::Open)
                    {
                        m_callbacks.openScene(file);
                    }
                    else
                    {
                        m_callbacks.saveAs(file);
                        if (guarded != Command::None)
                        {
                            pending = guarded;
                            guarded = Command::None;
                        }
                    }
                    m_callbacks.message("File operation completed: " + file.string());
                    pathCommand = Command::None;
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
                pathCommand = Command::None;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }
}
