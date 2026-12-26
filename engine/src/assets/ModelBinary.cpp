#include "ModelImport.hpp"
#include <engine/assets/AssetRegistry.hpp>
#include "../core/AtomicFile.hpp"
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>

namespace engine {
namespace {
static_assert(std::endian::native == std::endian::little && sizeof(float) == 4
    && std::numeric_limits<float>::is_iec559 && sizeof(int) == 4);
constexpr uint32_t meshMagic = 0x48534d43; // CMSH
constexpr uint32_t animMagic = 0x4d4e4143; // CANM
constexpr uint32_t stride = 76;

void check(bool valid)
{
    if (!valid) { throw std::runtime_error("Invalid Candy binary resource"); }
}

struct Output {
    std::string m_bytes;

    void operator()(auto value)
    {
        static_assert(sizeof(value) == 4);
        if constexpr (std::is_floating_point_v<decltype(value)>) { check(std::isfinite(value)); }
        m_bytes.append(reinterpret_cast<const char*>(&value), 4);
    }
    void count(size_t n)
    {
        check(n <= UINT32_MAX);
        (*this)(static_cast<uint32_t>(n));
    }
    void save(const std::filesystem::path& path) const
    {
        writeAtomicFile(path, m_bytes, AssetId::generate().string());
    }
};

struct Input {
    std::string m_bytes;
    std::string_view m_rest;

    Input(const std::filesystem::path& path, uint32_t magic)
    {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        const std::streamoff size = file.tellg();
        check(size >= 16 && size <= UINT32_MAX);
        m_bytes.resize(static_cast<size_t>(size));
        check(bool(file.seekg(0).read(m_bytes.data(), size)));
        m_rest = m_bytes;
        check(word() == magic && word() == 1);
    }
    void operator()(auto& value)
    {
        static_assert(sizeof(value) == 4);
        check(m_rest.size() >= 4);
        std::memcpy(&value, m_rest.data(), 4);
        m_rest.remove_prefix(4);
        if constexpr (std::is_floating_point_v<std::remove_reference_t<decltype(value)>>) {
            check(std::isfinite(value));
        }
    }
    uint32_t word()
    {
        uint32_t value;
        (*this)(value);
        return value;
    }
};

void geometry(auto& io, auto& mesh)
{
    for (auto& v : mesh.vertices) {
        for (int i = 0; i < 3; ++i) { io(v.position[i]); }
        for (int i = 0; i < 3; ++i) { io(v.normal[i]); }
        io(v.uv.x);
        io(v.uv.y);
        for (int i = 0; i < 3; ++i) { io(v.tangent[i]); }
        for (auto& id : v.boneIds) { io(id); }
        for (auto& weight : v.boneWeights) { io(weight); }
        for (size_t i = 0; i < 4; ++i) {
            check(v.boneIds[i] >= -1 && v.boneWeights[i] >= 0
                && (v.boneIds[i] >= 0 || v.boneWeights[i] == 0));
        }
    }
    check(!mesh.indices.empty() && mesh.indices.size() % 3 == 0);
    for (auto& index : mesh.indices) {
        io(index);
        check(index < mesh.vertices.size());
    }
}

void track(auto& io, auto& keys)
{
    float previous = std::numeric_limits<float>::lowest();
    for (auto& key : keys) {
        io(key.time);
        check(key.time >= previous);
        previous = key.time;
        io(key.value.x);
        io(key.value.y);
        io(key.value.z);
        if constexpr (requires { key.value.w; }) { io(key.value.w); }
    }
}
} // namespace

void saveGeometry(const std::filesystem::path& file, const std::vector<Mesh>& meshes)
{
    check(!meshes.empty());
    Output out;
    out(meshMagic);
    out(1u);
    out.count(meshes.size());
    out(stride);
    out(0u);
    for (const auto& mesh : meshes) {
        out.count(mesh.vertices.size());
        out.count(mesh.indices.size());
        geometry(out, mesh);
    }
    out.save(file);
}

std::vector<Mesh> loadGeometry(const std::filesystem::path& file)
{
    Input in(file, meshMagic);
    const auto count = in.word();
    check(count && in.word() == stride && in.word() == 0 && count <= in.m_rest.size() / (8 + stride + 12));
    std::vector<Mesh> meshes;
    for (uint32_t i = 0; i < count; ++i) {
        const auto vertices = in.word();
        const auto indices = in.word();
        check(vertices && vertices * uint64_t{stride} + indices * 4ULL <= in.m_rest.size());
        auto& mesh = meshes.emplace_back();
        mesh.vertices.resize(vertices);
        mesh.indices.resize(indices);
        geometry(in, mesh);
        mesh.computeAabb();
    }
    check(in.m_rest.empty());
    return meshes;
}

void saveKeys(const std::filesystem::path& file, const Animation& clip)
{
    Output out;
    out(animMagic);
    out(1u);
    out.count(clip.channels.size());
    out(0u);
    for (const auto& channel : clip.channels) {
        out.count(channel.positions.size());
        out.count(channel.rotations.size());
        out.count(channel.scalings.size());
        track(out, channel.positions);
        track(out, channel.rotations);
        track(out, channel.scalings);
    }
    out.save(file);
}

void loadKeys(const std::filesystem::path& file, Animation& clip)
{
    Input in(file, animMagic);
    check(in.word() == clip.channels.size() && in.word() == 0);
    for (auto& channel : clip.channels) {
        const auto p = in.word();
        const auto r = in.word();
        const auto s = in.word();
        check(p * 16ULL + r * 20ULL + s * 16ULL <= in.m_rest.size());
        channel.positions.resize(p);
        channel.rotations.resize(r);
        channel.scalings.resize(s);
        track(in, channel.positions);
        track(in, channel.rotations);
        track(in, channel.scalings);
    }
    check(in.m_rest.empty());
}
} // namespace engine
