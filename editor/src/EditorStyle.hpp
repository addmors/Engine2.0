#pragma once

#include <imgui.h>
#include <imgui_internal.h>
#include <array>

namespace editor::detail
{
    inline constexpr std::array<const char *, 5> panels{"Viewport", "Scene Hierarchy", "Inspector", "Assets",
                                                        "Console"};
    inline constexpr ImGuiDockNodeFlags workspaceFlags =
        ImGuiDockNodeFlags_NoUndocking | ImGuiDockNodeFlags_NoDockingSplit;
    inline constexpr ImVec4 accent{0.98F, 0.48F, 0.38F, 1.0F};
    inline constexpr ImVec4 mint{0.47F, 0.84F, 0.71F, 1.0F};

    void applyEditorStyle();
    void sectionLabel(const char *text);
}
