#include "EditorAssets.hpp"
#include "EditorStyle.hpp"
#include "EditorDocument.hpp"

namespace editor::detail
{
    void EditorAssets::select(EditorDocument &document, const engine::AssetId &id)
    {
        const auto record = document.assets().records().find(id);
        if (record == document.assets().records().end() || record->second.type != engine::AssetType::Material) { return; }
        if (m_selected == id) { return; }
        m_selected = id;
        const auto ref = document.material(id);
        m_draft = ref.get() ? ref.get()->m_definition : engine::MaterialDefinition{};
    }

    engine::MeshDraw EditorAssets::materialPreview(EditorDocument &document) const
    {
        engine::MeshDraw draw;
        draw.mesh = document.materialPreviewSphere();
        draw.color = m_draft.m_color;
        draw.material = m_draft.m_pbr;
        const auto &records = document.assets().records();
        for (size_t i = 0; i < m_draft.m_maps.size(); ++i)
        {
            const auto record = records.find(m_draft.m_maps[i]);
            if (record == records.end() || record->second.type != engine::AssetType::Texture ||
                (i != static_cast<size_t>(engine::MaterialMap::Albedo) && record->second.srgb))
            {
                continue;
            }
            if (const auto *texture = document.texture(record->first).get())
            {
                draw.m_maps[i] = texture->gpu;
            }
        }
        return draw;
    }

    void EditorAssets::applyMaterial(EditorDocument &document) const
    {
        document.saveMaterial(m_selected, m_draft);
    }

    void EditorAssets::draw(bool &visible, bool locked, EditorDocument &document,
                            const std::function<void(const std::string &)> &message)
    {
        if (!visible)
        {
            return;
        }
        if (ImGui::Begin(panels[Assets], locked ? nullptr : &visible, locked ? frozenPanelFlags : 0))
        {
            ImGui::BeginDisabled(locked);
            const auto &assets = document.assets();
            sectionLabel("PROJECT ASSETS");
            ImGui::InputTextWithHint("##MaterialName", "Material name", m_name.data(), m_name.size());
            ImGui::SameLine();
            if (ImGui::Button("New material"))
            {
                try
                {
                    select(document, document.createMaterial(m_name.data()));
                    m_name.fill(0);
                }
                catch (const std::exception &error) { message(error.what()); }
            }
            if (ImGui::Button("Import model")) { ImGui::OpenPopup("Import model"); }
            if (ImGui::BeginPopup("Import model"))
            {
                ImGui::TextUnformatted("Convert a model or import recipe to Candy YAML");
                ImGui::InputTextWithHint("##ModelPath", "Absolute path", m_modelPath.data(), m_modelPath.size());
                if (ImGui::Button("Import"))
                {
                    try
                    {
                        document.importModel(m_modelPath.data());
                        m_modelPath.fill(0);
                        ImGui::CloseCurrentPopup();
                    }
                    catch (const std::exception &error) { message(error.what()); }
                }
                ImGui::EndPopup();
            }
            if (ImGui::Button("Add animation")) { ImGui::OpenPopup("Add animation"); }
            if (ImGui::BeginPopup("Add animation"))
            {
                const auto choose = [&](const char *label, engine::AssetType type, engine::AssetId &selected)
                {
                    const auto &records = assets.records();
                    if (!records.contains(selected)) { selected = {}; }
                    const auto preview = selected ? records.at(selected).path.generic_string() : "Select...";
                    if (ImGui::BeginCombo(label, preview.c_str()))
                    {
                        for (const auto &[id, record] : records)
                        {
                            if (record.type != type) { continue; }
                            if (ImGui::Selectable(record.path.generic_string().c_str(), id == selected)) { selected = id; }
                        }
                        ImGui::EndCombo();
                    }
                };
                choose("Model", engine::AssetType::Model, m_target);
                ImGui::BeginDisabled(!m_target);
                ImGui::InputTextWithHint("##AnimationPath", "Absolute path to animation", m_clipPath.data(), m_clipPath.size());
                if (ImGui::Button("Import and attach"))
                {
                    try
                    {
                        document.importAnimations(m_target, m_clipPath.data());
                        m_clipPath.fill(0);
                        ImGui::CloseCurrentPopup();
                    }
                    catch (const std::exception &error) { message(error.what()); }
                }
                ImGui::Separator();
                choose("Existing clip", engine::AssetType::Animation, m_clip);
                ImGui::BeginDisabled(!m_clip);
                if (ImGui::Button("Attach"))
                {
                    try
                    {
                        document.attachAnimation(m_target, m_clip);
                        ImGui::CloseCurrentPopup();
                    }
                    catch (const std::exception &error) { message(error.what()); }
                }
                ImGui::EndDisabled();
                ImGui::EndDisabled();
                ImGui::EndPopup();
            }
            if (ImGui::Button("Import texture")) { ImGui::OpenPopup("Import texture"); }
            if (ImGui::BeginPopup("Import texture"))
            {
                ImGui::InputTextWithHint("##TexturePath", "Path relative to asset root", m_texturePath.data(), m_texturePath.size());
                ImGui::Checkbox("sRGB (color texture)", &m_textureSrgb);
                if (ImGui::Button("Register"))
                {
                    try
                    {
                        document.importTexture(m_texturePath.data(), m_textureSrgb);
                        m_texturePath.fill(0);
                        ImGui::CloseCurrentPopup();
                    }
                    catch (const std::exception &error) { message(error.what()); }
                }
                ImGui::EndPopup();
            }
            if (m_selected && !assets.records().contains(m_selected)) { m_selected = {}; }
            if (ImGui::BeginTable("AssetBrowser", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp |
                                  ImGuiTableFlags_ScrollY))
            {
                ImGui::TableSetupColumn("Resource", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 125);
                for (const auto &[id, record] : assets.records())
                {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    const auto filename = record.path.filename().string();
                    ImGui::TextUnformatted(filename.c_str());
                    if (ImGui::IsItemHovered())
                    {
                        ImGui::SetTooltip("%s\n%s", record.path.string().c_str(), id.string().c_str());
                    }
                    ImGui::TableNextColumn();
                    if (record.type == engine::AssetType::Material)
                    {
                        ImGui::TextColored(mint, "MATERIAL");
                        ImGui::SameLine();
                        ImGui::PushID(id.string().c_str());
                        if (ImGui::SmallButton("Edit")) { select(document, id); }
                        ImGui::PopID();
                    }
                    else
                    {
                        const char *type = record.type == engine::AssetType::Texture ? "TEXTURE"
                            : record.type == engine::AssetType::Animation ? "ANIMATION"
                            : record.type == engine::AssetType::Mesh ? "MESH"
                            : record.type == engine::AssetType::Skeleton ? "SKELETON"
                            : record.type == engine::AssetType::Keyframes ? "KEYFRAMES"
                            : record.type == engine::AssetType::Terrain ? "TERRAIN" : "MODEL";
                        ImGui::TextColored(mint, "%s", type);
                    }
                }
                ImGui::EndTable();
            }
            ImGui::EndDisabled();
        }
        ImGui::End();
    }

    void EditorAssets::drawMaterial(EditorDocument &document)
    {
        const auto &assets = document.assets();
        if (ImGui::Begin(panels[Inspector]))
        {
            ImGui::TextUnformatted(assets.find(m_selected).path.filename().string().c_str());
            ImGui::Separator();
            const auto ref = document.material(m_selected);
            if (!ref.get()) { ImGui::TextWrapped("%s", ref.error().c_str()); }
            if (!m_draft.m_name.empty()) { ImGui::TextUnformatted(m_draft.m_name.c_str()); }
            ImGui::ColorEdit3("Base color", &m_draft.m_color.r);
            ImGui::SliderFloat("Metallic factor", &m_draft.m_pbr.metallic, 0, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::SliderFloat("Roughness factor", &m_draft.m_pbr.roughness, 0, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            static constexpr std::array labels{"Albedo", "Normal", "Metallic map", "Roughness map", "Ambient occlusion", "Specular (skin)"};
            for (size_t i = 0; i < labels.size(); ++i)
            {
                auto &id = i == engine::materialMapCount ? m_draft.m_specular : m_draft.m_maps[i];
                const bool linear = i != static_cast<size_t>(engine::MaterialMap::Albedo);
                const auto current = assets.records().find(id);
                const auto label = !id ? std::string{"None"} : current != assets.records().end()
                    ? current->second.path.filename().string() : "Missing texture";
                if (ImGui::BeginCombo(labels[i], label.c_str()))
                {
                    m_textureFilter.Draw("Filter");
                    if (ImGui::Selectable("None", !id)) { id = {}; }
                    for (const auto &[candidate, record] : assets.records())
                    {
                        if (record.type != engine::AssetType::Texture || (linear && record.srgb)) { continue; }
                        const auto path = record.path.generic_string();
                        if (!m_textureFilter.PassFilter(path.c_str())) { continue; }
                        ImGui::PushID(candidate.string().c_str());
                        if (ImGui::Selectable(path.c_str(), candidate == id)) { id = candidate; }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
                const auto selected = assets.records().find(id);
                if (selected != assets.records().end() && linear && selected->second.srgb)
                {
                    ImGui::TextDisabled("Requires a linear texture.");
                }
                else if (id)
                {
                    const auto texture = document.texture(id);
                    if (texture.state() == engine::AssetState::Failed)
                    {
                        ImGui::TextWrapped("%s", texture.error().c_str());
                    }
                }
            }
        }
        ImGui::End();
    }
}
