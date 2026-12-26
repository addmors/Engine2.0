#include "TerrainSelfTest.hpp"
#include <engine/assets/AssetStore.hpp>
#include <engine/core/Log.hpp>
#include <engine/geometry/Primitives.hpp>
#include <engine/physics/Components.hpp>
#include <engine/platform/Window.hpp>
#include <engine/renderers/SceneRenderer.hpp>
#include <engine/renderers/SceneRenderer.hpp>
#include <engine/scene/SceneDocument.hpp>
#include <fstream>
#include <cmath>
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace selftest {
namespace {
void require(bool ok, const char* message)
{
    if (!ok) { throw std::runtime_error(message); }
}
template<class F> void rejects(F action)
{
    bool failed = false;
    try { action(); } catch (const std::exception&) { failed = true; }
    require(failed, "Invalid terrain accepted");
}
void write(const std::filesystem::path& file, const std::string& text)
{
    std::ofstream output{file, std::ios::binary};
    output << text;
    output.close();
    require(bool(output), "Cannot write terrain fixture");
}

void checkLodSeams()
{
    const auto terrain = engine::Terrain::makeHills(34, 33);
    const auto fine = engine::generateTerrainMesh(terrain, {0, 0}, {16, 33}, 1);
    const auto seamX = fine.aabb.max.x;
    const auto seam = [seamX](const engine::Mesh& mesh) {
        std::vector<std::pair<float, float>> edges;
        for (size_t i = 0; i < mesh.indices.size(); i += 3) {
            for (size_t edge = 0; edge < 3; ++edge) {
                const auto& a = mesh.vertices[mesh.indices[i + edge]].position;
                const auto& b = mesh.vertices[mesh.indices[i + (edge + 1) % 3]].position;
                if (a.x == seamX && b.x == seamX) {
                    edges.emplace_back(std::min(a.z, b.z), std::max(a.z, b.z));
                }
            }
        }
        std::ranges::sort(edges);
        return edges;
    };
    const auto fineEdges = seam(fine);
    require(fineEdges.size() == 33, "Terrain seam should contain one edge per height interval");
    auto previousCount = engine::generateTerrainMesh(terrain, {16, 0}, {33, 33}, 1).indices.size();
    for (const unsigned stride : {2u, 4u}) {
        const auto coarse = engine::generateTerrainMesh(terrain, {16, 0}, {33, 33}, stride);
        require(seam(coarse) == fineEdges, "Mixed terrain LODs must share identical boundary edges");
        require(coarse.indices.size() < previousCount, "Coarser terrain LOD must use fewer triangles");
        previousCount = coarse.indices.size();
    }
}
}

bool runTerrainAssets(engine::SceneRenderer* renderer, engine::Window* window) try
{
    using namespace engine;
    checkLodSeams();
    namespace fs = std::filesystem;
    const auto directory = fs::temp_directory_path() / ("candy-terrain-" + AssetId::generate().string());
    fs::create_directories(directory);
    struct Cleanup {
        fs::path path;
        ~Cleanup() { std::error_code error; fs::remove_all(path, error); }
    } cleanup{directory};
    fs::copy_file(fs::path{CANDY_ASSETS_DIR} / "tests/checker.png", directory / "texture.png");
    AssetRegistry registry{directory};
    const auto texture = registry.import("texture.png", AssetType::Texture);
    std::string yaml = "version: 1\ngenerator: hills\nresolution: 8\nworld_size: 32\ntextures:\n";
    for (int i = 0; i < 5; ++i) { yaml += "  - \"" + texture.string() + "\"\n"; }
    const auto file = directory / "ground.terrain.yaml";
    write(file, yaml);
    const auto id = registry.import("ground.terrain.yaml", AssetType::Terrain);
    registry.scan();
    AssetStore store{registry, renderer};
    const auto ref = store.terrain(id);
    require(ref.get() && ref.get() == store.terrain(id).get(), "Terrain resource must be shared");
    const auto grid = generateTerrainMesh(ref.get()->cpu);
    require(grid.vertices.size() == 64 && grid.indices.size() == 294, "Terrain grid geometry");
    for (const auto& vertex : grid.vertices) {
        require(std::abs(vertex.position.y - ref.get()->cpu.heightAt(vertex.position.x, vertex.position.z)) < 0.001F,
            "Terrain mesh must follow resource heights");
    }
    require(store.model(id).state() == AssetState::Failed && store.terrain(texture).state() == AssetState::Failed,
        "Resource type mismatch must fail");
    EntityDescription object;
    object.components.emplace("Transform", describe("Transform"));
    object.components.emplace("Terrain", describe("Terrain"));
    setProperty(object.components.at("Terrain"), "asset", id);
    SceneDocument document;
    document.name = "Terrain fixture";
    document.entities = {object};
    document.save(directory / "scene.yaml", &registry);
    require(SceneDocument::load(directory / "scene.yaml", &registry) == document, "Terrain scene roundtrip");
    const auto original = document;
    auto second = object;
    second.id = EntityId::generate();
    auto runtime = instantiate(std::vector{object, second}, &store);
    require(runtime->physics()->bodyCount() == 2, "Each terrain instance needs its own collider");
    auto view = runtime->registry().view<const AssetRef<TerrainAsset>, const TerrainCollider>();
    auto it = view.begin();
    const auto first = *it++;
    const auto other = *it;
    require(runtime->registry().get<AssetRef<TerrainAsset>>(first).get()
        == runtime->registry().get<AssetRef<TerrainAsset>>(other).get(), "Instances must share terrain data");
    auto* physics = runtime->physics();
    const auto firstBody = runtime->registry().get<TerrainCollider>(first).body;
    const auto otherBody = runtime->registry().get<TerrainCollider>(other).body;
    auto firstDescription = runtime->registry().get<EntityDescription>(first);
    firstDescription.components.emplace("Name", describe("Name"));
    runtime->addComponent(firstDescription.id, firstDescription.components.at("Name"), &store);
    EntityDescription added;
    added.components.emplace("Transform", describe("Transform"));
    runtime->createEntity(added, &store);
    require(runtime->physics() == physics && physics->bodyCount() == 2
        && runtime->registry().get<TerrainCollider>(first).body == firstBody
        && runtime->registry().get<TerrainCollider>(other).body == otherBody,
        "Unrelated edits must preserve terrain bodies and physics world");
    write(directory / "other.terrain.yaml", yaml);
    const auto otherTerrain = registry.import("other.terrain.yaml", AssetType::Terrain);
    yaml += "id: " + id.string() + "\n";
    setProperty(firstDescription.components.at("Terrain"), "asset", otherTerrain);
    runtime->setComponent(firstDescription.id, firstDescription.components.at("Terrain"), &store);
    require(runtime->findEntity(firstDescription.id) == first && physics->bodyCount() == 2
        && runtime->registry().get<TerrainCollider>(first).body != firstBody
        && runtime->registry().get<TerrainCollider>(other).body == otherBody,
        "Terrain asset edit must replace only its collider");
    auto invalidUpdate = firstDescription;
    setProperty(invalidUpdate.components.at("Terrain"), "asset", texture);
    rejects([&] { runtime->setComponent(firstDescription.id, invalidUpdate.components.at("Terrain"), &store); });
    require(runtime->registry().get<EntityDescription>(first) == firstDescription && physics->bodyCount() == 2,
        "Failed terrain edit must preserve authoring data and colliders");
    const auto withTerrain = firstDescription;
    firstDescription.components.erase("Terrain");
    runtime->removeComponent(firstDescription.id, "Terrain", &store);
    require(!runtime->registry().any_of<TerrainCollider, AssetRef<TerrainAsset>>(first) && physics->bodyCount() == 1,
        "Removing Terrain must release its component and body");
    runtime->addComponent(firstDescription.id, withTerrain.components.at("Terrain"), &store);
    require(physics->bodyCount() == 2 && runtime->registry().get<TerrainCollider>(other).body == otherBody,
        "Adding Terrain must preserve the other instance");
    runtime->removeEntity(added.id);
    runtime->destroyEntity(first);
    require(runtime->physics()->bodyCount() == 1, "Entity removal must release terrain collider");

    const auto draw = [&] {
        if (!renderer || !window) { return; }
        Window::pollEvents();
        const auto [width, height] = window->framebufferSize();
        renderer->resize(width, height);
        renderer->beginFrame({});
        renderer->beginMainPass();
        drawSceneResources(*renderer, runtime->registry(), {});
        renderer->endMainPass();
        renderer->beginOverlayPass();
        renderer->endOverlayPass();
        renderer->present(*window);
    };
    draw();
    store.release(texture);
    require(!ref.get(), "Texture release must invalidate dependent terrain");
    draw(); // Unloaded resource references must never submit stale GPU handles.
    const auto reloaded = store.terrain(id);
    require(reloaded.get() && (!renderer || (reloaded.get()->m_chunks.size() == 1 &&
        std::ranges::all_of(reloaded.get()->m_chunks.front().m_lods, [](MeshHandle mesh) { return bool(mesh); }))),
        "Terrain reload failed");
    draw();
    runtime->registry().destroy(other);
    require(runtime->physics()->bodyCount() == 0, "Raw registry removal must release terrain collider");
    const auto sensor = runtime->physics()->clampSphereTarget({0, 2, 0}, {0, -2, 0}, 0.1F);
    require(!sensor.clamped, "Removed terrain must not leave an IK sensor");
    require(document == original, "Runtime must not mutate terrain authoring data");
    runtime.reset();
    store.close();
    require(!reloaded.get(), "Store close must invalidate terrain references");

    auto bad = object;
    setProperty(bad.components.at("Transform"), "position", glm::vec3{1, 0, 0});
    rejects([&] { validate(std::vector{bad}, &registry); });
    bad = object; bad.components.emplace("Mesh", describe("Mesh"));
    rejects([&] { validate(std::vector{bad}, &registry); });
    bad = object; setProperty(bad.components.at("Terrain"), "asset", texture);
    rejects([&] { validate(std::vector{bad}, &registry); });
    for (const auto& suffix : {"unknown: true\n", "version: 1\n", "---\nversion: 1\n"}) {
        write(file, yaml + suffix);
        require(store.terrain(id).state() == AssetState::Failed, "Malformed terrain YAML accepted");
        store.release(id);
    }
    auto definition = TerrainDefinition{};
    definition.textures.fill(texture);
    definition.resolution = 1; rejects([&] { definition.validate(); });
    definition.resolution = 8; definition.worldSize = -1; rejects([&] { definition.validate(); });
    definition.worldSize = 32; definition.generator = "invalid"; rejects([&] { definition.validate(); });
    definition.generator = "heightmap"; rejects([&] { (void)definition.build(registry); });
    definition.generator = "ramp";
    require(definition.build(registry).resolution() == 8, "Ramp terrain generation");
    // An 8x8 constant RGB BMP, generated without external test assets.
    std::string bitmap(54 + 8 * 8 * 3, char{127});
    std::fill_n(bitmap.begin(), 54, char{0});
    bitmap[0] = 'B'; bitmap[1] = 'M'; bitmap[2] = static_cast<char>(bitmap.size());
    bitmap[10] = 54; bitmap[14] = 40; bitmap[18] = 8; bitmap[22] = 8;
    bitmap[26] = 1; bitmap[28] = 24;
    write(directory / "height.bmp", bitmap);
    definition.heightmap = registry.import("height.bmp", AssetType::Texture);
    definition.generator = "heightmap";
    const auto heights = definition.build(registry);
    require(heights.resolution() == 8 && std::abs(heights.heightAt(0, 0) + 0.15686F) < 0.001F,
        "Heightmap resource generation");
    auto heightmapYaml = yaml;
    heightmapYaml.replace(heightmapYaml.find("generator: hills"), std::string{"generator: hills"}.size(),
        "generator: heightmap\nheightmap: \"" + definition.heightmap.string() + "\"");
    write(file, heightmapYaml);
    const auto heightmapTerrain = store.terrain(id);
    require(heightmapTerrain.get(), "Heightmap terrain load failed");
    store.release(definition.heightmap);
    require(!heightmapTerrain.get(), "CPU-only heightmap release must invalidate dependent terrain");
    require(store.terrain(id).get(), "Heightmap terrain reload failed");
    store.release(id);
    for (const auto& field : {"resolution", "world_size"}) {
        auto malformed = yaml;
        const auto begin = malformed.find(std::string{field} + ": ");
        const auto end = malformed.find('\n', begin);
        malformed.replace(begin, end - begin, std::string{field} + ": broken");
        write(file, malformed);
        rejects([&] { (void)TerrainDefinition::load(file); });
    }
    write(file, yaml);
    SceneInstance current{directory / "scene.yaml", registry, &store};
    const auto* previous = current.runtime.get();
    store.release(id);
    write(file, yaml + "unknown: true\n");
    rejects([&] { current.open(directory / "scene.yaml", registry, &store); });
    require(current.runtime.get() == previous && current.document == document && current.runtime->physics()->bodyCount() == 1,
        "Failed terrain loading must preserve the current scene");
    current.runtime.reset();
    store.release(id);
    write(file, yaml);
    AssetRef<TerrainAsset> expired;
    { AssetStore scoped{registry, renderer}; expired = scoped.terrain(id); require(expired.get(), "Scoped terrain load"); }
    require(!expired.get(), "Store destruction must invalidate terrain references");
    Log::info("Terrain resource tests passed ({}, sharing, scene roundtrip, independent colliders, unload/reload, YAML failures)",
        renderer ? "GPU" : "CPU");
    return true;
} catch (const std::exception& error) {
    engine::Log::error("Terrain resource selftest: {}", error.what());
    return false;
}
}
