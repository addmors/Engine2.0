#include <engine/scene/SceneDocument.hpp>
#include <yaml-cpp/yaml.h>
#include <Windows.h>
#include <algorithm>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>
#include <system_error>

namespace engine {
namespace {
void check(bool ok, const std::string& message) {
    if (!ok) { throw std::runtime_error(message); }
}
void keys(const YAML::Node& node, std::initializer_list<const char*> allowed) {
    check(node.IsMap(), "Expected mapping");
    std::set<std::string> seen;
    for (const auto& item : node) {
        const auto key = item.first.as<std::string>();
        check(seen.insert(key).second, "Duplicate field: " + key);
        check(std::ranges::any_of(allowed, [&](const char* value) { return key == value; }), "Unknown field: " + key);
    }
    for (const auto* key : allowed) { check(bool(node[key]), std::string{"Missing field: "} + key); }
}
void validateDocument(const SceneDocument& document, const AssetRegistry* assets) {
    check(document.version == 1, "Unsupported scene version");
    check(!document.name.empty() && document.name.size() <= 1024, "Invalid scene name");
    validate(document.entities, assets);
}
PropertyValue read(const YAML::Node& node, const PropertyValue& initial) {
    switch (initial.index()) {
    case 0: return node.as<std::string>();
    case 1: return node.as<float>();
    case 2:
        check(node.IsSequence() && node.size() == 3, "Expected vec3");
        return glm::vec3{node[0].as<float>(), node[1].as<float>(), node[2].as<float>()};
    case 3: return AssetId::parse(node.as<std::string>());
    default: throw std::runtime_error("Unknown property type");
    }
}
void write(YAML::Emitter& out, const PropertyValue& value) {
    std::visit([&](const auto& item) {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, glm::vec3>) {
            out << YAML::Flow << YAML::BeginSeq << item.x << item.y << item.z << YAML::EndSeq;
        } else if constexpr (std::is_same_v<T, AssetId>) {
            out << YAML::DoubleQuoted << item.string();
        } else { out << item; }
    }, value);
}
}
SceneDocument SceneDocument::load(const std::filesystem::path& file, const AssetRegistry* assets) {
    try {
        std::ifstream input{file, std::ios::binary};
        check(bool(input), "Cannot open scene");
        const auto documents = YAML::LoadAll(input);
        check(documents.size() == 1, "Expected exactly one YAML document");
        const auto root = documents.front();
        check(root.IsMap() && bool(root["version"]), "Missing scene version");
        check(root["version"].as<unsigned>() == 1, "Unsupported scene version");
        keys(root, {"version", "name", "entities"});
        SceneDocument document;
        document.name = root["name"].as<std::string>();
        const auto entities = root["entities"];
        check(entities.IsSequence(), "entities must be a sequence");
        for (const auto& entityNode : entities) {
            keys(entityNode, {"id", "parent", "components"});
            EntityDescription entity;
            entity.id = {AssetId::parse(entityNode["id"].as<std::string>())};
            entity.parent = {AssetId::parse(entityNode["parent"].as<std::string>())};
            const auto components = entityNode["components"];
            check(components.IsMap(), "components must be a mapping");
            for (const auto& entry : components) {
                const auto type = entry.first.as<std::string>();
                check(!entity.components.contains(type), "Duplicate component: " + type);
                auto component = describe(type);
                keys(entry.second, {"version", "properties"});
                component.version = entry.second["version"].as<unsigned>();
                const auto properties = entry.second["properties"];
                check(properties.IsMap(), "properties must be a mapping");
                std::set<std::string> seen;
                for (const auto& field : properties) {
                    const auto key = field.first.as<std::string>();
                    check(seen.insert(key).second, "Duplicate property: " + key);
                    check(component.properties.contains(key), "Unknown property: " + key);
                    component.properties.at(key) = read(field.second, component.properties.at(key));
                }
                check(seen.size() == component.properties.size(), "Missing component property");
                validate(component);
                entity.components.emplace(type, std::move(component));
            }
            document.entities.push_back(std::move(entity));
        }
        validateDocument(document, assets);
        std::ranges::sort(document.entities, {}, &EntityDescription::id);
        return document;
    } catch (const std::exception& error) {
        throw std::runtime_error("Scene '" + file.string() + "': " + error.what());
    }
}
void SceneDocument::replaceFrom(const std::filesystem::path& file, const AssetRegistry* assets) {
    auto candidate = load(file, assets);
    *this = std::move(candidate);
}
void SceneDocument::save(const std::filesystem::path& file, const AssetRegistry* assets) const {
    std::filesystem::path temporary;
    bool ownsTemporary = false;
    try {
        validateDocument(*this, assets);
        YAML::Emitter out;
        out.SetFloatPrecision(std::numeric_limits<float>::max_digits10);
        out << YAML::BeginMap << YAML::Key << "version" << YAML::Value << version;
        out << YAML::Key << "name" << YAML::Value << name;
        out << YAML::Key << "entities" << YAML::Value << YAML::BeginSeq;
        auto ordered = entities;
        std::ranges::sort(ordered, {}, &EntityDescription::id);
        for (const auto& entity : ordered) {
            out << YAML::BeginMap << YAML::Key << "id" << YAML::Value << YAML::DoubleQuoted << entity.id.value.string();
            out << YAML::Key << "parent" << YAML::Value << YAML::DoubleQuoted << entity.parent.value.string();
            out << YAML::Key << "components" << YAML::Value << YAML::BeginMap;
            for (const auto& [type, component] : entity.components) {
                out << YAML::Key << type << YAML::Value << YAML::BeginMap;
                out << YAML::Key << "version" << YAML::Value << component.version;
                out << YAML::Key << "properties" << YAML::Value << YAML::BeginMap;
                for (const auto& [field, value] : component.properties) {
                    out << YAML::Key << field << YAML::Value; write(out, value);
                }
                out << YAML::EndMap << YAML::EndMap;
            }
            out << YAML::EndMap << YAML::EndMap;
        }
        out << YAML::EndSeq << YAML::EndMap;
        check(out.good(), out.GetLastError());
        const auto destination = std::filesystem::absolute(file).lexically_normal();
        temporary = destination;
        temporary += ".tmp-" + AssetId::generate().string();
        const std::string text = std::string{out.c_str()} + "\n";
        // Unique sibling, exclusively created. Never truncate the destination.
        const auto handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
            CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        check(handle != INVALID_HANDLE_VALUE, "Cannot create temporary scene");
        ownsTemporary = true;
        DWORD written = 0;
        const bool wrote = text.size() <= std::numeric_limits<DWORD>::max()
            && WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr)
            && written == text.size() && FlushFileBuffers(handle);
        const bool closed = CloseHandle(handle) != 0;
        check(wrote && closed, "Cannot write/flush temporary scene");
        // Atomic same-volume replacement. An error leaves the old file intact.
        if (!MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Cannot replace scene");
        }
        temporary.clear();
    } catch (const std::exception& error) {
        if (ownsTemporary && !temporary.empty()) { std::error_code ignored; std::filesystem::remove(temporary, ignored); }
        throw std::runtime_error("Save scene '" + file.string() + "': " + error.what());
    }
}
SceneInstance::SceneInstance(const std::filesystem::path& file, const AssetRegistry& registry, AssetStore* assets) {
    open(file, registry, assets);
}
void SceneInstance::open(const std::filesystem::path& file, const AssetRegistry& registry, AssetStore* assets) {
    auto candidate = SceneDocument::load(file, &registry);
    auto world = instantiate(candidate.entities, assets);
    document = std::move(candidate);
    runtime = std::move(world);
}
} // namespace engine
