#pragma once
#include "Selection.hpp"
#include <span>

namespace editor::detail {
inline std::vector<engine::EntityDescription> gizmoTransformChanges(
    const engine::SceneDocument& document, const engine::EntityDescription& selected, std::span<const engine::EntityId> group,
    int mode, const glm::mat4& matrix) {
    if (!selected.components.contains("Transform")) { return {}; }
    if (group.size() > 1) {
        const auto original = worldMatrix(document, selected);
        if (std::abs(glm::determinant(original)) < 1e-8F) { throw std::runtime_error("Gizmo anchor transform is singular"); }
        return groupTransformChanges(document, group, matrix * glm::inverse(original));
    }
    auto candidate = selected;
    auto& t = candidate.components.at("Transform");
    const auto result = glm::inverse(worldMatrix(document, selected.parent)) * matrix;
    glm::vec3 scale, translation, skew; glm::quat rotation; glm::vec4 perspective;
    if (!glm::decompose(result, scale, rotation, translation, skew, perspective)
        || glm::length(skew) > 0.0001F) { throw std::runtime_error("Gizmo would introduce shear"); }
    // Preserve untouched properties, avoiding roundoff changes to constrained transforms.
    if (mode == 0) { engine::setProperty(t, "position", translation); }
    if (mode == 1) { engine::setProperty(t, "rotation", glm::degrees(glm::eulerAngles(rotation))); }
    if (mode == 2) { engine::setProperty(t, "scale", scale); }
    return std::vector{std::move(candidate)};
}
}
