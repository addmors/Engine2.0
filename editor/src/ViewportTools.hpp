#pragma once
#include "Selection.hpp"
#include <engine/renderers/Camera.hpp>
#include <imgui.h>
#include <ImGuizmo.h>
#include <glm/gtc/type_ptr.hpp>
#include <cmath>
#include <optional>

namespace editor::detail {
struct ViewportTools {
    int mode = 0;
    bool local = true, snap = false, active = false, started = false, finished = false;
    bool over = false, pickClicked = false;
    engine::EntityId clicked;
    float moveStep = 0.5F, rotateStep = 15.0F, scaleStep = 0.1F;
    engine::EntityId target;

    void beginFrame() {
        ImGuizmo::SetImGuiContext(ImGui::GetCurrentContext());
        ImGuizmo::BeginFrame();
        started = finished = over = pickClicked = false;
        clicked = {};
    }
    void stop() {
        finished = active;
        active = over = false;
        ImGuizmo::Enable(false);
    }
    void toolbar() {
        ImGui::BeginDisabled(active);
        ImGui::RadioButton("Move", &mode, 0); ImGui::SameLine();
        ImGui::RadioButton("Rotate", &mode, 1); ImGui::SameLine();
        ImGui::RadioButton("Scale", &mode, 2);
        ImGui::SameLine(0, 20);
        ImGui::BeginDisabled(mode == 2);
        if (ImGui::RadioButton("Local", local || mode == 2)) { local = true; }
        ImGui::SameLine();
        if (ImGui::RadioButton("World", !local && mode != 2)) { local = false; }
        ImGui::EndDisabled();
        if (mode == 2 && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("ImGuizmo scales along local axes.");
        }
        ImGui::SameLine(0, 20); ImGui::Checkbox("Snap", &snap);
        if (snap) {
            float& step = mode == 0 ? moveStep : mode == 1 ? rotateStep : scaleStep;
            ImGui::SetNextItemWidth(130);
            ImGui::InputFloat(mode == 0 ? "Step (m)" : mode == 1 ? "Step (degrees)" : "Step (ratio)", &step);
        }
        ImGui::EndDisabled();
    }
    std::optional<engine::SceneDocument> draw(const engine::SceneDocument& doc,
        const engine::Camera& camera, engine::EntityId& selected, ImVec2 min, ImVec2 size,
        bool inputEnabled = true, engine::EntityId pick = {},
        const std::vector<engine::EntityId>* group = nullptr) {
        pickClicked = false; clicked = {};
        const bool wasActive = active;
        if (size.x <= 0 || size.y <= 0) { stop(); return {}; }
        const auto view = camera.viewMatrix();
        const auto projection = camera.projectionMatrix(size.x / size.y);
        const bool permitted = inputEnabled && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)
            && !ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle);
        if (active && (!permitted || target != selected)) { stop(); return {}; }

        const auto mouse = ImGui::GetIO().MousePos;
        auto* drawList = ImGui::GetWindowDrawList();

        const auto found = std::ranges::find(doc.entities, selected, &engine::EntityDescription::id);
        bool changed = false;
        glm::mat4 matrix{1};
        if (found != doc.entities.end()) {
            matrix = worldMatrix(doc, selected);
            ImGuizmo::SetDrawlist(drawList);
            ImGuizmo::SetRect(min.x, min.y, size.x, size.y);
            ImGuizmo::SetOrthographic(false);
            ImGuizmo::SetGizmoSizeClipSpace(0.12F);
            ImGuizmo::Enable(permitted);
            const ImGuizmo::OPERATION operations[]{ImGuizmo::TRANSLATE, ImGuizmo::ROTATE, ImGuizmo::SCALE};
            const float step = mode == 0 ? moveStep : mode == 1 ? rotateStep : scaleStep;
            const float increments[]{step, step, step};
            const auto gizmoMode = local || mode == 2 ? ImGuizmo::LOCAL : ImGuizmo::WORLD;
            changed = ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection),
                operations[mode], gizmoMode, glm::value_ptr(matrix), nullptr,
                snap && std::isfinite(step) && step > 0 ? increments : nullptr);
            active = ImGuizmo::IsUsing();
            over = permitted && ImGuizmo::IsOver();
        } else { stop(); }
        started = active && !wasActive;
        finished = wasActive && !active;
        if (started) { target = selected; ImGui::SetWindowFocus(); }

        const bool hovered = mouse.x >= min.x && mouse.y >= min.y
            && mouse.x < min.x + size.x && mouse.y < min.y + size.y
            && ImGui::IsWindowHovered();
        if (permitted && hovered && !active && !over && !wasActive && ImGui::IsMouseClicked(0)) {
            pickClicked = true; clicked = pick;
            if (!group) { selected = pick; }
        }
        if (!changed || found == doc.entities.end()) { return {}; }

        if (group && group->size() > 1) { return transformSelection(doc, *group, selected, matrix); }
        auto candidate = doc;
        auto& t = entity(candidate, selected).components.at("Transform");
        const auto result = glm::inverse(worldMatrix(doc, found->parent)) * matrix;
        glm::vec3 scale, translation, skew; glm::quat rotation; glm::vec4 perspective;
        if (!glm::decompose(result, scale, rotation, translation, skew, perspective)
            || glm::length(skew) > 0.0001F) { throw std::runtime_error("Gizmo would introduce shear"); }
        // Preserve untouched properties, avoiding roundoff changes to constrained transforms.
        if (mode == 0) { engine::setProperty(t, "position", translation); }
        if (mode == 1) { engine::setProperty(t, "rotation", glm::degrees(glm::eulerAngles(rotation))); }
        if (mode == 2) { engine::setProperty(t, "scale", scale); }
        engine::validate(candidate.entities);
        return candidate;
    }
};
}
