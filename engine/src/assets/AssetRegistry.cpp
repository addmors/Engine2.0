#include "engine/assets/AssetRegistry.hpp"
#include <yaml-cpp/yaml.h>
#include <algorithm>
#include <fstream>
#include <random>
#include <stdexcept>
#include <string_view>

namespace engine {
namespace fs = std::filesystem;
namespace {
constexpr std::string_view suffix = ".candy-meta.yaml";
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
    require(path != "." && !path.generic_string().ends_with(suffix), "Invalid asset source path");
    return path;
}
AssetRecord read(const fs::path& file, const fs::path& relative)
{
    try {
        const auto yaml = YAML::LoadFile(file.string());
        require(yaml.IsMap() && yaml["version"].as<int>() == 1, "Unsupported metadata version");
        const auto id = AssetId::parse(yaml["id"].as<std::string>());
        require(bool(id), "Zero asset ID is reserved");
        const auto type = yaml["type"].as<std::string>();
        require(type == "texture" || type == "model" || type == "terrain" || type == "material", "Unsupported asset type");
        const bool srgb = yaml["srgb"].as<bool>();
        require(type == "texture" || !srgb, "sRGB applies only to textures");
        return {id, relative, type == "texture" ? AssetType::Texture : type == "model" ? AssetType::Model : type == "terrain" ? AssetType::Terrain : AssetType::Material, srgb};
    } catch (const std::exception& error) {
        throw std::runtime_error("Asset metadata '" + file.string() + "': " + error.what());
    }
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
    for (const auto& entry : fs::recursive_directory_iterator(m_root)) {
        if (!entry.is_regular_file() || !entry.path().generic_string().ends_with(suffix)) { continue; }
        auto sourcePath = entry.path().native();
        sourcePath.resize(sourcePath.size() - suffix.size());
        const fs::path source{sourcePath};
        require(allowMissingSources || fs::is_regular_file(source), "Missing asset source: " + source.string());
        const auto relative = checked(source.lexically_relative(m_root));
        const auto record = read(entry.path(), relative);
        const auto [it, inserted] = next.emplace(record.id, record);
        require(inserted, "Duplicate AssetId " + record.id.string() + ": "
            + it->second.path.string() + " and " + relative.string());
    }
    m_records.swap(next);
}
AssetId AssetRegistry::import(const fs::path& relative, AssetType type, bool srgb)
{
    const auto path = checked(relative);
    const auto sourcePath = m_root / path;
    require(fs::is_regular_file(sourcePath), "Missing asset source: " + sourcePath.string());
    require(type == AssetType::Texture || type == AssetType::Model || type == AssetType::Terrain || type == AssetType::Material, "Unsupported asset type");
    require(type == AssetType::Texture || !srgb, "sRGB applies only to textures");
    const auto meta = metadata(sourcePath);
    if (fs::exists(meta)) {
        scan(type == AssetType::Material);
        const auto existing = read(meta, path);
        require(existing.type == type && existing.srgb == srgb, "Asset import settings conflict: " + meta.string());
        return existing.id;
    }
    scan(type == AssetType::Material);
    auto id = AssetId::generate();
    while (m_records.contains(id)) { id = AssetId::generate(); }
    YAML::Emitter yaml;
    yaml << YAML::BeginMap << YAML::Key << "version" << YAML::Value << 1
         << YAML::Key << "id" << YAML::Value << YAML::DoubleQuoted << id.string()
         << YAML::Key << "type" << YAML::Value << (type == AssetType::Texture ? "texture" : type == AssetType::Model ? "model" : type == AssetType::Terrain ? "terrain" : "material")
         << YAML::Key << "srgb" << YAML::Value << srgb << YAML::EndMap;
    auto temporary = meta;
    temporary += ".tmp-" + id.string();
    try {
        std::ofstream output{temporary, std::ios::binary};
        output << yaml.c_str() << '\n';
        output.close();
        require(bool(output), "Cannot write asset metadata: " + temporary.string());
        // Windows rename fails if the destination already exists.
        fs::rename(temporary, meta);
    } catch (...) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        throw;
    }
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
