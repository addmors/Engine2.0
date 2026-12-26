#include "engine/assets/Components.hpp"
#include "SceneSelfTest.hpp"
#include <engine/scene/SceneDocument.hpp>
#include <engine/project/ProjectContext.hpp>
#include <engine/core/Log.hpp>
#include <Windows.h>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace selftest {
namespace {
namespace fs = std::filesystem;
void require(bool ok, const char* message) { if (!ok) { throw std::runtime_error(message); } }
template<class F> void rejects(F action) {
    bool failed = false;
    try { action(); } catch (const std::exception&) { failed = true; }
    require(failed, "Invalid scene accepted");
}
std::string read(const fs::path& file) {
    std::ifstream stream{file, std::ios::binary};
    require(bool(stream), "Cannot read scene test artifact");
    return {std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
}
void write(const fs::path& file, const std::string& value) {
    std::ofstream stream{file, std::ios::binary}; stream << value; stream.close();
    require(bool(stream), "Cannot write scene fixture");
}
std::string replace(std::string value, const std::string& from, const std::string& to) {
    const auto position = value.find(from);
    require(position != std::string::npos, "Missing mutation target");
    value.replace(position, from.size(), to); return value;
}
}
bool runScenes() try {
    using namespace engine;
    const auto root = fs::path{CANDY_ASSETS_DIR}.parent_path();
    const auto directory = fs::temp_directory_path() / ("candy-scene-" + AssetId::generate().string());
    fs::create_directories(directory / "other");
    struct Cleanup {
        fs::path directory;
        ~Cleanup() { std::error_code error; fs::remove_all(directory, error); }
    } cleanup{directory};
    AssetRegistry assets{fs::path{CANDY_ASSETS_DIR} / "tests"}; assets.scan();
    const auto mesh = AssetId::parse("8324f8ea17187fbb0bc4b43864079e98");
    const auto texture = AssetId::parse("10000000000000000000000000000002");
    EntityDescription parent;
    parent.id = {AssetId::parse("20000000000000000000000000000001")};
    for (const char* type : {"Name", "Transform", "Mesh", "Material", "Camera", "Light"}) {
        parent.components.emplace(type, describe(type));
    }
    setProperty(parent.components.at("Name"), "value", std::string{"Quoted: \"name\"\nline"});
    setProperty(parent.components.at("Transform"), "position", glm::vec3{0.123456789F, -7, 9});
    setProperty(parent.components.at("Mesh"), "model", mesh);
    setProperty(parent.components.at("Material"), "texture", texture);
    auto child = parent;
    child.id = {AssetId::parse("20000000000000000000000000000002")}; child.parent = parent.id;
    EntityDescription body;
    body.id = {AssetId::parse("20000000000000000000000000000003")};
    for (const char* type : {"Transform", "Collider", "Rigidbody"}) { body.components.emplace(type, describe(type)); }
    SceneDocument document{1, "Roundtrip", {child, body, parent}};
    const auto first = directory / "first.yaml", second = directory / "second.yaml", bad = directory / "bad.yaml";
    const auto oldScene = directory / "legacy.yaml";
    write(oldScene, R"(version: 1
name: Legacy
entities:
  - id: "20000000000000000000000000000003"
    parent: "00000000000000000000000000000000"
    components:
      Transform: {version: 1, properties: {position: [0, 0, 0], rotation: [0, 0, 0], scale: [1, 1, 1]}}
      Collider: {version: 1, properties: {shape: box, extents: [0.5, 0.5, 0.5]}}
)");
    const auto migrated = SceneDocument::load(oldScene, &assets);
    require(migrated.entities.at(0).components.at("Collider") == describe("Collider"),
        "Legacy collider did not receive default filters");
    document.save(first, &assets);
    const auto loaded = SceneDocument::load(first, &assets);
    std::ranges::sort(document.entities, {}, &EntityDescription::id);
    require(loaded == document, "Roundtrip lost authoring data");
    loaded.save(second, &assets);
    require(read(first) == read(second), "Canonical save is unstable");
    AssetStore store{assets};
    SceneInstance current{first, assets, &store};
    auto& runtime = current.runtime;
    const auto* previousRuntime = runtime.get();
    require(runtime->physics()->bodyCount() == 1, "Missing loaded body");
    const auto entities = runtime->registry().view<const EntityId, const Hierarchy>();
    bool foundChild = false;
    for (const auto [entity, id, hierarchy] : entities.each()) {
        if (id == child.id) {
            require(hierarchy.parent != entt::null && runtime->registry().get<EntityId>(hierarchy.parent) == parent.id, "Parent not restored");
            foundChild = true;
        }
    }
    require(foundChild, "Loaded child missing");
    // Broken or missing visual assets keep their reference and get a placeholder.
    write(directory / "broken.ply", "broken model");
    AssetRegistry brokenAssets{directory};
    const auto brokenId = brokenAssets.import("broken.ply", AssetType::Model);
    AssetStore brokenStore{brokenAssets};
    EntityDescription brokenEntity;
    brokenEntity.components.emplace("Transform", describe("Transform"));
    brokenEntity.components.emplace("Mesh", describe("Mesh"));
    setProperty(brokenEntity.components.at("Mesh"), "model", brokenId);
    SceneDocument brokenDocument{1, "Broken model", {brokenEntity}};
    brokenDocument.save(bad, &brokenAssets);
    SceneInstance withPlaceholder{bad, brokenAssets, &brokenStore};
    const auto placeholder = withPlaceholder.runtime->findEntity(brokenEntity.id);
    require(withPlaceholder.document == brokenDocument &&
        withPlaceholder.runtime->registry().get<ModelPlaceholder>(placeholder).m_mesh.get(),
        "Broken model did not retain a placeholder");
    fs::remove(directory / "broken.ply");
    brokenAssets.scan(true);
    require(SceneDocument::load(bad, &brokenAssets) == brokenDocument,
        "Missing visual source lost the authored reference");
    const auto valid = read(first);
    const auto rejectLoad = [&](const std::string& text) {
        write(bad, text);
        auto currentDocument = loaded;
        rejects([&] { currentDocument.replaceFrom(bad, &assets); });
        rejects([&] { current.open(bad, assets, &store); });
        require(currentDocument == loaded && current.document == loaded && runtime.get() == previousRuntime
            && runtime->physics()->bodyCount() == 1, "Failed load replaced live state");
    };
    rejectLoad("version: [\n");
    rejectLoad(valid + "---\nversion: 1\nname: Ignored\nentities: []\n");
    rejectLoad(replace(valid, "version: 1", "version: 2"));
    rejectLoad("version: 1\nname: Empty\nentities: wrong\n");
    rejectLoad(replace(valid, "name: Roundtrip", "name: Roundtrip\nunknown: true"));
    rejectLoad(replace(valid, "name: Roundtrip", "name: Roundtrip\nname: Duplicate"));
    rejectLoad(replace(valid, "id: \"" + child.id.value.string() + "\"", "id: \"" + parent.id.value.string() + "\""));
    rejectLoad(replace(valid, "parent: \"" + AssetId{}.string() + "\"", "parent: \"" + child.id.value.string() + "\""));
    const auto unknownModel = AssetId::generate();
    write(bad, replace(valid, mesh.string(), unknownModel.string()));
    SceneInstance withMissingModel{bad, assets, &store};
    const auto missingEntity = withMissingModel.runtime->findEntity(parent.id);
    const auto& missingRef = withMissingModel.runtime->registry().get<AssetRef<ModelAsset>>(missingEntity);
    require(missingRef.id() == unknownModel && missingRef.state() == AssetState::Failed &&
        withMissingModel.runtime->registry().get<ModelPlaceholder>(missingEntity).m_mesh.get(),
        "Unknown asset ID did not retain a placeholder");
    rejectLoad(replace(valid, mesh.string(), texture.string()));
    rejectLoad(replace(valid, "position:", "unknown_position:"));
    rejects([&] { (void)SceneDocument::load(directory / "missing.yaml", &assets); });
    auto invalid = loaded; invalid.entities[0].id = {};
    rejects([&] { invalid.save(first, &assets); });
    require(read(first) == valid, "Invalid save destroyed last scene");
    const auto handle = CreateFileW(first.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(handle != INVALID_HANDLE_VALUE, "Cannot lock scene test target");
    auto changed = loaded; changed.name = "Changed";
    bool failed = false;
    try { changed.save(first, &assets); } catch (const std::exception&) { failed = true; }
    CloseHandle(handle);
    require(failed && read(first) == valid, "Failed replacement destroyed old scene");
    for (const auto& item : fs::directory_iterator(directory)) {
        require(!item.path().filename().string().contains(".tmp-"), "Temporary scene leaked");
    }
    changed.save(first, &assets);
    require(SceneDocument::load(first, &assets).name == "Changed", "Valid replacement failed");
    current.open(first, assets, &store);
    require(current.document.name == "Changed" && current.runtime->physics()->bodyCount() == 1,
        "Valid runtime replacement failed");
    rejects([&] { changed.save(directory / "missing" / "scene.yaml", &assets); });
    // Edit the actual demo through the document contract in the test directory.
    const auto project = ProjectContext::load(root / "demo.candy.yaml");
    AssetRegistry demoAssets{project.assetRoot}; demoAssets.scan();
    auto demo = SceneDocument::load(project.startupScene, &demoAssets);
    setProperty(demo.entities.front().components.at("Transform"), "position", glm::vec3{5, 3, 0});
    demo.save(second, &demoAssets);
    const auto saved = SceneDocument::load(second, &demoAssets);
    require(demo == saved, "Saved demo edit lost");
    runtime.reset(); store.close();
    Log::info("Scene selftests passed: stable roundtrip, hierarchy, references, transactional load/save");
    return true;
} catch (const std::exception& error) {
    engine::Log::error("Scene selftest: {}", error.what()); return false;
}
} // namespace selftest
