#include "EditorViewport.hpp"
#include "GizmoEdits.hpp"
#include <engine/renderers/SceneRenderer.hpp>
#include "EditorStyle.hpp"

namespace editor::detail
{
    EditorViewport::EditorViewport(engine::Window &sourceWindow, engine::SceneRenderer &sourceRenderer, Callbacks callbacks)
        : m_window(sourceWindow), m_renderer(sourceRenderer), m_callbacks(std::move(callbacks))
    {
        m_camera.m_target = {0, 2, 0};
        m_camera.m_distance = 20;
    }

    void EditorViewport::beginFrame()
    {
        m_tools.beginFrame();
    }

    void EditorViewport::stop()
    {
        m_dragging = false;
        m_tools.stop();
        m_pickingIds.clear();
        m_hoveredObject = {};
    }

    void EditorViewport::render(const engine::SceneInstance &scene, const Selection &selection)
    {
        m_camera.update(ImGui::GetIO().DeltaTime);
        engine::Environment environment;
        environment.view = m_camera.viewMatrix();
        environment.projection = m_camera.projectionMatrix(
            m_viewportHeight > 0 ? static_cast<float>(m_viewportWidth) / static_cast<float>(m_viewportHeight) : 1.0F);
        environment.cameraPosition = m_camera.position();
        m_renderer.beginFrame(environment);
        if (m_viewportWidth > 0 && m_viewportHeight > 0)
        {
            const auto light = glm::ortho(-40.0F, 40.0F, -40.0F, 40.0F, 1.0F, 300.0F) *
                               glm::lookAt(m_camera.m_target - glm::normalize(environment.sunDirection) * 100.0F,
                                           m_camera.m_target, glm::vec3{0, 1, 0});
            m_renderer.beginShadowPass(light);
            engine::drawSceneResources(m_renderer, scene.runtime->registry(), environment.cameraPosition);
            m_renderer.endShadowPass();
            m_renderer.beginMainPass();
            m_renderer.drawSky();
            engine::drawSceneResources(m_renderer, scene.runtime->registry(), environment.cameraPosition);
            m_renderer.endMainPass();
            m_pickingIds = engine::drawSceneSelection(m_renderer, scene.runtime->registry(),
                                                    std::span<const engine::EntityId>{selection.ids}, m_hoveredObject,
                                                    environment.cameraPosition);
        }
        m_renderer.beginOverlayPass();
        m_renderer.endOverlayPass();
    }

    void EditorViewport::draw(bool &visible, const engine::SceneDocument &document, const Selection &selection)
    {
        auto selected = selection.active;
        m_hoveredObject = {};
        m_viewportWidth = m_viewportHeight = 0;
        if (!visible)
        {
            m_renderer.setViewportSize(0, 0);
            m_dragging = false;
            m_tools.stop();
            m_callbacks.edits.end();
            return;
        }
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
        if (ImGui::Begin(panels[0], &visible))
        {
            m_tools.toolbar();
            const auto size = ImGui::GetContentRegionAvail();
            const auto scale = ImGui::GetIO().DisplayFramebufferScale;
            m_viewportWidth = std::clamp(static_cast<int>(size.x * scale.x), 0, 8192);
            m_viewportHeight = std::clamp(static_cast<int>(size.y * scale.y), 0, 8192);
            m_renderer.setViewportSize(m_viewportWidth, m_viewportHeight);
            if (m_viewportWidth > 0 && m_viewportHeight > 0 && m_renderer.viewportTexture())
            {
                const auto uv0 = m_renderer.viewportFlipped() ? ImVec2{0, 1} : ImVec2{0, 0};
                const auto uv1 = m_renderer.viewportFlipped() ? ImVec2{1, 0} : ImVec2{1, 1};
                ImGui::Image(static_cast<ImTextureID>(m_renderer.viewportTexture()), size, uv0, uv1);
                const bool hovered = ImGui::IsItemHovered();
                const bool windowFocused = glfwGetWindowAttrib(m_window.handle(), GLFW_FOCUSED) != 0;
                if (hovered && windowFocused && !m_dragging && !m_tools.active &&
                    !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
                {
                    const auto mouse = ImGui::GetIO().MousePos;
                    const auto min = ImGui::GetItemRectMin();
                    const int x = static_cast<int>((mouse.x - min.x) * static_cast<float>(m_viewportWidth) / size.x);
                    const int y = static_cast<int>((mouse.y - min.y) * static_cast<float>(m_viewportHeight) / size.y);
                    const auto id = m_renderer.readPickingId(x, y);
                    if (id < m_pickingIds.size())
                    {
                        const auto candidate = m_pickingIds[id];
                        if (findEntity(document, candidate))
                        {
                            m_hoveredObject = candidate;
                        }
                    }
                }
                try
                {
                    std::optional<glm::mat4> matrix;
                    const auto *object = findEntity(document, selected);
                    if (object && object->components.contains("Transform"))
                    {
                        matrix = worldMatrix(document, *object);
                    }
                    const auto manipulated = m_tools.draw(m_camera,
                        {selected, ImGui::GetItemRectMin(), size, windowFocused, m_hoveredObject}, matrix);
                    if (manipulated && object)
                    {
                        auto changes = gizmoTransformChanges(document, *object,
                            selection.ids, m_tools.mode, *manipulated);
                        for (auto &item : changes)
                        {
                            m_callbacks.edits.setComponent(item.id, std::move(item.components.at("Transform")));
                        }
                    }
                    if (m_tools.clicked)
                    {
                        m_callbacks.select(*m_tools.clicked, ImGui::GetIO().KeyShift);
                    }
                }
                catch (const std::exception &error)
                {
                    m_callbacks.edits.message(error.what());
                }
                if (m_hoveredObject && !m_tools.over && !m_tools.active)
                {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                }
                if (m_tools.started)
                {
                    m_callbacks.edits.begin();
                }
                if (m_tools.finished)
                {
                    m_callbacks.edits.end();
                }
                const auto imageMin = ImGui::GetItemRectMin();
                const auto imageMax = ImGui::GetItemRectMax();
                auto *draw = ImGui::GetWindowDrawList();
                const ImVec2 badgeMin{imageMin.x + 16, imageMin.y + 16};
                draw->AddRectFilled(badgeMin, {badgeMin.x + 144, badgeMin.y + 32}, IM_COL32(16, 22, 28, 225), 5);
                draw->AddCircleFilled({badgeMin.x + 14, badgeMin.y + 16}, 3, ImGui::ColorConvertFloat4ToU32(mint));
                draw->AddText({badgeMin.x + 26, badgeMin.y + 6}, IM_COL32(215, 226, 230, 255), "Perspective");
                if (size.x > 460 && size.y > 100)
                {
                    constexpr const char *hint = "RMB  Orbit    MMB  Pan    Scroll  Zoom";
                    const auto textSize = ImGui::CalcTextSize(hint);
                    const ImVec2 hintMin{imageMax.x - textSize.x - 30, imageMax.y - 44};
                    draw->AddRectFilled(hintMin, {imageMax.x - 14, imageMax.y - 14}, IM_COL32(16, 22, 28, 210), 5);
                    draw->AddText({hintMin.x + 8, hintMin.y + 5}, IM_COL32(190, 204, 212, 255), hint);
                }
                const auto &io = ImGui::GetIO();
                const bool active = glfwGetWindowAttrib(m_window.handle(), GLFW_FOCUSED) &&
                                    !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
                if (!active ||
                    (!ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)))
                {
                    m_dragging = false;
                }
                if (active && hovered && !m_tools.active &&
                    (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle)))
                {
                    m_dragging = true;
                    ImGui::SetWindowFocus();
                }
                if (!hovered || !ImGui::IsWindowFocused() || m_tools.active)
                {
                    m_dragging = false;
                }
                if (m_dragging)
                {
                    if (ImGui::IsMouseDown(ImGuiMouseButton_Right))
                    {
                        m_camera.orbitDrag(io.MouseDelta.x, io.MouseDelta.y);
                    }
                    if (ImGui::IsMouseDown(ImGuiMouseButton_Middle))
                    {
                        m_camera.panDrag(io.MouseDelta.x, io.MouseDelta.y, m_camera.m_distance * 0.0015F);
                    }
                }
                if (active && hovered && !m_tools.active)
                {
                    m_camera.zoomStep(io.MouseWheel);
                }
            }
        }
        else
        {
            m_renderer.setViewportSize(0, 0);
            m_dragging = false;
            m_tools.stop();
            m_callbacks.edits.end();
        }
        ImGui::End();
        ImGui::PopStyleVar();
    }
}
