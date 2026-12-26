#pragma once

#include <filesystem>
#include <compare>
#include <map>
#include <string>

namespace engine {

// Canonical persistent ID; zero represents an absent reference.
class AssetId final {
public:
    AssetId() = default;
    [[nodiscard]] static AssetId parse(const std::string& text);
    [[nodiscard]] static AssetId generate();
    [[nodiscard]] const std::string& string() const { return m_text; }
    explicit operator bool() const { return m_text != std::string(32, '0'); }
    auto operator<=>(const AssetId&) const = default;
private:
    std::string m_text = std::string(32, '0');
};

enum class AssetType { Texture, Model, Terrain, Material, Animation, Mesh, Skeleton, Keyframes };
struct AssetRecord {
    AssetId id;
    std::filesystem::path path; // Relative to the asset root.
    AssetType type;
    bool srgb = false;
};

// Explicit imports only. Never changes the working directory or imports on scan.
class AssetRegistry final {
public:
    explicit AssetRegistry(std::filesystem::path assetRoot);
    void scan(bool allowMissingSources = false); // Transactional: malformed/missing sources and duplicate IDs throw.
    AssetId import(const std::filesystem::path& relative, AssetType type, bool srgb = false);
    // Convert source files to native resources.
    AssetId importModel(const std::filesystem::path& source);
    void importAnimations(const AssetId& model, const std::filesystem::path& source);
    void attachAnimation(const AssetId& model, const AssetId& animation);
    [[nodiscard]] const AssetRecord& find(const AssetId& id) const;
    [[nodiscard]] std::filesystem::path source(const AssetId& id) const;
    [[nodiscard]] const std::map<AssetId, AssetRecord>& records() const { return m_records; }
    [[nodiscard]] static std::filesystem::path metadata(const std::filesystem::path& source);
private:
    std::filesystem::path m_root;
    std::map<AssetId, AssetRecord> m_records;
};

} // namespace engine
