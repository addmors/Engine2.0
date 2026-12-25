#include "EditorHierarchy.hpp"
#include "EditorEvents.hpp"
#include "EditorStyle.hpp"

namespace editor::detail
{
    void EditorHierarchy::draw(bool &visible, bool locked, const engine::SceneDocument &document,
                               const Selection &selection)
    {
        if (!visible)
        {
            return;
        }
        if (ImGui::Begin(panels[Hierarchy], locked ? nullptr : &visible, locked ? frozenPanelFlags : 0))
        {
            ImGui::BeginDisabled(locked);
            if (ImGui::Button("+ Add Object"))
            {
                ImGui::OpenPopup("CreateObject");
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Create an object in the scene");
            }
            if (ImGui::BeginPopup("CreateObject"))
            {
                createMenu();
                ImGui::EndPopup();
            }
            if (ImGui::BeginPopupContextWindow("HierarchyContext", ImGuiPopupFlags_MouseButtonRight))
            {
                createMenu();
                ImGui::EndPopup();
            }
            ImGui::Spacing();
            sectionLabel("SCENE COLLECTION");
            ImGui::TextDisabled("%zu objects", document.entities.size());
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            tree(document, selection);
            ImGui::EndDisabled();
        }
        ImGui::End();
    }

    void EditorHierarchy::createMenu()
    {
        if (ImGui::MenuItem("Empty Object"))
        {
            m_callbacks.create({});
        }
        ImGui::Separator();
        for (const auto *shape : {"box", "sphere", "cylinder"})
        {
            if (ImGui::MenuItem((std::string{"Create "} + shape).c_str()))
            {
                m_callbacks.create(shape);
            }
        }
    }

    void EditorHierarchy::tree(const engine::SceneDocument &document, const Selection &selection,
                               engine::EntityId parent)
    {
        for (const auto &entity : document.entities)
        {
            if (entity.parent != parent)
            {
                continue;
            }
            ImGui::PushID(entity.id.value.string().c_str());
            auto flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
            const bool hasChildren =
                std::ranges::any_of(document.entities, [&](const auto &child) { return child.parent == entity.id; });
            if (!hasChildren)
            {
                flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
            }
            if (selection.contains(entity.id))
            {
                flags |= ImGuiTreeNodeFlags_Selected;
            }
            const bool open = ImGui::TreeNodeEx(entityName(entity).c_str(), flags);
            if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
            {
                m_callbacks.select(entity.id, ImGui::GetIO().KeyShift);
            }
            if (ImGui::BeginDragDropSource())
            {
                ImGui::SetDragDropPayload("SCENE_ENTITY", &entity.id, sizeof(entity.id));
                ImGui::TextUnformatted(entityName(entity).c_str());
                ImGui::EndDragDropSource();
            }
            if (ImGui::BeginDragDropTarget())
            {
                if (const auto *payload = ImGui::AcceptDragDropPayload("SCENE_ENTITY"))
                {
                    const auto child = *static_cast<const engine::EntityId *>(payload->Data);
                    m_callbacks.reparent(child, entity.id);
                }
                ImGui::EndDragDropTarget();
            }
            const auto marker = entity.components.contains("Terrain") ? ImVec4{0.83F, 0.71F, 0.44F, 1} : mint;
            const auto row = ImGui::GetItemRectMin();
            ImGui::GetWindowDrawList()->AddCircleFilled(
                {ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x - 8,
                 row.y + ImGui::GetTextLineHeight() * 0.5F},
                3.0F, ImGui::ColorConvertFloat4ToU32(marker));
            if (open && hasChildren)
            {
                tree(document, selection, entity.id);
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }
}
