#include "PickingSelfTest.hpp"
#include <engine/geometry/Primitives.hpp>
#include <engine/assets/Image.hpp>
#include <engine/renderers/SceneRenderer.hpp>
#include <engine/ui/Ui.hpp>
#include <engine/platform/Window.hpp>
#include <engine/core/Log.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>
#include <stdexcept>

namespace selftest {
void runPicking(engine::SceneRenderer& renderer, engine::Window& window, engine::Ui& ui, const std::string& root) {
    engine::Window::pollEvents();
    const auto [width, height] = window.framebufferSize();
    renderer.resize(width, height);
    const auto box = renderer.uploadMesh(engine::makeBoxMesh({1.5F, 1.5F, 0.5F}));
    const auto sphere = renderer.uploadMesh(engine::makeSphereMesh(0.75F));
    const auto marker = renderer.uploadMesh(engine::makeBoxMesh({0.3F, 0.3F, 0.3F}));
    struct Release {
        engine::SceneRenderer& renderer;
        engine::MeshHandle box, sphere, marker;
        ~Release() { renderer.releaseMesh(box); renderer.releaseMesh(sphere); renderer.releaseMesh(marker); }
    } release{renderer, box, sphere, marker};
    renderer.setViewportSize(320, 240);
    if (renderer.readPickingId(160, 120)) { throw std::runtime_error("Picking survived viewport resize"); }
    const auto nearModel = glm::translate(glm::mat4{1}, glm::vec3{0, 0, 1});
    const auto farModel = glm::translate(glm::mat4{1}, glm::vec3{0, 0, -1});
    const auto markerModel = glm::translate(glm::mat4{1}, glm::vec3{-2.5F, 2, 0});
    constexpr uint32_t nearId = 0xf1234567U;
    const auto render = [&](bool reverse, bool selected, bool empty, bool selectionEnabled = true, bool hovered = false, bool perspective = false, bool occluded = false, bool nonPickOccluder = false, bool hoverBackground = false) {
        ui.beginFrame();
        ImGui::SetNextWindowPos({20, 60}); ImGui::SetNextWindowSize({370, 300});
        ImGui::Begin("Picking verification", nullptr, ImGuiWindowFlags_NoSavedSettings);
        ImGui::Image(static_cast<ImTextureID>(renderer.viewportTexture()), {320, 240},
            renderer.viewportFlipped() ? ImVec2{0, 1} : ImVec2{0, 0},
            renderer.viewportFlipped() ? ImVec2{1, 0} : ImVec2{1, 1});
        const auto imageMin = ImGui::GetItemRectMin();
        const auto framebufferScale = ImGui::GetIO().DisplayFramebufferScale;
        ImGui::End();
        engine::Environment environment;
        environment.view = glm::lookAt(glm::vec3{0, 0, 8}, glm::vec3{0}, glm::vec3{0, 1, 0});
        environment.projection = glm::ortho(-4.0F, 4.0F, -3.0F, 3.0F, 0.1F, 20.0F);
        environment.cameraPosition = {0, 0, 8};
        if (perspective) { environment.projection = glm::perspective(glm::radians(55.0F), 320.0F / 240.0F, 0.1F, 20.0F); }
        const auto sphereModel = occluded ? glm::translate(glm::mat4{1}, glm::vec3{0, 0, -3})
            : perspective ? nearModel * glm::rotate(glm::mat4{1}, 0.6F, glm::vec3{0, 1, 0})
            * glm::scale(glm::mat4{1}, glm::vec3{1.3F, 0.65F, 0.8F}) : nearModel;
        const auto smallModel = perspective ? markerModel * glm::rotate(glm::mat4{1}, 0.7F, glm::normalize(glm::vec3{1, 1, 0}))
            * glm::scale(glm::mat4{1}, glm::vec3{1.2F, 0.7F, 1.5F}) : markerModel;
        renderer.beginFrame(environment); renderer.beginMainPass();
        if (!empty) {
            renderer.draw(engine::MeshDraw{box, farModel});
            renderer.draw(engine::MeshDraw{sphere, sphereModel});
            renderer.draw(engine::MeshDraw{marker, smallModel});
        }
        renderer.endMainPass();
        if (!empty && selectionEnabled) {
            if (reverse) { renderer.drawSelection({sphere, sphereModel, nearId, selected, hovered}); }
            if (!nonPickOccluder) { renderer.drawSelection({box, farModel, 23, false, hoverBackground}); }
            if (!reverse) { renderer.drawSelection({sphere, sphereModel, nearId, selected, hovered}); }
            renderer.drawSelection({marker, smallModel, 42, selected});
        }
        if (selectionEnabled) { renderer.finishSelection(); }
        renderer.beginOverlayPass(); renderer.endOverlayPass(); renderer.renderUi(ui);
        const auto outlineCapture = root + (hoverBackground ? "/picking-independent-outlines.png" : perspective ? "/picking-perspective.png" : "/picking-outline.png");
        if (selected && !renderer.saveScreenshot(outlineCapture)) { throw std::runtime_error("Picking screenshot failed"); }
        if (selected) {
            const auto image = engine::loadImage(outlineCapture, 4);
            if (!image) { throw std::runtime_error("Cannot decode group outline screenshot"); }
            int markerOutline = 0, sphereOutline = 0;
            for (int y = 0; y < image->height; ++y) {
                for (int x = 0; x < image->width; ++x) {
                    const float localX = static_cast<float>(x) / framebufferScale.x - imageMin.x;
                    const float localY = static_cast<float>(y) / framebufferScale.y - imageMin.y;
                    if (localX < 0 || localX >= 320 || localY < 0 || localY >= 240) { continue; }
                    const auto offset = (static_cast<size_t>(y) * image->width + x) * 4;
                    if (image->pixels[offset] > 220 && image->pixels[offset + 1] > 120
                        && image->pixels[offset + 1] < 210 && image->pixels[offset + 2] < 80) {
                        if (localX < 100) { ++markerOutline; } else { ++sphereOutline; }
                    }
                }
            }
            if (markerOutline < 30 || sphereOutline < 50) { throw std::runtime_error("Group outline missing on box or sphere"); }
            const auto orangeAt = [&](float localX, float localY) {
                const int x = static_cast<int>((imageMin.x + static_cast<float>(localX)) * framebufferScale.x);
                const int y = static_cast<int>((imageMin.y + static_cast<float>(localY)) * framebufferScale.y);
                if (x < 0 || y < 0 || x >= image->width || y >= image->height) { return false; }
                const auto p = (static_cast<size_t>(y) * image->width + x) * 4;
                return image->pixels[p] > 220 && image->pixels[p + 1] > 120
                    && image->pixels[p + 1] < 210 && image->pixels[p + 2] < 80;
            };
            if (!perspective && (!orangeAt(48.0F - 2.0F / framebufferScale.x, 40.0F)
                || orangeAt(48.0F - 5.0F / framebufferScale.x, 40.0F))) {
                throw std::runtime_error("Outline thickness is not approximately three pixels");
            }
        }
        if (hovered) {
            const auto capture = root + (occluded ? "/picking-hover-occluded.png" : selected ? "/picking-selected-hover.png" : "/picking-hover.png");
            if (!renderer.saveScreenshot(capture)) { throw std::runtime_error("Hover screenshot failed"); }
            const auto image = engine::loadImage(capture, 4);
            if (!image) { throw std::runtime_error("Cannot decode hover screenshot"); }
            int cyan = 0, orange = 0;
            for (int y = 0; y < image->height; ++y) {
                for (int x = 0; x < image->width; ++x) {
                    const float lx = static_cast<float>(x) / framebufferScale.x - imageMin.x;
                    const float ly = static_cast<float>(y) / framebufferScale.y - imageMin.y;
                    if (lx < 110 || lx > 210 || ly < 70 || ly > 170) { continue; }
                    const auto p = (static_cast<size_t>(y) * image->width + x) * 4;
                    if (image->pixels[p] < 100 && image->pixels[p + 1] > 160 && image->pixels[p + 2] > 220) { ++cyan; }
                    if (image->pixels[p] > 220 && image->pixels[p + 1] > 120 && image->pixels[p + 1] < 210 && image->pixels[p + 2] < 80) { ++orange; }
                }
            }
            if ((occluded && (cyan != 0 || orange != 0))
                || (!occluded && !selected && (cyan < 50 || orange != 0))
                || (!occluded && selected && (orange < 50 || cyan != 0))) {
                throw std::runtime_error("Hover color or selected-over-hover priority failed");
            }
        }
        renderer.present(window);
    };
    render(false, false, false, false);
    if (renderer.readPickingId(160, 120)) { throw std::runtime_error("Picking active without editor request"); }
    for (const bool reverse : {false, true}) {
        render(reverse, reverse, false);
        if (renderer.readPickingId(160, 120) != nearId || renderer.readPickingId(205, 75) != 23
            || renderer.readPickingId(60, 40) != 42 || renderer.readPickingId(60, 200) != 0
            || renderer.readPickingId(0, 0) != 0 || renderer.readPickingId(-1, 120) != 0
            || renderer.readPickingId(320, 120) != 0 || renderer.readPickingId(160, 240) != 0) {
            throw std::runtime_error("Picking failed: depth/order, silhouette, uint ID, coordinates or background");
        }
    }
    render(false, false, false, true, true);
    if (renderer.readPickingId(160, 120) != nearId) { throw std::runtime_error("Hover changed picking ID"); }
    render(false, true, false, true, true);
    render(false, true, false, true, false, true);
    render(false, true, false, true, false, false, false, false, true);
    render(true, true, false, true, false, false, false, false, true);
    render(false, false, false, true, true, false, true);
    if (renderer.readPickingId(160, 120) != 23) { throw std::runtime_error("Occluded hover changed picking ID"); }
    render(false, false, false, true, true, false, true, true);
    render(false, false, false, false);
    if (renderer.readPickingId(160, 120)) { throw std::runtime_error("Picking remained active after disabling editor request"); }
    render(false, false, true);
    if (renderer.readPickingId(160, 120) || renderer.readPickingId(60, 40)) { throw std::runtime_error("Picking retained removed objects"); }
    renderer.setViewportSize(0, 0);
    if (renderer.readPickingId(160, 120)) { throw std::runtime_error("Hidden viewport retained picking data"); }
    engine::Log::info("GPU picking passed: occlusion, order, silhouette, uint ID, Y direction, bounds, clear and resize");
}
}
