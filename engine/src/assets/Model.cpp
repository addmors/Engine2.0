#include "ModelImport.hpp"
#include <engine/assets/AssetStore.hpp>
#include <yaml-cpp/yaml.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cctype>
#include <set>

namespace engine {
namespace {
void require(bool ok, const char* message)
{
    if (!ok) { throw std::runtime_error(message); }
}

YAML::Node list(const YAML::Node& node, const char* key)
{
    auto result = node[key];
    require(result.IsSequence(), key);
    return result;
}

struct Writer {
    std::string m_text;
    void operator()(auto value)
    {
        char buffer[64];
        auto [end, error] = std::to_chars(buffer, buffer + sizeof(buffer), value);
        require(error == std::errc{}, "Invalid number");
        if (!m_text.empty()) { m_text += ' '; }
        m_text.append(buffer, end);
    }
};

struct Reader {
    std::string_view m_text;
    explicit Reader(const YAML::Node& node) : m_text(node.Scalar())
    {
        require(node.IsScalar(), "Expected numeric data");
    }
    bool more()
    {
        while (!m_text.empty() && std::isspace(static_cast<unsigned char>(m_text.front()))) {
            m_text.remove_prefix(1);
        }
        return !m_text.empty();
    }
    void operator()(auto& value)
    {
        require(more(), "Incomplete numeric data");
        const auto [end, error] = std::from_chars(m_text.data(), m_text.data() + m_text.size(), value);
        require(error == std::errc{} && std::isfinite(value)
            && (end == m_text.data() + m_text.size() || std::isspace(static_cast<unsigned char>(*end))),
            "Invalid numeric data");
        m_text.remove_prefix(end - m_text.data());
    }
};

std::string matrix(const glm::mat4& value)
{
    Writer writer;
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) { writer(value[c][r]); }
    }
    return writer.m_text;
}

glm::mat4 readMatrix(const YAML::Node& node)
{
    Reader reader{node};
    glm::mat4 result{1.0F};
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) { reader(result[c][r]); }
    }
    require(!reader.more(), "Invalid matrix");
    return result;
}

YAML::Node hierarchy(const ModelNode& node)
{
    YAML::Node out;
    out["name"] = node.name;
    out["transform"] = matrix(node.transformation);
    out["meshes"] = node.meshIndices;
    out["children"] = YAML::Node{YAML::NodeType::Sequence};
    for (const auto& child : node.children) { out["children"].push_back(hierarchy(child)); }
    return out;
}

ModelNode readNode(const YAML::Node& node, size_t meshCount, unsigned depth = 0)
{
    require(depth < 256, "Model hierarchy too deep");
    ModelNode result;
    result.name = node["name"].as<std::string>();
    result.transformation = readMatrix(node["transform"]);
    result.meshIndices = node["meshes"].as<std::vector<unsigned>>();
    for (auto i : result.meshIndices) { require(i < meshCount, "Invalid node mesh"); }
    for (const auto& child : list(node, "children")) {
        result.children.push_back(readNode(child, meshCount, depth + 1));
    }
    return result;
}

std::unordered_map<std::string, BoneInfo> readBones(const YAML::Node& skeleton)
{
    std::unordered_map<std::string, BoneInfo> result;
    const auto bones = list(skeleton, "bones");
    std::set<int> ids;
    for (const auto& entry : bones) {
        const auto id = entry["id"].as<int>();
        require(id >= 0 && static_cast<size_t>(id) < bones.size() && ids.insert(id).second, "Invalid bone ID");
        require(result.emplace(entry["name"].as<std::string>(),
            BoneInfo{id, readMatrix(entry["inverseBind"])}).second, "Duplicate bone");
    }
    return result;
}

Animation clipSettings(const YAML::Node& doc)
{
    Animation clip;
    clip.name = doc["name"].as<std::string>();
    clip.duration = doc["duration"].as<float>();
    clip.ticksPerSecond = doc["ticksPerSecond"].as<float>();
    require(std::isfinite(clip.duration) && clip.duration >= 0 && std::isfinite(clip.ticksPerSecond)
        && clip.ticksPerSecond > 0, "Invalid animation timing");
    return clip;
}

std::filesystem::path resource(const AssetRegistry& registry, const YAML::Node& ref, AssetType type)
{
    const auto id = AssetId::parse(ref.as<std::string>());
    require(registry.find(id).type == type, "Wrong model dependency type");
    return registry.source(id);
}

Animation readClip(const AssetRegistry& registry, const YAML::Node& ref)
{
    const auto doc = YAML::LoadFile(resource(registry, ref, AssetType::Animation).string());
    require(doc["version"].as<int>() == 2, "Unsupported animation version");
    auto clip = clipSettings(doc);
    for (const auto& name : list(doc, "channels")) {
        clip.channels.emplace_back().boneName = name.as<std::string>();
    }
    loadKeys(resource(registry, doc["keyframes"], AssetType::Keyframes), clip);
    return clip;
}

void checkClip(const ModelNode& root, const Animation& clip)
{
    std::set<std::string> names;
    const auto collect = [&](auto&& self, const ModelNode& node) -> void {
        names.insert(node.name);
        for (const auto& child : node.children) { self(self, child); }
    };
    collect(collect, root);
    require(!clip.channels.empty(), "Empty animation");
    for (const auto& channel : clip.channels) {
        if (!names.contains(channel.boneName)) {
            throw std::runtime_error("Missing animation node: " + channel.boneName);
        }
    }
}

} // namespace

YAML::Node encodeClip(const Animation& clip)
{
    YAML::Node doc;
    doc["version"] = 2;
    doc["name"] = clip.name;
    doc["duration"] = clip.duration;
    doc["ticksPerSecond"] = clip.ticksPerSecond;
    for (const auto& channel : clip.channels) { doc["channels"].push_back(channel.boneName); }
    return doc;
}

YAML::Node encodeSkeleton(const ImportedModel& model)
{
    YAML::Node doc;
    doc["version"] = 1;
    doc["root"] = hierarchy(model.m_root);
    doc["bones"] = YAML::Node{YAML::NodeType::Sequence};
    for (const auto& [name, bone] : model.m_bones) {
        YAML::Node entry;
        entry["name"] = name;
        entry["id"] = bone.id;
        entry["inverseBind"] = matrix(bone.offsetMatrix);
        doc["bones"].push_back(entry);
    }
    return doc;
}

ModelAsset Model::decode(const YAML::Node& doc, const AssetRegistry& registry, AssetStore& store)
{
    require(doc["version"].as<int>() == 3, "Expected native model version 3");
    ModelAsset asset;
    auto& model = asset.cpu;
    model.m_meshes = loadGeometry(resource(registry, doc["geometry"], AssetType::Mesh));
    const auto skeleton = YAML::LoadFile(resource(registry, doc["skeleton"], AssetType::Skeleton).string());
    require(skeleton["version"].as<int>() == 1, "Unsupported skeleton version");
    model.m_root = readNode(skeleton["root"], model.meshes().size());
    model.m_bones = readBones(skeleton);
    const auto entries = list(doc, "meshes");
    require(entries.size() == model.meshes().size(), "Geometry does not match mesh bindings");
    std::map<AssetId, unsigned> slots;
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto entry = entries[i];
        auto& mesh = model.m_meshes[i];
        mesh.name = entry["name"].as<std::string>();
        const auto id = AssetId::parse(entry["material"].as<std::string>());
        const auto [slot, inserted] = slots.emplace(id, static_cast<unsigned>(slots.size()));
        if (inserted) {
            auto material = store.material(id);
            if (!material.get()) { throw std::runtime_error(material.error()); }
            for (size_t j = 0; j < materialMapCount; ++j) {
                const auto& map = material.get()->m_definition.m_maps[j];
                if (map) {
                    require(material.get()->m_maps[j].get() && registry.find(map).srgb ==
                        (j == static_cast<size_t>(MaterialMap::Albedo)), "Invalid model texture");
                }
            }
            asset.m_materials.push_back(material);
        }
        mesh.materialIndex = slot->second;
        for (const auto& v : mesh.vertices) {
            for (int bone : v.boneIds) { require(bone < model.boneCount(), "Invalid skin bone"); }
        }
    }
    for (const auto& ref : list(doc, "animations")) {
        auto clip = readClip(registry, ref);
        checkClip(model.root(), clip);
        model.m_animations.push_back(std::move(clip));
    }
    return asset;
}

// Offline conversion only. AssetStore accepts version 3 exclusively.
namespace {
void readVertex(Reader& io, Vertex& v)
{
    for (int i = 0; i < 3; ++i) { io(v.position[i]); }
    for (int i = 0; i < 3; ++i) { io(v.normal[i]); }
    io(v.uv.x);
    io(v.uv.y);
    for (int i = 0; i < 3; ++i) { io(v.tangent[i]); }
    for (auto& id : v.boneIds) { io(id); }
    for (auto& weight : v.boneWeights) { io(weight); }
}

void readKeys(const YAML::Node& data, auto& track)
{
    Reader reader{data};
    while (reader.more()) {
        auto& key = track.emplace_back();
        reader(key.time);
        require(track.size() == 1 || track[track.size() - 2].time <= key.time, "Unsorted keyframes");
        for (int i = 0; i < key.value.length(); ++i) { reader(key.value[i]); }
    }
}

Animation legacyClip(const AssetRegistry& registry, const AssetId& id)
{
    require(registry.find(id).type == AssetType::Animation, "Expected animation resource");
    const auto doc = YAML::LoadFile(registry.source(id).string());
    require(doc["version"].as<int>() == 1, "Unsupported animation version");
    auto clip = clipSettings(doc);
    for (const auto& entry : list(doc, "channels")) {
        auto& channel = clip.channels.emplace_back();
        channel.boneName = entry["bone"].as<std::string>();
        readKeys(entry["positions"], channel.positions);
        readKeys(entry["rotations"], channel.rotations);
        readKeys(entry["scalings"], channel.scalings);
    }
    return clip;
}

} // namespace

ImportedModel readLegacyModel(const AssetRegistry& registry, const std::filesystem::path& path)
{
    const auto doc = YAML::LoadFile(path.string());
    require(doc["version"].as<int>() == 2, "Expected model version 2");
    ImportedModel model;
    model.m_sourceDir = path.parent_path();
    model.m_bones = readBones(doc);
    for (const auto& entry : list(doc, "materials")) {
        auto& material = model.m_materials.emplace_back();
        material.name = entry["name"].as<std::string>();
        const auto texture = [&](const char* key, bool srgb) -> std::string {
            if (!entry[key]) { return {}; }
            const auto id = AssetId::parse(entry[key].as<std::string>());
            const auto& record = registry.find(id);
            require(record.type == AssetType::Texture && record.srgb == srgb, "Invalid legacy texture");
            return registry.source(id).lexically_relative(model.m_sourceDir).string();
        };
        material.diffuse = texture("diffuse", true);
        material.normal = texture("normal", false);
        material.specular = texture("specular", false);
    }
    for (const auto& entry : list(doc, "meshes")) {
        auto& mesh = model.m_meshes.emplace_back();
        mesh.name = entry["name"].as<std::string>();
        mesh.materialIndex = entry["material"].as<unsigned>();
        require(mesh.materialIndex < model.m_materials.size(), "Invalid mesh material");
        Reader vertices{entry["vertices"]}, indices{entry["indices"]};
        while (vertices.more()) {
            auto& v = mesh.vertices.emplace_back();
            readVertex(vertices, v);
            for (size_t i = 0; i < 4; ++i) {
                const int id = v.boneIds[i];
                require(id >= -1 && id < static_cast<int>(model.m_bones.size()) && v.boneWeights[i] >= 0
                    && (id >= 0 || v.boneWeights[i] == 0), "Invalid skin weights");
            }
        }
        while (indices.more()) {
            auto& i = mesh.indices.emplace_back();
            indices(i);
            require(i < mesh.vertices.size(), "Invalid mesh index");
        }
        require(!mesh.indices.empty() && mesh.indices.size() % 3 == 0, "Expected triangles");
        mesh.computeAabb();
    }
    require(!model.m_meshes.empty(), "Empty model");
    model.m_root = readNode(doc["root"], model.m_meshes.size());
    for (const auto& ref : list(doc, "animations")) {
        auto clip = legacyClip(registry, AssetId::parse(ref.as<std::string>()));
        checkClip(model.m_root, clip);
        model.m_animations.push_back(std::move(clip));
    }
    return model;
}
} // namespace engine
