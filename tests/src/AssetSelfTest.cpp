#include "AssetSelfTest.hpp"
#include "TerrainSelfTest.hpp"
#include <engine/assets/AssetStore.hpp>
#include <engine/core/Log.hpp>
#include <engine/platform/Window.hpp>
#include <engine/renderers/SceneRenderer.hpp>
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
}
bool runAssetStore()
{
    const auto directory = fs::temp_directory_path() / ("candy-assets-"
        + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup {
        fs::path path;
        ~Cleanup() { std::error_code ignored; fs::remove_all(path, ignored); }
    } cleanup{directory};
    try {
        fs::create_directories(directory);
        fs::copy_file(fixtures / "triangle.ply", directory / "triangle.ply");
        fs::copy_file(fixtures / "checker.png", directory / "checker.png");
        engine::AssetRegistry registry{directory};
        const auto meshId = registry.import("triangle.ply", engine::AssetType::Model);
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

        fs::rename(directory / "checker.png", directory / "moved.png");
        fs::rename(engine::AssetRegistry::metadata(directory / "checker.png"),
            engine::AssetRegistry::metadata(directory / "moved.png"));
        registry.scan();
        require(registry.find(imageId).path == "moved.png", "Move with metadata preserves ID");
        require(store.texture(imageId).get(), "Moved source can be loaded");
        fs::copy_file(directory / "moved.png", directory / "copy.png");
        const auto copiedId = registry.import("copy.png", engine::AssetType::Texture, true);
        require(copiedId != imageId, "Copy without metadata gets new ID");
        fs::copy_file(engine::AssetRegistry::metadata(directory / "moved.png"),
            engine::AssetRegistry::metadata(directory / "copy.png"), fs::copy_options::overwrite_existing);
        rejects([&] { registry.scan(); }, "Duplicate AssetId");
        require(registry.find(copiedId).path == "copy.png", "Failed scan preserves previous registry");
        fs::remove(engine::AssetRegistry::metadata(directory / "copy.png"));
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
        write(engine::AssetRegistry::metadata(directory / "moved.png"), "version: 99\n");
        rejects([&] { registry.scan(); }, "Unsupported metadata version");
        write(engine::AssetRegistry::metadata(directory / "moved.png"), "version: [broken");
        rejects([&] { registry.scan(); }, "Asset metadata");
        write(engine::AssetRegistry::metadata(directory / "moved.png"),
            "version: 1\nid: \"00000000000000000000000000000000\"\ntype: texture\nsrgb: true\n");
        rejects([&] { registry.scan(); }, "Zero asset ID");
        fs::remove(engine::AssetRegistry::metadata(directory / "moved.png"));
        write(directory / "broken.ply", "this is not a model\n");
        const auto broken = registry.import("broken.ply", engine::AssetType::Model);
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
        const auto meshId = engine::AssetId::parse("10000000000000000000000000000001");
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
        engine::Log::info("Asset store GPU tests passed (three upload/draw/close cycles, release/reload, destruction)");
        return true;
    } catch (const std::exception& error) {
        engine::Log::error("Asset store GPU test failed: {}", error.what());
        return false;
    }
}
} // namespace selftest
