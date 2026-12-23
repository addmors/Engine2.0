#pragma once
#include <engine/scene/SceneDocument.hpp>
#include <engine/renderers/Camera.hpp>
#include <imgui.h>
#include <ImGuizmo.h>
#include <glm/gtc/type_ptr.hpp>
#include <cmath>
#include <optional>

namespace editor::detail
{
    struct ViewportTools
    {
        int mode = 0;
        bool local = true, snap = false, active = false, started = false, finished = false;
        bool over = false;
        std::optional<engine::EntityId> clicked;
        float moveStep = 0.5F, rotateStep = 15.0F, scaleStep = 0.1F;
        engine::EntityId target;

        void beginFrame()
        {
            ImGuizmo::SetImGuiContext(ImGui::GetCurrentContext());
            ImGuizmo::BeginFrame();
            started = finished = over = false;
            clicked.reset();
        }
        void stop()
        {
            finished = active;
            active = over = false;
            ImGuizmo::Enable(false);
        }
        void toolbar()
        {
            ImGui::BeginDisabled(active);
            ImGui::RadioButton("Move", &mode, 0);
            ImGui::SameLine();
            ImGui::RadioButton("Rotate", &mode, 1);
            ImGui::SameLine();
            ImGui::RadioButton("Scale", &mode, 2);
            ImGui::SameLine(0, 20);
            ImGui::BeginDisabled(mode == 2);
            if (ImGui::RadioButton("Local", local || mode == 2))
            {
                local = true;
            }
            ImGui::SameLine();
            if (ImGui::RadioButton("World", !local && mode != 2))
            {
                local = false;
            }
            ImGui::EndDisabled();
            if (mode == 2 && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            {
                ImGui::SetTooltip("ImGuizmo scales along local axes.");
            }
            ImGui::SameLine(0, 20);
            ImGui::Checkbox("Snap", &snap);
            if (snap)
            {
                constexpr const char *stepLabels[]{"Step (m)", "Step (degrees)", "Step (ratio)"};
                ImGui::SetNextItemWidth(130);
                ImGui::InputFloat(stepLabels[mode], &snapStep());
            }
            ImGui::EndDisabled();
        }
        struct Input
        {
            engine::EntityId selected;
            ImVec2 min, size;
            bool enabled = true;
            engine::EntityId pick;
        };

        std::optional<glm::mat4> draw(const engine::Camera &camera, const Input &input,
                                      std::optional<glm::mat4> worldMatrix)
        {
            const auto selected = input.selected;
            const auto min = input.min, size = input.size;
            const bool wasActive = active;
            if (size.x <= 0 || size.y <= 0)
            {
                stop();
                return {};
            }
            const bool permitted = input.enabled
                && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)
                && !ImGui::IsMouseDown(ImGuiMouseButton_Right)
                && !ImGui::IsMouseDown(ImGuiMouseButton_Middle);
            if (active && (!permitted || target != selected))
            {
                stop();
                return {};
            }

            bool changed = false;
            if (worldMatrix)
            {
                const auto view = camera.viewMatrix();
                const auto projection = camera.projectionMatrix(size.x / size.y);
                ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());
                ImGuizmo::SetRect(min.x, min.y, size.x, size.y);
                ImGuizmo::SetOrthographic(false);
                ImGuizmo::SetGizmoSizeClipSpace(0.12F);
                ImGuizmo::Enable(permitted);
                const ImGuizmo::OPERATION operations[]{ImGuizmo::TRANSLATE, ImGuizmo::ROTATE, ImGuizmo::SCALE};
                const float step = snapStep();
                const float increments[]{step, step, step};
                const auto gizmoMode = local || mode == 2 ? ImGuizmo::LOCAL : ImGuizmo::WORLD;
                changed = ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection),
                                               operations[mode], gizmoMode, glm::value_ptr(*worldMatrix), nullptr,
                                               snap && std::isfinite(step) && step > 0 ? increments : nullptr);
                active = ImGuizmo::IsUsing();
                over = permitted && ImGuizmo::IsOver();
            }
            else
            {
                stop();
            }
            started = active && !wasActive;
            finished = wasActive && !active;
            if (started)
            {
                target = selected;
                ImGui::SetWindowFocus();
            }

            const auto mouse = ImGui::GetIO().MousePos;
            const bool hovered = ImGui::IsWindowHovered()
                && mouse.x >= min.x && mouse.y >= min.y
                && mouse.x < min.x + size.x && mouse.y < min.y + size.y;
            if (permitted && hovered && !active && !over && !wasActive
                && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
                clicked = input.pick;
            }
            return changed ? worldMatrix : std::nullopt;
        }

    private:
        float &snapStep()
        {
            return mode == 0 ? moveStep : mode == 1 ? rotateStep : scaleStep;
        }
    };
}
