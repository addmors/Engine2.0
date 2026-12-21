#include "EditorAssets.hpp"
#include "EditorStyle.hpp"

namespace editor::detail
{
    void EditorAssets::draw(bool &visible, const engine::AssetRegistry &assets)
    {
        if (!visible)
        {
            return;
        }
        if (ImGui::Begin(panels[3], &visible))
        {
            sectionLabel("PROJECT ASSETS");
            if (ImGui::BeginTable("AssetBrowser", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
            {
                ImGui::TableSetupColumn("Resource", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 90);
                for (const auto &[id, record] : assets.records())
                {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(record.path.filename().string().c_str());
                    if (ImGui::IsItemHovered())
                    {
                        ImGui::SetTooltip("%s\n%s", record.path.string().c_str(), id.string().c_str());
                    }
                    ImGui::TableNextColumn();
                    const char *type = record.type == engine::AssetType::Texture   ? "TEXTURE"
                                       : record.type == engine::AssetType::Terrain ? "TERRAIN"
                                                                                   : "MODEL";
                    ImGui::TextColored(mint, "%s", type);
                }
                ImGui::EndTable();
            }
        }
        ImGui::End();
    }
}
