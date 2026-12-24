#pragma once

#include "engine/renderers/rhi/CommandList.hpp"
#include <memory>
#include <string>

namespace engine {
class Window;
}
namespace engine::rhi {

enum class Api { OpenGL, Vulkan };

struct VertexAttribute {
    uint32_t m_location;
    AttributeType m_type;
    uint32_t m_offset;
};
struct BindingLayout {
    uint32_t m_slot;
    BindingType m_type;
    uint32_t m_count = 1;
    uint32_t m_textureUnit = 0;
};
struct PipelineDesc {
    std::string m_vertexShader, m_fragmentShader, m_computeShader;
    std::vector<VertexAttribute> m_attributes;
    uint32_t m_vertexStride = 0;
    std::vector<BindingLayout> m_bindings;
    std::vector<Format> m_colorFormats{Format::Rgba8};
    bool m_depthAttachment = true;
    bool m_depthTest = true, m_depthWrite = true, m_depthLessEqual = false;
    bool m_cullBack = true, m_blend = false, m_wireframe = false, m_lines = false;
    float m_depthBias = 0, m_slopeBias = 0;
    uint32_t m_constantBytes = 0;
    ShaderStage m_constantStages = ShaderStage::Both;
};
struct Frame {
    CommandList *m_commands = nullptr;
    const RenderTarget *m_target = nullptr;
    uint32_t m_index = 0; // Reusable frame slot: 0 or 1.
};

// Caller-owned resources. Destroy after waitIdle() or their last frame fence.
// beginFrame waits the reused frame's fence before returning it to the caller.
class Device {
  public:
    virtual ~Device() = default;
    virtual void initialize() = 0;
    virtual void waitIdle() = 0;
    virtual Frame beginFrame() = 0;
    virtual void endFrame() = 0;
    virtual void present(Window &window) = 0;
    virtual bool flippedViewport() const = 0;
    virtual bool wireframeSupported() const = 0;
    virtual Api api() const = 0;
    virtual bool supportsCompute() const { return false; }
    virtual Format surfaceFormat() const = 0;
    virtual std::unique_ptr<Buffer> createBuffer(size_t size, BufferUsage usage) = 0;
    virtual void write(Buffer &buffer, std::span<const std::byte> data) = 0;
    virtual std::unique_ptr<Texture> createTexture(uint32_t width, uint32_t height, Format format,
                                                   std::span<const uint8_t> rgba = {}) = 0;
    virtual std::unique_ptr<Sampler> createSampler(bool comparison = false) = 0;
    virtual std::unique_ptr<Geometry> createGeometry(std::span<const std::byte> vertices, uint32_t stride,
                                                     std::span<const VertexAttribute> attributes,
                                                     std::span<const uint32_t> indices) = 0;
    virtual std::unique_ptr<Pipeline> createPipeline(const PipelineDesc &desc) = 0;
    virtual std::unique_ptr<RenderTarget> createTarget(std::span<const Texture *const> colors,
                                                       const Texture *depth) = 0;
    // Tightly packed pixels, top-left row first. Waits for outstanding GPU work.
    virtual std::vector<std::byte> readTexture(const Texture &texture) = 0;
};

std::unique_ptr<Device> createGlDevice();
std::unique_ptr<Device> createDevice(Api api, Window &window);

} // namespace engine::rhi
