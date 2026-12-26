#include "EditorInspector.hpp"
#include "EditorStyle.hpp"
#include <algorithm>
#include <type_traits>

namespace editor::detail
{
    void EditorInspector::draw(bool &visible, const engine::SceneDocument &document,
                               const engine::AssetRegistry &assets, const Selection &selection)
    {
        if (!visible)
        {
            return;
        }
        if (ImGui::Begin(panels[Inspector], &visible))
        {
            contents(document, assets, selection);
        }
        ImGui::End();
    }

    void EditorInspector::contents(const engine::SceneDocument &document, const engine::AssetRegistry &assets,
                                   const Selection &selection)
    {
        if (selection.ids.size() > 1)
        {
            ImGui::Text("%zu objects selected", selection.ids.size());
            ImGui::TextWrapped("Select a single object to edit its properties. Use the gizmo to transform the selection.");
            return;
        }
        const auto selected = selection.active;
        const auto &snapshot = document;
        const auto *it = findEntity(document, selected);
        if (!it)
        {
            ImGui::TextUnformatted("Select an object in Hierarchy or viewport.");
            return;
        }
        const auto &object = *it;
        ImGui::TextUnformatted(entityName(object).c_str());
        if (ImGui::BeginCombo("Parent", object.parent ? entityName(*findEntity(document, object.parent)).c_str()
                                                      : "Scene root"))
        {
            if (ImGui::Selectable("Scene root", !object.parent))
            {
                m_edits.reparent(selected, {});
            }
            for (const auto &parent : snapshot.entities)
            {
                if (parent.id == selected)
                {
                    continue;
                }
                ImGui::PushID(parent.id.value.string().c_str());
                if (ImGui::Selectable(entityName(parent).c_str(), parent.id == object.parent))
                {
                    m_edits.reparent(selected, parent.id);
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        for (const auto &[name, component] : object.components)
        {
            ImGui::PushID(name.c_str());
            const bool open = ImGui::CollapsingHeader(name.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
            if (ImGui::SmallButton("Remove component"))
            {
                m_edits.removeComponent(selected, name);
            }
            if (open)
            {
                for (const auto &spec : engine::componentSpecs())
                {
                    if (spec.name != name)
                    {
                        continue;
                    }
                    for (const auto &field : spec.fields)
                    {
                        auto value = engine::property(component, field.name);
                        bool changed = false;
                        std::visit(
                            [&](auto &item) {
                                using T = std::decay_t<decltype(item)>;
                                if constexpr (std::is_same_v<T, float>)
                                {
                                    if (name == "Collider" && field.name == "trigger")
                                    {
                                        bool enabled = item != 0;
                                        changed = ImGui::Checkbox("trigger", &enabled);
                                        item = enabled ? 1.0F : 0.0F;
                                    }
                                    else if (name == "Collider")
                                    {
                                        int bits = static_cast<int>(item);
                                        changed = ImGui::DragInt(field.name.c_str(), &bits, 1, 0,
                                            field.name == "layer" ? 7 : 255, "%d", ImGuiSliderFlags_AlwaysClamp);
                                        item = static_cast<float>(bits);
                                    }
                                    else { changed = ImGui::DragFloat(field.name.c_str(), &item, 0.02F); }
                                }
                                else if constexpr (std::is_same_v<T, glm::vec3>)
                                {
                                    changed = ImGui::DragFloat3(field.name.c_str(), &item.x, 0.02F);
                                }
                                else if constexpr (std::is_same_v<T, std::string>)
                                {
                                    std::array<char, 4096> buffer{};
                                    std::copy_n(item.data(), std::min(item.size(), buffer.size() - 1), buffer.data());
                                    changed = ImGui::InputText(field.name.c_str(), buffer.data(), buffer.size());
                                    if (changed)
                                    {
                                        item = buffer.data();
                                    }
                                }
                                else
                                {
                                    const auto current = assets.records().find(item);
                                    const auto label = !item ? std::string{"None"}
                                        : current != assets.records().end() ? current->second.path.filename().string()
                                        : "Missing (" + item.string() + ")";
                                    const bool sharedMaterial = name == "SharedMaterial";
                                    if (sharedMaterial)
                                    {
                                        ImGui::BeginDisabled(current == assets.records().end() ||
                                            current->second.type != engine::AssetType::Material);
                                        if (ImGui::SmallButton("Edit")) { m_openMaterial(item); }
                                        ImGui::EndDisabled();
                                        ImGui::SameLine();
                                        ImGui::TextWrapped("%s", label.c_str());
                                        if (ImGui::SmallButton("Assign...")) { ImGui::OpenPopup("Assign material"); }
                                    }
                                    const bool choosing = sharedMaterial ? ImGui::BeginPopup("Assign material")
                                        : ImGui::BeginCombo(field.name.c_str(), label.c_str());
                                    if (choosing)
                                    {
                                        if (ImGui::Selectable("None", !item))
                                        {
                                            item = {};
                                            changed = true;
                                        }
                                        for (const auto &[id, record] : assets.records())
                                        {
                                            const auto type = engine::assetPropertyType(name);
                                            if (record.type != type)
                                            {
                                                continue;
                                            }
                                            ImGui::PushID(id.string().c_str());
                                            if (ImGui::Selectable(record.path.filename().string().c_str(), item == id))
                                            {
                                                item = id;
                                                changed = true;
                                            }
                                            ImGui::PopID();
                                        }
                                        if (sharedMaterial) { ImGui::EndPopup(); }
                                        else { ImGui::EndCombo(); }
                                    }
                                }
                            },
                            value);
                        if (ImGui::IsItemActivated())
                        {
                            m_edits.begin();
                        }
                        if (changed)
                        {
                            auto edited = component;
                            try
                            {
                                engine::setProperty(edited, field.name, value);
                                m_edits.setComponent(selected, std::move(edited));
                            }
                            catch (const std::exception &error) { m_edits.message(error.what()); }
                        }
                        if (ImGui::IsItemDeactivated())
                        {
                            m_edits.end();
                        }
                    }
                }
            }
            ImGui::PopID();
        }
        if (ImGui::BeginCombo("Add component", "Choose..."))
        {
            for (const auto &spec : engine::componentSpecs())
            {
                if (object.components.contains(spec.name))
                {
                    continue;
                }
                if (ImGui::Selectable(spec.name.c_str()))
                {
                    m_edits.addComponent(selected, engine::describe(spec.name));
                }
            }
            ImGui::EndCombo();
        }
    }
}
