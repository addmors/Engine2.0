#include "engine/assets/AssetRegistry.hpp"
#include <yaml-cpp/yaml.h>
#include <algorithm>
#include <array>
#include "../core/AtomicFile.hpp"
#include <optional>
#include <set>
#include <random>
#include <stdexcept>
#include <string_view>

namespace engine {
namespace fs = std::filesystem;
namespace {
constexpr std::array typeNames{"texture", "model", "terrain", "material", "animation", "mesh", "skeleton", "keyframes"};
constexpr std::string_view suffix = ".candy-meta.yaml";
constexpr auto catalog = "candy-assets.yaml";
std::optional<AssetType> nativeType(const fs::path& path)
{
    const auto name = path.filename().string();
    for (auto type : {AssetType::Model, AssetType::Terrain, AssetType::Material, AssetType::Animation, AssetType::Skeleton}) {
        if (name.ends_with("." + std::string{typeNames[static_cast<size_t>(type)]} + ".yaml")) { return type; }
    }
    return {};
}
void require(bool value, const std::string& message)
{
    if (!value) { throw std::runtime_error(message); }
}
fs::path checked(const fs::path& relative)
{
    require(!relative.empty() && !relative.has_root_path(), "Asset path must be relative");
    const auto path = relative.lexically_normal();
    for (const auto& part : path) {
        require(part != "..", "Asset path escapes root");
    }
    require(path != "." && path.filename() != catalog && !path.generic_string().ends_with(suffix), "Invalid asset source path");
    return path;
}
AssetId readId(const YAML::Node& yaml)
{
    const auto id = AssetId::parse(yaml["id"].as<std::string>());
    require(bool(id), "Zero asset ID is reserved");
    return id;
}
AssetRecord read(const YAML::Node& yaml, const fs::path& relative)
{
    const auto type = yaml["type"].as<std::string>();
    const auto found = std::ranges::find(typeNames, type);
    require(found != typeNames.end(), "Unsupported asset type");
    const bool srgb = yaml["srgb"].as<bool>();
    require(type == "texture" || !srgb, "sRGB applies only to textures");
    return {readId(yaml), relative, static_cast<AssetType>(found - typeNames.begin()), srgb};
}
}

AssetId AssetId::parse(const std::string& text)
{
    require(text.size() == 32 && std::ranges::all_of(text, [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    }), "AssetId requires 32 lowercase hexadecimal digits");
    AssetId id;
    id.m_text = text;
    return id;
}
AssetId AssetId::generate()
{
    std::random_device random;
    AssetId id;
    constexpr char hex[] = "0123456789abcdef";
    do {
        for (auto& c : id.m_text) { c = hex[random() & 15U]; }
    } while (!id);
    return id;
}
AssetRegistry::AssetRegistry(fs::path assetRoot) : m_root(fs::absolute(assetRoot).lexically_normal()) {}
fs::path AssetRegistry::metadata(const fs::path& source)
{
    auto result = source;
    result += suffix;
    return result;
}
void AssetRegistry::scan(bool allowMissingSources)
{
    std::map<AssetId, AssetRecord> next;
    require(fs::is_directory(m_root), "Missing asset root: " + m_root.string());
    std::set<fs::path> paths;
    const auto add = [&](const AssetRecord& record) {
        const auto source = m_root / record.path;
        require(allowMissingSources || fs::is_regular_file(source), "Missing asset source: " + source.string());
        const auto [it, inserted] = next.emplace(record.id, record);
        require(inserted, "Duplicate AssetId " + record.id.string() + ": "
            + it->second.path.string() + " and " + record.path.string());
        require(paths.insert(record.path).second, "Duplicate asset path: " + record.path.string());
    };
    for (const auto& entry : fs::recursive_directory_iterator(m_root)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".yaml") { continue; }
        const auto relative = entry.path().lexically_relative(m_root);
        const auto type = nativeType(relative);
        const bool legacy = relative.generic_string().ends_with(suffix);
        if (!type && !legacy && relative.filename() != catalog) { continue; }
        try {
            const auto yaml = YAML::LoadFile(entry.path().string());
            if (type) {
                if (yaml.IsMap() && yaml["id"]) { add({readId(yaml), relative, *type}); }
                continue;
            }
            require(yaml.IsMap() && yaml["version"].as<int>() == 1, "Unsupported metadata version");
            if (legacy) {
                auto name = relative.native();
                name.resize(name.size() - suffix.size());
                add(read(yaml, checked(name)));
                continue;
            }
            require(yaml["files"].IsMap(), "Expected asset file map");
            for (const auto& item : yaml["files"]) {
                const auto name = checked(item.first.as<std::string>());
                require(!name.has_parent_path() && !nativeType(name), "Invalid catalog entry");
                add(read(item.second, relative.parent_path() / name));
            }
        } catch (const std::exception& error) {
            throw std::runtime_error("Asset metadata '" + entry.path().string() + "': " + error.what());
        }
    }
    m_records.swap(next);
}
AssetId AssetRegistry::import(const fs::path& relative, AssetType type, bool srgb)
{
    const auto path = checked(relative);
    const auto sourcePath = m_root / path;
    require(fs::is_regular_file(sourcePath), "Missing asset source: " + sourcePath.string());
    require(static_cast<size_t>(type) < typeNames.size(), "Unsupported asset type");
    require(type == AssetType::Texture || !srgb, "sRGB applies only to textures");
    scan(type == AssetType::Material);
    for (const auto& [id, record] : m_records) {
        if (record.path != path) { continue; }
        require(record.type == type && record.srgb == srgb, "Asset import settings conflict: " + path.string());
        return id;
    }
    auto id = AssetId::generate();
    while (m_records.contains(id)) { id = AssetId::generate(); }
    const auto native = nativeType(path);
    const auto file = native ? sourcePath : sourcePath.parent_path() / catalog;
    YAML::Node doc;
    if (fs::exists(file)) {
        auto documents = YAML::LoadAllFromFile(file.string());
        require(documents.size() == 1 && documents.front().IsMap(), "Expected one asset mapping");
        doc = documents.front();
    }
    if (native) {
        require(*native == type, "Asset import settings conflict: " + path.string());
        doc["id"] = id.string();
    } else {
        doc["version"] = 1;
        auto record = doc["files"][path.filename().string()];
        record["id"] = id.string();
        record["type"] = typeNames[static_cast<size_t>(type)];
        record["srgb"] = srgb;
    }
    writeAtomicFile(file, YAML::Dump(doc) + "\n", id.string());
    m_records.emplace(id, AssetRecord{id, path, type, srgb});
    return id;
}
const AssetRecord& AssetRegistry::find(const AssetId& id) const
{
    const auto it = m_records.find(id);
    require(it != m_records.end(), "Unknown AssetId: " + id.string());
    return it->second;
}
fs::path AssetRegistry::source(const AssetId& id) const { return m_root / find(id).path; }
} // namespace engine
