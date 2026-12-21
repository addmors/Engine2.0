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
        if (ImGui::Begin(panels[2], &visible))
        {
            contents(document, assets, selection);
        }
        ImGui::End();
    }

    void EditorInspector::contents(const engine::SceneDocument &document, const engine::AssetRegistry &assets,
                                   const Selection &selection)
    {
        const auto selected = selection.active;
        if (selection.ids.size() > 1)
        {
            ImGui::Text("%zu objects selected", selection.ids.size());
            ImGui::TextWrapped("Group gizmo edits all selected objects. Inspector edits the active object.");
        }
        const auto snapshot = document;
        const auto it = std::ranges::find(snapshot.entities, selected, &engine::EntityDescription::id);
        if (it == snapshot.entities.end())
        {
            ImGui::TextUnformatted("Select an object in Hierarchy or viewport.");
            return;
        }
        const auto &object = *it;
        ImGui::TextUnformatted(entityName(object).c_str());
        if (ImGui::BeginCombo("Parent", object.parent ? entityName(detail::entity(snapshot, object.parent)).c_str()
                                                      : "Scene root"))
        {
            if (ImGui::Selectable("Scene root", !object.parent))
            {
                m_edits.change([&](auto &doc) { detail::reparent(doc, selected, {}); });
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
                    m_edits.change([&](auto &doc) { detail::reparent(doc, selected, parent.id); });
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        for (const auto &[name, component] : object.components)
        {
            ImGui::PushID(name.c_str());
            const bool open = ImGui::CollapsingHeader(name.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
            if (name != "Transform" && ImGui::SmallButton("Remove component"))
            {
                m_edits.change([&](auto &doc) { detail::entity(doc, selected).components.erase(name); });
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
                                    changed = ImGui::DragFloat(field.name.c_str(), &item, 0.02F);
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
                                    const auto label = item ? item.string() : std::string{"None"};
                                    if (ImGui::BeginCombo(field.name.c_str(), label.c_str()))
                                    {
                                        if (ImGui::Selectable("None", !item))
                                        {
                                            item = {};
                                            changed = true;
                                        }
                                        for (const auto &[id, record] : assets.records())
                                        {
                                            const auto type = name == "Mesh"      ? engine::AssetType::Model
                                                              : name == "Terrain" ? engine::AssetType::Terrain
                                                                                  : engine::AssetType::Texture;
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
                                        ImGui::EndCombo();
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
                            m_edits.change([&](auto &doc) {
                                engine::setProperty(detail::entity(doc, selected).components.at(name), field.name,
                                                    value);
                            });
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
                    m_edits.change([&](auto &doc) {
                        detail::entity(doc, selected).components.emplace(spec.name, engine::describe(spec.name));
                    });
                }
            }
            ImGui::EndCombo();
        }
    }
}
