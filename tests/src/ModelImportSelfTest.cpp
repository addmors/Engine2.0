#include <engine/assets/AssetStore.hpp>
#include <fstream>
#include <stdexcept>

namespace selftest {
void modelImportSelfTest()
{
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / ("candy-model-" + engine::AssetId::generate().string());
    const auto external = root / "external";
    const auto project = root / "assets";
    fs::create_directories(external);
    fs::create_directory(project);
    try {
        // One triangle weighted entirely to one joint with a two-key translation.
        const float positions[]{0,0,0, 1,0,0, 0,1,0};
        const unsigned char joints[12]{};
        const float weights[]{1,0,0,0, 1,0,0,0, 1,0,0,0};
        const float bind[]{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        const float keys[]{0,1, 0,0,0, 0,1,0};
        std::ofstream binary{external / "rig.bin", std::ios::binary};
        const auto append = [&](const auto& data) {
            binary.write(reinterpret_cast<const char*>(data), sizeof(data));
        };
        append(positions);
        append(joints);
        append(weights);
        append(bind);
        append(keys);
        binary.close();
        fs::copy_file(fs::path{CANDY_ASSETS_DIR} / "tests/checker.png", external / "skin.png");
        std::ofstream{external / "rig.gltf"} << R"({
          "asset":{"version":"2.0"},
          "buffers":[{"byteLength":192,"uri":"rig.bin"}],
          "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},
            {"buffer":0,"byteOffset":36,"byteLength":12},
            {"buffer":0,"byteOffset":48,"byteLength":48},
            {"buffer":0,"byteOffset":96,"byteLength":64},
            {"buffer":0,"byteOffset":160,"byteLength":8},
            {"buffer":0,"byteOffset":168,"byteLength":24}],
          "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},
            {"bufferView":1,"componentType":5121,"count":3,"type":"VEC4"},
            {"bufferView":2,"componentType":5126,"count":3,"type":"VEC4"},
            {"bufferView":3,"componentType":5126,"count":1,"type":"MAT4"},
            {"bufferView":4,"componentType":5126,"count":2,"type":"SCALAR","min":[0],"max":[1]},
            {"bufferView":5,"componentType":5126,"count":2,"type":"VEC3"}],
          "images":[{"uri":"skin.png"}],"textures":[{"source":0}],
          "materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}],
          "meshes":[{"primitives":[{"material":0,"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2}}]}],
          "nodes":[{"mesh":0,"skin":0},{"name":"hip"}],
          "skins":[{"joints":[1],"inverseBindMatrices":3}],
          "animations":[{"name":"jump","samplers":[{"input":4,"output":5}],
            "channels":[{"sampler":0,"target":{"node":1,"path":"translation"}}]}],
          "scenes":[{"nodes":[0,1]}],"scene":0
        })";
        fs::copy_file(external / "rig.gltf", external / "clip.gltf");
        const auto recipe = external / "hero.model.yaml";
        std::ofstream{recipe} << "version: 1\nsource: rig.gltf\nanimations: [clip.gltf]\n";
        engine::AssetRegistry registry{project};
        const auto legacy = external / "legacy.model.yaml";
        std::ofstream{legacy} << R"(version: 2
root: {name: hip, transform: "1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1", meshes: [0], children: []}
bones: []
materials: [{name: Plain}]
meshes:
  - name: Face
    material: 0
    vertices: >-
      0 0 0 0 0 1 0 0 1 0 0 -1 -1 -1 -1 0 0 0 0
      1 0 0 0 0 1 1 0 1 0 0 -1 -1 -1 -1 0 0 0 0
      0 1 0 0 0 1 0 1 1 0 0 -1 -1 -1 -1 0 0 0 0
    indices: 0 1 2
animations: []
)";
        const auto converted = registry.importModel(legacy);
        const auto id = registry.importModel(recipe);
        const auto importedCount = registry.records().size();
        std::ofstream{recipe} << "version: 1\nsource: ../outside.gltf\n";
        bool rejected = false;
        try { registry.importModel(recipe); }
        catch (const std::exception&) { rejected = true; }
        if (!rejected || registry.records().size() != importedCount) { throw std::runtime_error("Invalid package accepted"); }
        registry.importAnimations(id, external / "clip.gltf");
        const auto another = registry.importModel(external / "rig.gltf");
        {
            engine::AssetRegistry sources{external};
            const auto raw = sources.import("rig.gltf", engine::AssetType::Model);
            engine::AssetStore runtime{sources};
            if (runtime.model(raw).state() != engine::AssetState::Failed) {
                throw std::runtime_error("Runtime accepted a glTF source as a native model");
            }
        }
        engine::AssetId clip;
        for (const auto& [key, record] : registry.records()) {
            if (record.type == engine::AssetType::Animation && record.path.parent_path() == registry.find(id).path.parent_path()) {
                clip = key;
            }
        }
        registry.attachAnimation(another, clip);
        const auto count = registry.records().size();
        std::ifstream input{external / "clip.gltf"};
        std::string incompatible{std::istreambuf_iterator<char>{input}, {}};
        input.close();
        incompatible.replace(incompatible.find("hip"), 3, "missing");
        std::ofstream{external / "bad.gltf"} << incompatible;
        rejected = false;
        try { registry.importAnimations(id, external / "bad.gltf"); }
        catch (const std::exception&) { rejected = true; }
        if (!rejected || registry.records().size() != count) { throw std::runtime_error("Incompatible clip accepted"); }
        for (const auto& entry : fs::recursive_directory_iterator(project)) {
            if (entry.is_regular_file() && entry.path().extension() != ".yaml" && entry.path().extension() != ".png"
                && entry.path().extension() != ".mesh" && entry.path().extension() != ".anim") {
                throw std::runtime_error("Exchange file copied into project");
            }
        }
        // Relocation must only require moving the resource and its metadata together.
        for (const auto& [key, record] : registry.records()) {
            if (key != clip && record.type != engine::AssetType::Texture) { continue; }
            const auto original = registry.source(key);
            const auto moved = project / (key.string() + (key == clip ? ".animation.yaml" : ".png"));
            fs::rename(original, moved);
            fs::rename(registry.metadata(original), registry.metadata(moved));
        }
        fs::remove_all(external);
        registry.scan();
        engine::AssetStore store{registry};
        const auto migrated = store.model(converted);
        if (!migrated.get() || migrated.get()->cpu.meshes().at(0).vertices.at(2).position.y != 1.0F) {
            throw std::runtime_error("Legacy conversion failed");
        }
        const auto ref = store.model(id);
        if (!ref.get()) { throw std::runtime_error(ref.error()); }
        const auto& model = ref.get()->cpu;
        if (model.boneCount() != 1 || !model.bones().contains("hip")
            || model.meshes().at(0).vertices.at(0).boneWeights[0] != 1.0F
            || ref.get()->skinMaps(0)[0]->cpu.width != 2
            || !store.model(another).get() || store.model(another).get()->cpu.animations().size() != 2
            || model.animations().size() != 3 || model.animations().back().name != "jump"
            || model.animations().back().channels.at(0).positions.size() != 2
            || model.animations().back().channels.at(0).positions.back().value.y != 1.0F
            || store.model(id).get() != ref.get()) {
            throw std::runtime_error("Model package lost skin weights, bones or clips");
        }
        const auto material = ref.get()->m_materials.at(0);
        auto changed = material.get()->m_definition;
        changed.m_color = {0.25F, 0.5F, 0.75F};
        store.saveMaterial(material.id(), changed);
        if (ref.get()->m_materials.at(0).get()->m_definition.m_color != changed.m_color) {
            throw std::runtime_error("Model did not see material edit");
        }
        const auto folder = registry.find(id).path.parent_path();
        for (const auto& [key, record] : registry.records()) {
            if (record.path.parent_path() != folder) { continue; }
            const bool geometry = record.type == engine::AssetType::Mesh;
            if (!geometry && record.type != engine::AssetType::Keyframes) { continue; }
            const auto file = registry.source(key);
            if (geometry) {
                auto meshes = engine::loadGeometry(file);
                meshes.at(0).vertices.at(0).boneWeights[0] = 0.75F;
                engine::saveGeometry(file, meshes);
                if (engine::loadGeometry(file).at(0).vertices.at(0).boneWeights[0] != 0.75F) {
                    throw std::runtime_error("Mesh weight edit failed");
                }
            }
            std::ifstream stream(file, std::ios::binary);
            const std::string bytes{std::istreambuf_iterator<char>{stream}, {}};
            stream.close();
            const auto reject = [&](const std::string& corrupted) {
                std::ofstream(file, std::ios::binary) << corrupted;
                engine::AssetStore fresh{registry};
                if (fresh.model(id).state() != engine::AssetState::Failed) {
                    throw std::runtime_error("Malformed binary accepted");
                }
                std::ofstream(file, std::ios::binary) << bytes;
            };
            for (size_t offset : {0u, 4u, 8u, 12u, 16u, 20u}) {
                auto corrupted = bytes;
                corrupted.replace(offset, 4, 4, '\xff');
                reject(corrupted);
            }
            reject(bytes.substr(0, bytes.size() - 1));
            reject(bytes + "x");
        }
        store.close();
        if (ref.get()) { throw std::runtime_error("Model survived project close"); }
    } catch (...) {
        std::error_code ignored;
        fs::remove_all(root, ignored);
        throw;
    }
    fs::remove_all(root);
}
} // namespace selftest
