#include "AssetSelfTest.hpp"
#include <engine/scene/RuntimeWorld.hpp>
#include "TerrainSelfTest.hpp"
#include "systems/PropSystem.hpp"
#include <engine/scene/systems/TransformSystem.hpp>
#include <engine/assets/AssetStore.hpp>
#include <engine/core/Log.hpp>
#include <engine/platform/Window.hpp>
#include <engine/renderers/SceneRenderer.hpp>
#include <engine/scene/SceneDocument.hpp>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <stdexcept>

namespace selftest {
namespace {
namespace fs = std::filesystem;
const fs::path fixtures = fs::path{CANDY_ASSETS_DIR} / "tests";
void require(bool value, const char* message)
{
    if (!value) { throw std::runtime_error(message); }
}
template<class F> void rejects(F&& action, const std::string& diagnostic)
{
    try { action(); }
    catch (const std::exception& error) {
        require(std::string{error.what()}.contains(diagnostic), error.what());
        return;
    }
    throw std::runtime_error("Invalid asset data accepted");
}
void write(const fs::path& path, const std::string& text)
{
    std::ofstream output{path, std::ios::binary};
    output << text;
    output.close();
    require(bool(output), "Cannot write asset fixture");
}
void checkAuthoredRendering(engine::Window& window, engine::SceneRenderer& renderer)
{
    using namespace engine;
    const auto assetRoot = fixtures.parent_path();
    AssetRegistry registry{assetRoot};
    registry.scan();
    AssetStore store{registry, &renderer};
    const auto source = assetRoot.parent_path() / "examples/demo/main.scene.yaml";
    auto scene = SceneDocument::load(source, &registry);
    const auto folder = fs::path{"artifacts/material-maps"} / (renderer.viewportFlipped() ? "gl" : "vulkan");
    fs::create_directories(folder);
    const auto [width, height] = window.framebufferSize();
    renderer.resize(width, height);

    const auto capture = [&](const Scene& runtime, const char* name,
                             const ColliderDraw* xray = nullptr, const MeshDraw* surface = nullptr) {
        const auto& entities = runtime.registry();
        Environment environment;
        require(applySceneCamera(environment, entities, static_cast<float>(width) / static_cast<float>(height)),
            "No authored camera");
        applySceneLighting(environment, entities);
        renderer.beginFrame(environment);
        renderer.beginShadowPass(glm::ortho(-32.0F, 32.0F, -32.0F, 32.0F, 1.0F, 300.0F) *
            sceneLightView(environment.sunDirection, {}));
        drawSceneResources(renderer, entities, environment.cameraPosition);
        renderer.endShadowPass();
        renderer.beginMainPass();
        renderer.drawSky();
        drawSceneResources(renderer, entities, environment.cameraPosition);
        if (surface) { renderer.draw(*surface); }
        renderer.endMainPass();
        renderer.beginOverlayPass();
        if (xray) { renderer.draw(*xray); }
        renderer.endOverlayPass();
        const auto file = (folder / name).string();
        require(renderer.saveScreenshot(file), "Authored screenshot failed");
        renderer.present(window);
        auto image = loadImage(file, 3);
        require(image.has_value(), "Cannot compare authored screenshot");
        return std::move(image->pixels);
    };

    RuntimeWorld drop(SceneDocument::load(source.parent_path() / "drop.scene.yaml", &registry), &store);
    const auto before = capture(drop.scene(), "play-start.png");
    drop.pause(true);
    drop.advance(1);
    require(capture(drop.scene(), "play-paused.png") == before, "Pause changed the rendered scene");
    drop.pause(false);
    for (int i = 0; i < 120; ++i) { drop.advance(1.0F / 60); }
    require(capture(drop.scene(), "play-landed.png") != before, "Physics pose missing from render");

    auto runtime = instantiate(scene.entities, &store);
    const auto original = capture(*runtime, "original.png");
    const auto textured = std::ranges::find_if(scene.entities, [](const auto& entity) {
        return entity.components.contains("Primitive");
    });
    require(textured != scene.entities.end(), "Expected a textured primitive");
    const auto id = std::get<AssetId>(property(textured->components.at("SharedMaterial"), "asset"));
    const auto ref = store.material(id);
    require(ref.get() && ref.get()->m_maps[0].get(), "Expected a shared albedo texture");
    const auto mesh = runtime->registry().get<AssetRef<PrimitiveAsset>>(runtime->findEntity(textured->id));
    for (int cycle = 0; cycle < 3; ++cycle) {
        RuntimeWorld play(scene, &store);
        const auto entity = play.scene().findEntity(textured->id);
        const auto shared = play.scene().registry().get<AssetRef<PrimitiveAsset>>(entity);
        require(shared.get() && shared.get() == mesh.get() && shared.get()->gpu &&
            store.material(id).get() == ref.get(), "Play duplicated GPU resources");
        play.pause(true);
        play.step();
    }
    require(capture(*runtime, "after-stop.png") == original, "Play changed editor rendering");
    auto replacement = ref.get()->m_definition;
    // Keep the same geometry, lighting, camera and PBR scalars to test albedo sampling.
    replacement.m_maps[0] = {};
    auto material = describe("Material");
    setProperty(material, "color", replacement.m_color);
    setProperty(material, "metallic", replacement.m_pbr.metallic);
    setProperty(material, "roughness", replacement.m_pbr.roughness);
    textured->components.erase("SharedMaterial");
    textured->components.emplace("Material", material);
    runtime->removeComponent(textured->id, "SharedMaterial", &store);
    runtime->addComponent(textured->id, material, &store);
    const auto untextured = capture(*runtime, "without-checker.png");
    require(original != untextured, "Changing only the albedo texture did not change the rendered scene");
    auto camera = std::ranges::find_if(scene.entities, [](const auto& entity) {
        return entity.components.contains("Camera");
    });
    require(camera != scene.entities.end(), "Expected a camera");
    setProperty(camera->components.at("Camera"), "fov", 58.0F);
    runtime->setComponent(camera->id, camera->components.at("Camera"), &store);
    const auto edited = capture(*runtime, "edited.png");
    require(edited != untextured, "Changing camera FOV did not change the rendered scene");
    const auto saved = folder / "edited.scene.yaml";
    scene.save(saved, &registry);
    SceneInstance reopened{saved, registry, &store};
    require(capture(*reopened.runtime, "reopened.png") == edited, "Reopening changed the rendered scene");
    Environment environment;
    require(applySceneCamera(environment, reopened.runtime->registry(), 1.0F), "Expected a scene camera");
    const glm::vec3 behindTerrain = environment.cameraPosition - 28.0F * glm::vec3{glm::inverse(environment.view)[2]};
    const auto prop = game::spawnProp(*reopened.runtime, store,
        {PhysicsBodyDesc::Shape::Cylinder, behindTerrain, {0.8F, 1.3F, 0.0F}, 1.0F});
    engine::syncBodyTransforms(*reopened.runtime);
    const auto& entities = reopened.runtime->registry();
    const auto& primitive = entities.get<AssetRef<PrimitiveAsset>>(prop);
    require(primitive.get() && primitive.get()->gpu, "Spawned prop has no shared mesh");
    const auto model = worldMatrix(entities, prop);
    require(glm::abs(glm::length(glm::vec3{model[1]}) - 2.6F) < 0.001F, "Cylinder mesh height differs from its collider");
    require(capture(*reopened.runtime, "prop-occluded.png") == edited, "Terrain did not fully occlude the lit prop");
    const ColliderDraw xray{primitive.get()->gpu, {model}, {0.1F, 1.0F, 0.2F}, 0.30F};
    require(capture(*reopened.runtime, "prop-xray.png", &xray) != edited, "Terrain occluded the X-ray collider");
    const TextureHandle probeTexture = renderer.createTexture({1, 1, 4, {64, 230, 192, 255}});
    require(bool(probeTexture), "PBR probe map upload");
    MeshDraw probe{store.primitive("box").get()->gpu,
        glm::translate(glm::mat4{1}, environment.cameraPosition - 4.0F * glm::vec3{glm::inverse(environment.view)[2]}),
        {0.8F, 0.6F, 0.2F}, {0.6F, 0.65F}};
    const auto plain = capture(*reopened.runtime, "surface-unmapped.png", nullptr, &probe);
    constexpr std::array names{"surface-albedo.png", "surface-normal.png", "surface-metallic.png",
        "surface-roughness.png", "surface-occlusion.png"};
    for (size_t i = 0; i < materialMapCount; ++i) {
        probe.m_maps[i] = probeTexture;
        require(capture(*reopened.runtime, names[i], nullptr, &probe) != plain, names[i]);
        probe.m_maps[i] = {};
    }
    renderer.releaseTexture(probeTexture);
    Log::info("Authored camera, lighting, static models and materials checked in {}", folder.string());
}
}
void modelImportSelfTest();

bool runAssetStore()
{
    const auto directory = fs::temp_directory_path() / ("candy-assets-"
        + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup {
        fs::path path;
        ~Cleanup() { std::error_code ignored; fs::remove_all(path, ignored); }
    } cleanup{directory};
    try {
        modelImportSelfTest();
        fs::create_directories(directory);
        fs::copy(fixtures / "triangle", directory / "triangle", fs::copy_options::recursive);
        fs::copy_file(fixtures / "checker.png", directory / "checker.png");
        engine::AssetRegistry registry{directory};
        const auto meshId = registry.import("triangle/triangle.model.yaml", engine::AssetType::Model);
        const auto imageId = registry.import("checker.png", engine::AssetType::Texture, true);
        require(meshId && imageId && meshId != imageId, "Generated IDs must be distinct and nonzero");
        require(engine::AssetId::parse(imageId.string()) == imageId, "ID round trip");
        require(!engine::AssetId{}, "Zero ID must be absent");
        rejects([] { (void)engine::AssetId::parse("ABC"); }, "32 lowercase");
        rejects([&] { (void)registry.import("../outside", engine::AssetType::Model); }, "escapes");
        require(registry.import("checker.png", engine::AssetType::Texture, true) == imageId, "Import must preserve ID");
        rejects([&] { (void)registry.import("checker.png", engine::AssetType::Texture); }, "settings conflict");
        engine::AssetStore store{registry};
        const auto first = store.texture(imageId);
        const auto second = store.texture(imageId);
        require(first.state() == engine::AssetState::Ready && first.get() == second.get(), "Texture sharing");
        require(first.get()->cpu.width == 2 && first.get()->cpu.height == 2 && !first.get()->gpu, "CPU image decode");
        const auto model = store.model(meshId);
        require(model.get() && !model.get()->cpu.meshes().empty() && model.get()->gpu.empty(), "CPU model decode");
        require(store.model(meshId).get() == model.get(), "Model sharing");
        require(store.texture(meshId).state() == engine::AssetState::Failed, "Typed mismatch must fail");
        require(store.texture(engine::AssetId{}).error().contains("Unknown AssetId"), "Unknown ID diagnostic");
        store.release(imageId);
        require(!first.get() && first.state() == engine::AssetState::Unloaded, "Release invalidates CPU data");
        require(store.texture(imageId).get() && first.get(), "Explicit retry after release");
        store.close();
        require(!first.get() && !model.get(), "Project close invalidates outstanding references");

        const auto materialFile = directory / "test.material.yaml";
        fs::copy_file(fixtures / "checker.png", directory / "linear.png");
        const auto linearId = registry.import("linear.png", engine::AssetType::Texture);
        engine::MaterialDefinition material;
        material.m_maps[0] = imageId;
        for (size_t i = 1; i < engine::materialMapCount; ++i) { material.m_maps[i] = linearId; }
        material.m_color = {0.2F, 0.4F, 0.8F};
        material.save(materialFile);
        const auto materialId = registry.import(materialFile.filename(), engine::AssetType::Material);
        const auto shared = store.material(materialId);
        require(shared.get() && shared.get() == store.material(materialId).get() &&
            shared.get()->m_definition.m_color == material.m_color && shared.get()->m_maps[0].get(), "Shared material load");
        require(engine::MaterialDefinition::load(materialFile).m_maps == material.m_maps, "Material map IDs did not round trip");
        for (size_t i = 1; i < engine::materialMapCount; ++i) {
            require(shared.get()->m_maps[i].get() == store.texture(linearId).get(), "Material maps must share texture storage");
        }
        material.m_pbr.roughness = 0.31F;
        store.saveMaterial(materialId, material);
        require(shared.get() && shared.get()->m_definition.m_pbr.roughness == 0.31F &&
            engine::MaterialDefinition::load(materialFile).m_pbr.roughness == 0.31F, "Saved material is visible to live users");
        auto invalid = material;
        invalid.m_pbr.roughness = -1;
        rejects([&] { store.saveMaterial(materialId, invalid); }, "must be in");
        require(shared.get()->m_definition.m_pbr.roughness == 0.31F &&
            engine::MaterialDefinition::load(materialFile).m_pbr.roughness == 0.31F, "Invalid save changed shared material");
        store.release(imageId);
        require(shared.get() && !shared.get()->m_maps[0].get(), "Released texture is no longer sampled");
        store.release(linearId);
        require(!shared.get()->m_maps[1].get() && !shared.get()->m_maps[4].get(), "Released data maps are no longer sampled");
        store.close();
        require(!shared.get(), "Project close invalidates material references");

        fs::rename(directory / "checker.png", directory / "moved.png");
        const auto catalog = directory / "candy-assets.yaml";
        const auto readCatalog = [&] {
            std::ifstream input{catalog};
            return std::string{std::istreambuf_iterator<char>{input}, {}};
        };
        auto moved = readCatalog();
        moved.replace(moved.find("checker.png"), 11, "moved.png");
        write(catalog, moved);
        registry.scan();
        require(registry.source(materialId) == materialFile, "Material save lost asset ID");
        require(registry.find(imageId).path == "moved.png", "Move with metadata preserves ID");
        require(store.texture(imageId).get(), "Moved source can be loaded");
        fs::copy_file(directory / "moved.png", directory / "copy.png");
        const auto copiedId = registry.import("copy.png", engine::AssetType::Texture, true);
        require(copiedId != imageId, "Copy without metadata gets new ID");
        auto duplicate = readCatalog();
        duplicate.replace(duplicate.find(copiedId.string()), 32, imageId.string());
        write(catalog, duplicate);
        rejects([&] { registry.scan(); }, "Duplicate AssetId");
        require(registry.find(copiedId).path == "copy.png", "Failed scan preserves previous registry");
        write(catalog, moved);
        fs::remove(directory / "copy.png");
        registry.scan();
        rejects([&] { (void)registry.find(copiedId); }, "Unknown AssetId");
        fs::remove(directory / "moved.png");
        rejects([&] { registry.scan(); }, "Missing asset source");
        store.release(imageId);
        const auto missing = store.texture(imageId);
        require(missing.state() == engine::AssetState::Failed && !missing.error().empty(), "Missing file load diagnostic");
        fs::copy_file(fixtures / "checker.png", directory / "moved.png");
        require(store.texture(imageId).state() == engine::AssetState::Failed, "Failed state is cached");
        store.release(imageId);
        require(store.texture(imageId).get(), "Retry restored file");
        write(catalog, "version: 99\n");
        rejects([&] { registry.scan(); }, "Unsupported metadata version");
        write(catalog, "version: [broken");
        rejects([&] { registry.scan(); }, "Asset metadata");
        write(catalog, "version: 1\nfiles:\n  moved.png:\n    id: \"00000000000000000000000000000000\"\n"
            "    type: texture\n    srgb: true\n");
        rejects([&] { registry.scan(); }, "Zero asset ID");
        write(catalog, moved);
        write(directory / "broken.model.yaml", "version: 3\n");
        const auto broken = registry.import("broken.model.yaml", engine::AssetType::Model);
        require(store.model(broken).state() == engine::AssetState::Failed, "Malformed model must fail");
        write(directory / "broken.png", "not an image\n");
        const auto brokenImage = registry.import("broken.png", engine::AssetType::Texture);
        require(store.texture(brokenImage).state() == engine::AssetState::Failed, "Malformed texture must fail");
        engine::AssetRef<engine::ModelAsset> expired;
        {
            engine::AssetStore scoped{registry};
            expired = scoped.model(meshId);
            require(expired.get(), "Scoped resource loaded");
        }
        require(!expired.get(), "Store destruction invalidates references");
        engine::Log::info("Asset store CPU tests passed (identity, metadata, sharing, lifetime, failures)");
        return true;
    } catch (const std::exception& error) {
        engine::Log::error("Asset store CPU test failed: {}", error.what());
        return false;
    }
}

bool runAssetGpu(engine::Window& window, engine::SceneRenderer& renderer)
{
    if (!runTerrainAssets(&renderer, &window)) { return false; }
    try {
        engine::AssetRegistry registry{fixtures};
        registry.scan();
        const auto imageId = engine::AssetId::parse("10000000000000000000000000000002");
        const auto meshId = engine::AssetId::parse("8324f8ea17187fbb0bc4b43864079e98");
        engine::TextureHandle previousTexture;
        engine::MeshHandle previousMesh;
        for (int cycle = 0; cycle < 3; ++cycle) {
            engine::AssetStore store{registry, &renderer};
            const auto texture = store.texture(imageId);
            const auto model = store.model(meshId);
            require(texture.get() && texture.get()->gpu && model.get() && !model.get()->gpu.empty(), "GPU asset upload");
            require(texture.get() == store.texture(imageId).get() && model.get() == store.model(meshId).get(), "GPU asset sharing");
            const auto gpuTexture = texture.get()->gpu;
            const auto gpuMesh = model.get()->gpu.front();
            require(gpuTexture != previousTexture && gpuMesh != previousMesh, "Released handles must never alias new resources");
            previousTexture = gpuTexture;
            previousMesh = gpuMesh;
            engine::Window::pollEvents();
            const auto [width, height] = window.framebufferSize();
            renderer.resize(width, height);
            renderer.beginFrame({});
            renderer.beginMainPass();
            engine::SkinnedDraw draw;
            draw.mesh = gpuMesh;
            draw.textures.fill(gpuTexture);
            draw.bones.emplace_back(1.0F);
            renderer.draw(draw);
            renderer.endMainPass();
            renderer.beginOverlayPass();
            renderer.endOverlayPass();
            renderer.present(window);
            store.close();
            require(!texture.get() && !model.get(), "GPU project close invalidates references");
            renderer.releaseTexture(gpuTexture);
            renderer.releaseMesh(gpuMesh); // Idempotent release.
        }
        engine::AssetRef<engine::TextureAsset> expired;
        {
            engine::AssetStore scoped{registry, &renderer};
            expired = scoped.texture(imageId);
            require(expired.get() && expired.get()->gpu, "GPU scoped upload");
            scoped.release(imageId);
            require(!expired.get(), "GPU explicit release invalidates data");
            require(scoped.texture(imageId).get(), "GPU reload after explicit release");
        }
        require(!expired.get(), "GPU store destruction invalidates references");
        checkAuthoredRendering(window, renderer);
        engine::Log::info("Asset store GPU tests passed (three upload/draw/close cycles, release/reload, destruction)");
        return true;
    } catch (const std::exception& error) {
        engine::Log::error("Asset store GPU test failed: {}", error.what());
        return false;
    }
}
} // namespace selftest
