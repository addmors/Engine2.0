#include "EditorConsole.hpp"
#include "EditorStyle.hpp"
#include <engine/core/Log.hpp>

namespace editor::detail
{
    void EditorConsole::push(const std::string &text)
    {
        m_messages.push_back(text);
        engine::Log::info("Editor: {}", text);
        if (m_messages.size() > 200)
        {
            m_messages.erase(m_messages.begin());
        }
    }

    void EditorConsole::draw(bool &visible, bool locked)
    {
        if (!visible)
        {
            return;
        }
        if (ImGui::Begin(panels[Console], locked ? nullptr : &visible, locked ? frozenPanelFlags : 0))
        {
            sectionLabel("SESSION LOG");
            ImGui::TextDisabled("%zu messages", m_messages.size());
            ImGui::Separator();
            ImGui::Spacing();
            for (const auto &text : m_messages)
            {
                ImGui::TextColored(mint, ">");
                ImGui::SameLine();
                ImGui::TextWrapped("%s", text.c_str());
            }
        }
        ImGui::End();
    }
}
