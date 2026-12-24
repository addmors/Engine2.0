#pragma once
#include "engine/renderers/rhi/Device.hpp"
#include "../vk/VulkanDevice.hpp"
#include "engine/renderers/vk/VulkanResources.hpp"
#include <array>

namespace engine::vulkan {
struct VulkanSwapchain;
}

namespace engine::rhi {

struct VkPipelineObject;

struct VkTextureObject final : Texture {
    VulkanImage m_allocation;
    vk::Image m_image;
    vk::ImageView m_view;
    mutable Access m_access = Access::Undefined;
};

struct VkSamplerObject final : Sampler {
    vk::UniqueSampler m_sampler;
};

class VulkanCommandList final : public CommandList {
  public:
    void reset(vk::Device device, vk::CommandBuffer command, vk::DescriptorPool descriptors);
    void transition(const Texture &texture, Access before, Access after) override;
    void beginRendering(const RenderTarget &target, const ClearValue &clear) override;
    void endRendering() override;
    void bindPipeline(const Pipeline &pipeline) override;
    void bindGeometry(const Geometry &geometry) override;
    void bindVertexBuffer(const Buffer &buffer) override;
    void dispatch(const Pipeline &pipeline, const Bindings &bindings, std::span<const std::byte> constants,
                  uint32_t groupsX, uint32_t groupsY) override;
    void computeToVertex(const Buffer &buffer) override;
    void bindResources(const Bindings &bindings) override;
    void setConstants(std::span<const std::byte> data) override;
    void draw(const Draw &draw) override;
    void drawIndexed(const Draw &draw) override;

  private:
    vk::Device m_device;
    vk::CommandBuffer m_command;
    vk::DescriptorPool m_descriptors;
    const VkPipelineObject *m_pipeline = nullptr;
};

class VulkanRhi final : public Device {
    struct FrameState {
        vk::UniqueCommandPool m_pool;
        vk::UniqueCommandBuffer m_command;
        vk::UniqueSemaphore m_acquired;
        vk::UniqueFence m_complete;
        vk::UniqueDescriptorPool m_descriptors;
    };

  public:
    explicit VulkanRhi(Window &window, VulkanValidationState *validation = nullptr, bool automated = false);
    ~VulkanRhi() override;
    void initialize() override;
    void waitIdle() override;
    Frame beginFrame() override;
    void endFrame() override;
    void present(Window &) override;
    bool flippedViewport() const override;
    Api api() const override;
    bool supportsCompute() const override;
    bool wireframeSupported() const override;
    Format surfaceFormat() const override;
    std::unique_ptr<Buffer> createBuffer(size_t size, BufferUsage usage) override;
    void write(Buffer &buffer, std::span<const std::byte> data) override;
    std::unique_ptr<Texture> createTexture(uint32_t width, uint32_t height, Format format,
                                           std::span<const uint8_t> rgba) override;
    std::unique_ptr<Sampler> createSampler(bool comparison) override;
    std::unique_ptr<Geometry> createGeometry(std::span<const std::byte> vertices, uint32_t stride,
                                             std::span<const VertexAttribute>,
                                             std::span<const uint32_t> indices) override;
    std::unique_ptr<Pipeline> createPipeline(const PipelineDesc &desc) override;
    std::unique_ptr<RenderTarget> createTarget(std::span<const Texture *const> colors, const Texture *depth) override;
    std::vector<std::byte> readTexture(const Texture &texture) override;
    vk::CommandBuffer current() const;
    void waitFrame();
    const vulkan::VulkanDevice &context() const;
    const vulkan::VulkanSwapchain &swapchain() const;
    VulkanRenderStatistics statistics() const;
    bool valid();

  private:
    uint64_t timeout() const;
    void recreate();
    vk::UniqueCommandBuffer beginUpload();
    void endUpload(vk::CommandBuffer command);

    Window &m_window;
    VulkanValidationState m_ownedValidation;
    VulkanValidationState &m_validation;
    bool m_automated = false, m_dirty = false, m_pending = false;
    int m_width = 0, m_height = 0;
    uint32_t m_index = 0, m_image = 0;
    VulkanRenderStatistics m_statistics{};
    vulkan::VulkanDevice m_context;
    std::unique_ptr<VulkanResources> m_resources;
    std::array<FrameState, 2> m_frames;
    vk::UniqueCommandPool m_uploadPool;
    std::unique_ptr<vulkan::VulkanSwapchain> m_swapchain;
    VkTextureObject m_color, m_depth;
    RenderTarget m_target;
    VulkanCommandList m_commands;
};
} // namespace engine::rhi
