#include "EditorViewport.hpp"
#include <engine/core/Input.hpp>
#include "EditorAssets.hpp"
#include "EditorDocument.hpp"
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
        m_materialCamera.m_distance = 1.65F;
        m_materialCamera.m_minDistance = 0.85F;
        m_materialCamera.m_maxDistance = 5.0F;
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
        m_previewCamera = {};
        m_hoveredObject = {};
    }

    void EditorViewport::render(const engine::SceneInstance &scene, const Selection &selection,
                                const engine::MeshDraw *material, bool game)
    {
        auto &camera = material ? m_materialCamera : game ? m_gameCamera : m_camera;
        if (!game) { camera.update(ImGui::GetIO().DeltaTime); }
        engine::Environment environment;
        environment.view = camera.viewMatrix();
        const float aspect = m_viewportWidth > 0 && m_viewportHeight > 0
            ? static_cast<float>(m_viewportWidth) / static_cast<float>(m_viewportHeight) : 1.0F;
        environment.projection = camera.projectionMatrix(aspect);
        environment.cameraPosition = camera.position();
        if (material)
        {
            const float angle = glm::radians(m_lightAngle);
            environment.sunDirection = glm::normalize(
                -std::cos(angle) * glm::normalize(camera.position() - camera.focusPoint())
                - std::sin(angle) * camera.right() - 0.45F * camera.up());
            environment.sunColor = glm::vec3{4.0F};
            if (aspect < 1.0F)
            {
                environment.projection[0][0] *= aspect;
                environment.projection[1][1] *= aspect;
            }
            m_pickingIds.clear();
            m_renderer.beginFrame(environment);
            if (m_viewportWidth > 0 && m_viewportHeight > 0)
            {
                m_renderer.beginMainPass();
                if (material->mesh) { m_renderer.draw(*material); }
                m_renderer.endMainPass();
            }
            m_renderer.beginOverlayPass();
            m_renderer.endOverlayPass();
            return;
        }
        const auto &registry = scene.runtime->registry();
        const bool preview = (game || m_previewCamera) &&
            engine::applySceneCamera(environment, registry, aspect, game ? engine::EntityId{} : m_previewCamera);
        engine::applySceneLighting(environment, registry);
        m_renderer.beginFrame(environment);
        if (m_viewportWidth > 0 && m_viewportHeight > 0)
        {
            const auto light = glm::ortho(-40.0F, 40.0F, -40.0F, 40.0F, 1.0F, 300.0F) *
                               engine::sceneLightView(environment.sunDirection,
                                   preview ? environment.cameraPosition : camera.m_target);
            m_renderer.beginShadowPass(light);
            engine::drawSceneResources(m_renderer, scene.runtime->registry(), environment.cameraPosition);
            m_renderer.endShadowPass();
            m_renderer.beginMainPass();
            m_renderer.drawSky();
            engine::drawSceneResources(m_renderer, scene.runtime->registry(), environment.cameraPosition);
            m_renderer.endMainPass();
            if (!game)
            {
                m_pickingIds = engine::drawSceneSelection(m_renderer, registry,
                    std::span<const engine::EntityId>{selection.ids}, m_hoveredObject, environment.cameraPosition);
            }
        }
        m_renderer.beginOverlayPass();
        m_renderer.endOverlayPass();
    }

    void EditorViewport::drawGame(engine::Input &input, bool paused)
    {
        const auto *viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::Begin("##Game", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
        const auto size = ImGui::GetContentRegionAvail();
        const auto scale = ImGui::GetIO().DisplayFramebufferScale;
        m_viewportWidth = std::clamp(static_cast<int>(size.x * scale.x), 0, 8192);
        m_viewportHeight = std::clamp(static_cast<int>(size.y * scale.y), 0, 8192);
        m_renderer.setViewportSize(m_viewportWidth, m_viewportHeight);
        if (m_renderer.viewportTexture())
        {
            const bool flip = m_renderer.viewportFlipped();
            ImGui::Image(static_cast<ImTextureID>(m_renderer.viewportTexture()), size,
                flip ? ImVec2{0, 1} : ImVec2{0, 0}, flip ? ImVec2{1, 0} : ImVec2{1, 1});
            if (paused || !ImGui::IsItemHovered() || !glfwGetWindowAttrib(m_window.handle(), GLFW_FOCUSED))
            {
                input.resetState();
            }
            else
            {
                const auto [dx, dy] = input.mouseDelta();
                if (input.mouseDown(GLFW_MOUSE_BUTTON_RIGHT))
                {
                    m_gameCamera.orbitDrag(static_cast<float>(dx), static_cast<float>(dy));
                }
                m_gameCamera.zoomStep(static_cast<float>(input.scrollDelta().second));
                m_gameCamera.update(ImGui::GetIO().DeltaTime);
            }
        }
        ImGui::End();
    }

    void EditorViewport::draw(bool &visible, EditorDocument &editorDocument, const Selection &selection,
                              EditorAssets &assets)
    {
        const auto &document = editorDocument.data();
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
        if (ImGui::Begin(panels[Viewport], assets.selectedMaterial() ? nullptr : &visible))
        {
            if (const auto &material = assets.selectedMaterial())
            {
                m_dragging = false;
                m_tools.stop();
                m_callbacks.edits.end();
                const auto name = editorDocument.assets().find(material).path.filename().string();
                if (ImGui::Button("Apply"))
                {
                    try
                    {
                        assets.applyMaterial(editorDocument);
                        assets.closeMaterial();
                    }
                    catch (const std::exception &error) { m_callbacks.edits.message(error.what()); }
                }
                ImGui::SameLine();
                if (ImGui::Button("Cancel"))
                {
                    assets.closeMaterial();
                }
                if (ImGui::IsItemHovered()) { ImGui::SetTooltip("Return to scene and discard unsaved material changes"); }
                ImGui::SameLine();
                ImGui::TextUnformatted(name.c_str());
                ImGui::SetNextItemWidth(130.0F);
                ImGui::SliderFloat("Light angle", &m_lightAngle, -180.0F, 180.0F, "%.0f deg");
                if (ImGui::IsItemHovered()) { ImGui::SetTooltip("RMB drag to orbit the sphere. Scroll to zoom."); }
            }
            else
            {
                m_tools.toolbar();
                const auto *preview = findEntity(document, m_previewCamera);
                if (!preview || !preview->components.contains("Camera")) { m_previewCamera = {}; }
                const auto *selectedObject = findEntity(document, selected);
                if (m_previewCamera)
                {
                    if (ImGui::Button("Exit camera preview")) { m_previewCamera = {}; }
                }
                else if (selectedObject && selectedObject->components.contains("Camera") && ImGui::Button("Preview camera"))
                {
                    m_previewCamera = selected;
                    m_tools.stop();
                    m_dragging = false;
                    m_callbacks.edits.end();
                }
            }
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
                if (assets.selectedMaterial())
                {
                    if (hovered && windowFocused && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
                    {
                        const auto &io = ImGui::GetIO();
                        if (ImGui::IsMouseDragging(ImGuiMouseButton_Right))
                        {
                            m_materialCamera.orbitDrag(io.MouseDelta.x, io.MouseDelta.y);
                        }
                        m_materialCamera.zoomStep(io.MouseWheel);
                    }
                    ImGui::End();
                    ImGui::PopStyleVar();
                    return;
                }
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
                if (!m_previewCamera)
                {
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
                draw->AddText({badgeMin.x + 26, badgeMin.y + 6}, IM_COL32(215, 226, 230, 255), m_previewCamera ? "Scene Camera" : "Perspective");
                if (!m_previewCamera && size.x > 460 && size.y > 100)
                {
                    constexpr const char *hint = "RMB  Orbit    MMB  Pan    Scroll  Zoom";
                    const auto textSize = ImGui::CalcTextSize(hint);
                    const ImVec2 hintMin{imageMax.x - textSize.x - 30, imageMax.y - 44};
                    draw->AddRectFilled(hintMin, {imageMax.x - 14, imageMax.y - 14}, IM_COL32(16, 22, 28, 210), 5);
                    draw->AddText({hintMin.x + 8, hintMin.y + 5}, IM_COL32(190, 204, 212, 255), hint);
                }
                const auto &io = ImGui::GetIO();
                const bool active = !m_previewCamera && glfwGetWindowAttrib(m_window.handle(), GLFW_FOCUSED) &&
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
