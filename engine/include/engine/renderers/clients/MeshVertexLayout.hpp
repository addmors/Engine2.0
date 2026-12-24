#pragma once

#include "engine/assets/Mesh.hpp"
#include "engine/geometry/TerrainVertex.hpp"
#include "engine/renderers/rhi/Device.hpp"

#include <array>
#include <cstddef>
#include <span>
#include <type_traits>

namespace engine {

struct MeshVertexLayout {
    uint32_t m_stride;
    std::span<const rhi::VertexAttribute> m_attributes;
};

struct DeformedVertex {
    glm::vec4 m_position;
    glm::vec3 m_normal;
    glm::vec2 m_uv;
    glm::vec3 m_tangent;
};

// Keep these scalar layouts in sync with skinning.comp.
static_assert(sizeof(Vertex) == 76 && offsetof(Vertex, position) == 0 && offsetof(Vertex, normal) == 12
              && offsetof(Vertex, uv) == 24 && offsetof(Vertex, tangent) == 32
              && offsetof(Vertex, boneIds) == 44 && offsetof(Vertex, boneWeights) == 60);
static_assert(sizeof(DeformedVertex) == 48 && offsetof(DeformedVertex, m_position) == 0
              && offsetof(DeformedVertex, m_normal) == 16 && offsetof(DeformedVertex, m_uv) == 28
              && offsetof(DeformedVertex, m_tangent) == 36);

template<class T>
const MeshVertexLayout& meshVertexLayout()
{
    return vertexLayout(std::type_identity<T>{});
}

inline const MeshVertexLayout& vertexLayout(std::type_identity<Vertex>)
{
    using enum rhi::AttributeType;
    static constexpr std::array attributes{
        rhi::VertexAttribute{0, Float3, offsetof(Vertex, position)},
        rhi::VertexAttribute{1, Float2, offsetof(Vertex, uv)},
        rhi::VertexAttribute{2, Float3, offsetof(Vertex, normal)},
        rhi::VertexAttribute{3, Float3, offsetof(Vertex, tangent)},
        rhi::VertexAttribute{4, Int4, offsetof(Vertex, boneIds)},
        rhi::VertexAttribute{5, Float4, offsetof(Vertex, boneWeights)},
    };
    static constexpr MeshVertexLayout layout{sizeof(Vertex), attributes};
    return layout;
}

inline const MeshVertexLayout& vertexLayout(std::type_identity<DeformedVertex>)
{
    using enum rhi::AttributeType;
    static constexpr std::array attributes{
        rhi::VertexAttribute{0, Float4, offsetof(DeformedVertex, m_position)},
        rhi::VertexAttribute{1, Float2, offsetof(DeformedVertex, m_uv)},
        rhi::VertexAttribute{2, Float3, offsetof(DeformedVertex, m_normal)},
        rhi::VertexAttribute{3, Float3, offsetof(DeformedVertex, m_tangent)},
    };
    static constexpr MeshVertexLayout layout{sizeof(DeformedVertex), attributes};
    return layout;
}

inline const MeshVertexLayout& vertexLayout(std::type_identity<TerrainVertex>)
{
    using enum rhi::AttributeType;
    static constexpr std::array attributes{
        rhi::VertexAttribute{0, Float3, offsetof(TerrainVertex, m_position)},
        rhi::VertexAttribute{1, Float2, offsetof(TerrainVertex, m_uv)},
        rhi::VertexAttribute{2, Float3, offsetof(TerrainVertex, m_normal)},
    };
    static constexpr MeshVertexLayout layout{sizeof(TerrainVertex), attributes};
    return layout;
}

} // namespace engine
