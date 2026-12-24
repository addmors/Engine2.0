#pragma once

#include <array>
#include <filesystem>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>

#include <engine/assets/Image.hpp>
#include <engine/core/Log.hpp>
#include <engine/renderers/SceneRenderer.hpp>

namespace selftest {

// Uses the already initialized renderer and shadow state of the baseline scene.
inline bool runRendererContractTest(engine::SceneRenderer& renderer, engine::Window& window,
    engine::MeshHandle skinnedMesh, std::array<engine::TextureHandle, 3> textures,
    const engine::Environment& environment, const glm::mat4& model,
    std::vector<glm::mat4> animatedBones, const std::string& directory = "artifacts/vulkan-baseline")
{
    if (!skinnedMesh || animatedBones.empty()) {
        engine::Log::error("renderer contract test requires a skinned mesh and animated bones");
        return false;
    }
    std::filesystem::create_directories(directory);
    const engine::SkinnedDraw identity{skinnedMesh, model, textures, std::vector<glm::mat4>(animatedBones.size(), glm::mat4{1.0F})};
    const engine::SkinnedDraw animated{skinnedMesh, model, textures, animatedBones};
    // The packet must remain valid after its source storage has been released.
    animatedBones.clear();
    animatedBones.shrink_to_fit();

    const auto capture = [&](const engine::SkinnedDraw& packet, const std::string& path) {
        renderer.beginFrame(environment);
        renderer.beginMainPass();
        renderer.drawSky();
        renderer.draw(packet);
        renderer.endMainPass();
        renderer.beginOverlayPass();
        renderer.endOverlayPass();
        const bool saved = renderer.saveScreenshot(path);
        renderer.present(window);
        return saved;
    };
    const std::string pathA1 = directory + "/contract_A1.png";
    const std::string pathB = directory + "/contract_B.png";
    const std::string pathA2 = directory + "/contract_A2.png";
    if (!capture(identity, pathA1) || !capture(animated, pathB) || !capture(identity, pathA2)) {
        return false;
    }
    const auto imageA1 = engine::loadImage(pathA1, 4);
    const auto imageB = engine::loadImage(pathB, 4);
    const auto imageA2 = engine::loadImage(pathA2, 4);
    if (!imageA1 || !imageB || !imageA2) {
        engine::Log::error("renderer contract test could not reload its screenshots");
        return false;
    }
    const bool sameDimensions = imageA1->width == imageB->width
        && imageA1->height == imageB->height && imageA1->width == imageA2->width
        && imageA1->height == imageA2->height;
    const bool reset = sameDimensions && !imageA1->pixels.empty()
        && imageA1->pixels == imageA2->pixels;
    const bool distinct = sameDimensions && imageA1->pixels != imageB->pixels;
    if (!reset || !distinct) {
        engine::Log::error("renderer contract palettes: reset={}, distinct={}", reset, distinct);
        return false;
    }

    // Material factors must affect the rendered image and reset per draw.
    auto metal = identity;
    metal.material = {1.0F, 0.15F};
    auto rough = identity;
    rough.material = {1.0F, 0.95F};
    const std::string metalPath = directory + "/contract_metal.png";
    const std::string roughPath = directory + "/contract_rough.png";
    const std::string resetPath = directory + "/contract_material_reset.png";
    if (!capture(metal, metalPath) || !capture(rough, roughPath) || !capture(identity, resetPath)) {
        return false;
    }
    const auto metalImage = engine::loadImage(metalPath, 4);
    const auto roughImage = engine::loadImage(roughPath, 4);
    const auto resetImage = engine::loadImage(resetPath, 4);
    if (!metalImage || !roughImage || !resetImage
        || metalImage->pixels == imageA1->pixels
        || metalImage->pixels == roughImage->pixels
        || resetImage->pixels != imageA1->pixels) {
        engine::Log::error("renderer contract PBR material variation/reset failed");
        return false;
    }
    engine::Log::info("renderer contract PBR passed: metallic, roughness, material reset");

    auto left = identity;
    auto right = animated;
    left.model = glm::translate(glm::mat4{1.0F}, glm::vec3{-1.0F, 0.0F, 0.0F}) * model;
    right.model = glm::translate(glm::mat4{1.0F}, glm::vec3{1.0F, 0.0F, 0.0F}) * model;
    renderer.beginFrame(environment);
    renderer.beginMainPass();
    renderer.drawSky();
    renderer.draw(left);
    renderer.draw(right);
    renderer.endMainPass();
    renderer.beginOverlayPass();
    renderer.endOverlayPass();
    const bool pairSaved = renderer.saveScreenshot(directory + "/contract_two_palettes.png");
    renderer.present(window);
    if (!pairSaved) {
        return false;
    }
    engine::Log::info("renderer contract palettes passed: reset, distinct poses, owned packet storage");
    return true;
}

} // namespace selftest
