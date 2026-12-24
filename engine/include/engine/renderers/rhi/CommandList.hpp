#pragma once

#include <cstddef>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace engine::rhi {

// Caller-owned GPU resources created by Device. No ownership is transferred by
// commands; resources must remain alive through their last submission fence.
enum class Format { Rgba8, Bgra8, Rgba8Srgb, Rgba32Float, R32Uint, Depth32 };
enum class Access { Undefined, ColorAttachment, DepthAttachment, Sampled, CopySource, Present };
enum class BufferUsage { Uniform, Storage, StorageVertex };
enum class ShaderStage { Vertex, Fragment, Both };
enum class BindingType { Uniform, Storage, Texture };
enum class AttributeType { Float2, Float3, Float4, Int4 };

struct Buffer {
    virtual ~Buffer() = default;
    size_t m_size = 0;
};
struct Texture {
    virtual ~Texture() = default;
    uint32_t m_width = 0, m_height = 0;
    Format m_format = Format::Rgba8;
};
struct Geometry {
    virtual ~Geometry() = default;
    uint32_t m_indexCount = 0;
    const Buffer *m_vertexStorage = nullptr;
};
struct Sampler {
    virtual ~Sampler() = default;
};
struct Pipeline {
    virtual ~Pipeline() = default;
};

struct BufferBinding {
    uint32_t m_slot;
    const Buffer *m_buffer;
};
struct TextureBinding {
    uint32_t m_slot;
    std::vector<const Texture *> m_textures;
    const Sampler *m_sampler;
};
struct Bindings {
    std::vector<BufferBinding> m_buffers;
    std::vector<TextureBinding> m_textures;
};

struct RenderTarget {
    virtual ~RenderTarget() = default;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    std::vector<const Texture *> m_colors;
    const Texture *m_depth = nullptr;
};

struct ClearValue {
    std::array<float, 4> m_color{0.18F, 0.30F, 0.48F, 1.0F};
    std::array<uint32_t, 4> m_integerColor{};
    float m_depth = 1.0F;
    bool m_clearColorEnabled = true;
    bool m_clearDepthEnabled = true;
};

struct Draw {
    uint32_t m_count = 0;
    uint32_t m_instances = 1;
    uint32_t m_first = 0;
    int32_t m_vertexOffset = 0;
    uint32_t m_firstInstance = 0;
};

// The caller selects shaders, resources and the target;
// the backend never interprets scene objects, materials or pass names.
// Implementations consume CPU data before returning from each call.
class CommandList {
  public:
    virtual ~CommandList() = default;
    virtual void transition(const Texture &texture, Access before, Access after) = 0;
    virtual void beginRendering(const RenderTarget &target, const ClearValue &clear) = 0;
    virtual void endRendering() = 0;
    virtual void bindPipeline(const Pipeline &pipeline) = 0;
    virtual void bindGeometry(const Geometry &geometry) = 0;
    virtual void bindVertexBuffer(const Buffer &buffer);
    virtual void dispatch(const Pipeline &pipeline, const Bindings &bindings,
                          std::span<const std::byte> constants, uint32_t groupsX, uint32_t groupsY);
    virtual void computeToVertex(const Buffer &buffer);
    virtual void bindResources(const Bindings &bindings) = 0;
    virtual void setConstants(std::span<const std::byte> constants) = 0;
    virtual void draw(const Draw &draw) = 0;
    virtual void drawIndexed(const Draw &draw) = 0;
};

struct DrawCommand {
    const Pipeline *m_pipeline = nullptr;
    const Geometry *m_geometry = nullptr; // Null for a procedural vertex shader.
    const Bindings *m_bindings = nullptr;
    std::span<const std::byte> m_constants;
    Draw m_draw;
    const Buffer *m_vertices = nullptr;
};

// Shared submission logic for every raster pass and backend.
void execute(CommandList &commands, const DrawCommand &draw);

} // namespace engine::rhi
