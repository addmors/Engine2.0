#include "ModelImport.hpp"
#include <engine/assets/AssetStore.hpp>
#include <yaml-cpp/yaml.h>
#include "../core/AtomicFile.hpp"
#include <set>

namespace engine {
namespace fs = std::filesystem;
namespace {
fs::path dependency(const fs::path& root, const fs::path& relative)
{
    const auto local = relative.lexically_normal();
    if (local.empty() || local.has_root_path() || *local.begin() == ".."
        || local.generic_string().contains(':') || local.generic_string().ends_with(".candy-meta.yaml")) {
        throw std::runtime_error("Invalid model dependency: " + relative.string());
    }
    const auto full = root / local;
    const auto resolved = fs::canonical(full).lexically_relative(root);
    if (resolved.empty() || *resolved.begin() == ".." || !fs::is_regular_file(full)) {
        throw std::runtime_error("Model dependency escapes package: " + relative.string());
    }
    return full;
}

FileFilter packageFilter(const fs::path& root)
{
    return [root](std::string_view name) {
        // Never reinterpret a relative Assimp path against the process cwd.
        const fs::path file{name};
        if (!file.is_absolute()) { return false; }
        try {
            dependency(root, file.lexically_relative(root));
            return true;
        } catch (const std::runtime_error&) {
            return false;
        }
    };
}

ImportedModel readSource(const fs::path& path)
{
    const auto root = fs::canonical(path.parent_path());
    auto source = dependency(root, path.filename());
    std::vector<fs::path> clips;
    if (path.filename().string().ends_with(".model.yaml")) {
        const auto yaml = YAML::LoadFile(source.string());
        if (yaml.IsMap() && yaml["version"].as<int>() == 2) {
            AssetRegistry legacy{root};
            legacy.scan();
            return readLegacyModel(legacy, source);
        }
        if (!yaml.IsMap() || yaml["version"].as<int>() != 1) {
            throw std::runtime_error("Unsupported model recipe");
        }
        std::set<std::string> keys;
        for (const auto& field : yaml) {
            const auto key = field.first.as<std::string>();
            if (!keys.insert(key).second || (key != "version" && key != "source"
                && key != "animations" && key != "files")) {
                throw std::runtime_error("Unknown or duplicate model field: " + key);
            }
        }
        source = dependency(root, yaml["source"].as<std::string>());
        for (const auto* key : {"animations", "files"}) {
            const auto entries = yaml[key];
            if (!entries) { continue; }
            if (!entries.IsSequence()) { throw std::runtime_error("Expected a list of model dependencies"); }
            for (const auto& entry : entries) {
                const auto file = dependency(root, entry.as<std::string>());
                if (std::string_view{key} == "animations") { clips.push_back(file); }
            }
        }
    }

    const auto allowRead = packageFilter(root);
    auto model = importScene(source, allowRead);
    if (model.m_meshes.empty()) { throw std::runtime_error("No meshes in " + source.string()); }
    for (const auto& clip : clips) { importClips(clip, allowRead, model.m_animations); }
    return model;
}

void save(const fs::path& path, const YAML::Node& doc)
{
    writeAtomicFile(path, YAML::Dump(doc) + "\n", AssetId::generate().string());
}

YAML::Node nativeModel(const AssetRegistry& registry, const AssetId& model)
{
    if (registry.find(model).type != AssetType::Model) { throw std::runtime_error("Expected model"); }
    auto doc = YAML::LoadFile(registry.source(model).string());
    if (doc["version"].as<int>() != 3) { throw std::runtime_error("Expected native model"); }
    return doc;
}

void writeClips(AssetRegistry& registry, const fs::path& root, const fs::path& folder,
                YAML::Node& doc, const std::vector<Animation>& clips)
{
    size_t index = 0;
    for (const auto& clip : clips) {
        const auto base = "clip-" + std::to_string(index++);
        const auto keys = folder / (base + ".anim");
        saveKeys(root / keys, clip);
        auto settings = encodeClip(clip);
        settings["keyframes"] = registry.import(keys, AssetType::Keyframes).string();
        const auto relative = folder / (base + ".animation.yaml");
        save(root / relative, settings);
        doc["animations"].push_back(registry.import(relative, AssetType::Animation).string());
    }
}

void rollback(AssetRegistry& registry, const fs::path& folder)
{
    std::error_code ignored;
    fs::remove_all(folder, ignored);
    registry.scan(true);
}
} // namespace

AssetId AssetRegistry::importModel(const fs::path& source)
{
    const auto file = fs::absolute(source);
    const auto model = readSource(file);
    auto stem = file.stem();
    if (stem.extension() == ".model") { stem = stem.stem(); }
    YAML::Node doc;
    doc["version"] = 3;
    doc["name"] = stem.string();
    auto folder = stem;
    if (fs::exists(m_root / folder)) { folder += "-" + AssetId::generate().string(); }
    const auto destination = m_root / folder;
    if (!fs::create_directory(destination)) { throw std::runtime_error("Model folder already exists"); }
    try {
        const auto root = fs::canonical(file.parent_path());
        const auto geometry = folder / (stem.string() + ".mesh");
        saveGeometry(m_root / geometry, model.m_meshes);
        doc["geometry"] = import(geometry, AssetType::Mesh).string();
        const auto skeleton = folder / (stem.string() + ".skeleton.yaml");
        save(m_root / skeleton, encodeSkeleton(model));
        doc["skeleton"] = import(skeleton, AssetType::Skeleton).string();
        std::vector<AssetId> materials;
        std::map<std::pair<std::string, bool>, AssetId> textures;
        for (const auto& material : model.m_materials) {
            MaterialDefinition entry;
            entry.m_name = material.name;
            const auto copy = [&](AssetId& key, const std::string& name, bool srgb) {
                if (name.empty()) { return; }
                auto& id = textures[{name, srgb}];
                if (!id) {
                    fs::create_directory(destination / "textures");
                    auto target = folder / "textures" / ("texture-" + std::to_string(textures.size()));
                    if (const auto it = model.m_embedded.find(name); it != model.m_embedded.end()) {
                        if (it->second.starts_with("\x89PNG")) { target += ".png"; }
                        else if (it->second.starts_with("\xFF\xD8")) { target += ".jpg"; }
                        else { throw std::runtime_error("Expected embedded PNG or JPEG"); }
                        writeAtomicFile(m_root / target, it->second, AssetId::generate().string());
                    } else {
                        const auto image = model.m_sourceDir / name;
                        const auto path = dependency(root, image.lexically_relative(root));
                        target += path.extension();
                        fs::copy_file(path, m_root / target);
                    }
                    id = import(target, AssetType::Texture, srgb);
                }
                key = id;
            };
            copy(entry.m_maps[static_cast<size_t>(MaterialMap::Albedo)], material.diffuse, true);
            copy(entry.m_maps[static_cast<size_t>(MaterialMap::Normal)], material.normal, false);
            copy(entry.m_specular, material.specular, false);
            const auto path = folder / ("material-" + std::to_string(materials.size()) + ".material.yaml");
            entry.save(m_root / path);
            materials.push_back(import(path, AssetType::Material));
        }
        for (const auto& mesh : model.m_meshes) {
            YAML::Node binding;
            binding["name"] = mesh.name;
            binding["material"] = materials.at(mesh.materialIndex).string();
            doc["meshes"].push_back(binding);
        }
        doc["animations"] = YAML::Node{YAML::NodeType::Sequence};
        writeClips(*this, m_root, folder, doc, model.m_animations);
        const auto relative = folder / (stem.string() + ".model.yaml");
        save(m_root / relative, doc);
        AssetStore validation{*this};
        Model::decode(doc, *this, validation);
        return import(relative, AssetType::Model);
    } catch (...) {
        rollback(*this, destination);
        throw;
    }
}

void AssetRegistry::importAnimations(const AssetId& model, const fs::path& path)
{
    auto doc = nativeModel(*this, model);
    const auto file = fs::absolute(path);
    std::vector<Animation> clips;
    importClips(file, packageFilter(fs::canonical(file.parent_path())), clips);
    const auto folder = fs::path{"animations-" + AssetId::generate().string()};
    if (!fs::create_directory(m_root / folder)) { throw std::runtime_error("Animation folder already exists"); }
    try {
        writeClips(*this, m_root, folder, doc, clips);
        AssetStore validation{*this};
        Model::decode(doc, *this, validation);
        save(source(model), doc);
    } catch (...) {
        rollback(*this, m_root / folder);
        throw;
    }
}

void AssetRegistry::attachAnimation(const AssetId& model, const AssetId& animation)
{
    auto doc = nativeModel(*this, model);
    for (const auto& ref : doc["animations"]) {
        if (ref.as<std::string>() == animation.string()) { throw std::runtime_error("Clip already attached"); }
    }
    doc["animations"].push_back(animation.string());
    AssetStore validation{*this};
    Model::decode(doc, *this, validation);
    save(source(model), doc);
}
} // namespace engine
