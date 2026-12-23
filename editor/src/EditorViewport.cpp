#include "EditorViewport.hpp"
#include "GizmoEdits.hpp"
#include <engine/renderers/SceneRenderer.hpp>
#include "EditorStyle.hpp"

namespace editor::detail
{
    EditorViewport::EditorViewport(engine::Window &sourceWindow, engine::Renderer &sourceRenderer, Callbacks callbacks)
        : window(sourceWindow), renderer(sourceRenderer), m_callbacks(std::move(callbacks))
    {
        camera.target = {0, 2, 0};
        camera.distance = 20;
    }

    void EditorViewport::beginFrame()
    {
        tools.beginFrame();
    }

    void EditorViewport::stop()
    {
        dragging = false;
        tools.stop();
        pickingIds.clear();
        hoveredObject = {};
    }

    void EditorViewport::render(const engine::SceneInstance &scene, const Selection &selection)
    {
        camera.update(ImGui::GetIO().DeltaTime);
        engine::Environment environment;
        environment.view = camera.viewMatrix();
        environment.projection = camera.projectionMatrix(
            viewportHeight > 0 ? static_cast<float>(viewportWidth) / static_cast<float>(viewportHeight) : 1.0F);
        environment.cameraPosition = camera.position();
        renderer.beginFrame(environment);
        if (viewportWidth > 0 && viewportHeight > 0)
        {
            const auto light = glm::ortho(-40.0F, 40.0F, -40.0F, 40.0F, 1.0F, 300.0F) *
                               glm::lookAt(camera.target - glm::normalize(environment.sunDirection) * 100.0F,
                                           camera.target, glm::vec3{0, 1, 0});
            renderer.beginShadowPass(light);
            engine::drawSceneResources(renderer, scene.runtime->registry());
            renderer.endShadowPass();
            renderer.beginMainPass();
            renderer.drawSky();
            engine::drawSceneResources(renderer, scene.runtime->registry());
            renderer.endMainPass();
            pickingIds = engine::drawSceneSelection(renderer, scene.runtime->registry(),
                                                    std::span<const engine::EntityId>{selection.ids}, hoveredObject);
        }
        renderer.beginOverlayPass();
        renderer.endOverlayPass();
    }

    void EditorViewport::draw(bool &visible, const engine::SceneDocument &document, const Selection &selection)
    {
        auto selected = selection.active;
        hoveredObject = {};
        viewportWidth = viewportHeight = 0;
        if (!visible)
        {
            renderer.setViewportSize(0, 0);
            dragging = false;
            tools.stop();
            m_callbacks.edits.end();
            return;
        }
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
        if (ImGui::Begin(panels[0], &visible))
        {
            tools.toolbar();
            const auto size = ImGui::GetContentRegionAvail();
            const auto scale = ImGui::GetIO().DisplayFramebufferScale;
            viewportWidth = std::clamp(static_cast<int>(size.x * scale.x), 0, 8192);
            viewportHeight = std::clamp(static_cast<int>(size.y * scale.y), 0, 8192);
            renderer.setViewportSize(viewportWidth, viewportHeight);
            if (viewportWidth > 0 && viewportHeight > 0 && renderer.viewportTexture())
            {
                const auto uv0 = renderer.viewportFlipped() ? ImVec2{0, 1} : ImVec2{0, 0};
                const auto uv1 = renderer.viewportFlipped() ? ImVec2{1, 0} : ImVec2{1, 1};
                ImGui::Image(static_cast<ImTextureID>(renderer.viewportTexture()), size, uv0, uv1);
                const bool hovered = ImGui::IsItemHovered();
                const bool windowFocused = glfwGetWindowAttrib(window.handle(), GLFW_FOCUSED) != 0;
                if (hovered && windowFocused && !dragging && !tools.active &&
                    !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
                {
                    const auto mouse = ImGui::GetIO().MousePos;
                    const auto min = ImGui::GetItemRectMin();
                    const int x = static_cast<int>((mouse.x - min.x) * static_cast<float>(viewportWidth) / size.x);
                    const int y = static_cast<int>((mouse.y - min.y) * static_cast<float>(viewportHeight) / size.y);
                    const auto id = renderer.readPickingId(x, y);
                    if (id < pickingIds.size())
                    {
                        const auto candidate = pickingIds[id];
                        if (findEntity(document, candidate))
                        {
                            hoveredObject = candidate;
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
                    const auto manipulated = tools.draw(camera,
                        {selected, ImGui::GetItemRectMin(), size, windowFocused, hoveredObject}, matrix);
                    if (manipulated && object)
                    {
                        auto changes = gizmoTransformChanges(document, *object,
                            selection.ids, tools.mode, *manipulated);
                        for (auto &item : changes)
                        {
                            m_callbacks.edits.setComponent(item.id, std::move(item.components.at("Transform")));
                        }
                    }
                    if (tools.clicked)
                    {
                        m_callbacks.select(*tools.clicked, ImGui::GetIO().KeyShift);
                    }
                }
                catch (const std::exception &error)
                {
                    m_callbacks.edits.message(error.what());
                }
                if (hoveredObject && !tools.over && !tools.active)
                {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                }
                if (tools.started)
                {
                    m_callbacks.edits.begin();
                }
                if (tools.finished)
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
                const bool active = glfwGetWindowAttrib(window.handle(), GLFW_FOCUSED) &&
                                    !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
                if (!active ||
                    (!ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)))
                {
                    dragging = false;
                }
                if (active && hovered && !tools.active &&
                    (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle)))
                {
                    dragging = true;
                    ImGui::SetWindowFocus();
                }
                if (!hovered || !ImGui::IsWindowFocused() || tools.active)
                {
                    dragging = false;
                }
                if (dragging)
                {
                    if (ImGui::IsMouseDown(ImGuiMouseButton_Right))
                    {
                        camera.orbitDrag(io.MouseDelta.x, io.MouseDelta.y);
                    }
                    if (ImGui::IsMouseDown(ImGuiMouseButton_Middle))
                    {
                        camera.panDrag(io.MouseDelta.x, io.MouseDelta.y, camera.distance * 0.0015F);
                    }
                }
                if (active && hovered && !tools.active)
                {
                    camera.zoomStep(io.MouseWheel);
                }
            }
        }
        else
        {
            renderer.setViewportSize(0, 0);
            dragging = false;
            tools.stop();
            m_callbacks.edits.end();
        }
        ImGui::End();
        ImGui::PopStyleVar();
    }
}
