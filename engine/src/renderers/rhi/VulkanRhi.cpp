#include "VulkanRhi.hpp"
#include "../vk/VulkanSwapchain.hpp"
#include "engine/platform/Window.hpp"
#include "engine/core/Log.hpp"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <optional>
#include <stdexcept>

VULKAN_HPP_DEFAULT_DISPATCH_LOADER_DYNAMIC_STORAGE

namespace engine::rhi {
struct VkPipelineObject final : Pipeline {
    PipelineDesc m_desc;
    vk::UniqueDescriptorSetLayout m_bindings;
    vk::UniquePipelineLayout m_layout;
    vk::UniquePipeline m_pipeline;
    vk::PipelineBindPoint m_bindPoint = vk::PipelineBindPoint::eGraphics;
    vk::ShaderStageFlags m_constantStages;
};

namespace {
vk::Format nativeFormat(Format format) {
    switch (format) {
    case Format::Rgba8:
        return vk::Format::eR8G8B8A8Unorm;
    case Format::Bgra8:
        return vk::Format::eB8G8R8A8Unorm;
    case Format::Rgba8Srgb:
        return vk::Format::eR8G8B8A8Srgb;
    case Format::Rgba32Float:
        return vk::Format::eR32G32B32A32Sfloat;
    case Format::R32Uint:
        return vk::Format::eR32Uint;
    case Format::Depth32:
        return vk::Format::eD32Sfloat;
    }
    throw std::invalid_argument("Invalid texture format");
}
vk::DescriptorType descriptorType(BindingType type) {
    return type == BindingType::Uniform   ? vk::DescriptorType::eUniformBuffer
           : type == BindingType::Storage ? vk::DescriptorType::eStorageBuffer
                                          : vk::DescriptorType::eCombinedImageSampler;
}
vk::ShaderStageFlags shaderStages(ShaderStage stages) {
    return stages == ShaderStage::Vertex     ? vk::ShaderStageFlagBits::eVertex
           : stages == ShaderStage::Fragment ? vk::ShaderStageFlagBits::eFragment
                                             : vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment;
}
struct VkBufferObject final : Buffer {
    VulkanBuffer m_allocation;
    BufferUsage m_usage;
};
struct VkGeometryObject final : Geometry {
    VkBufferObject m_vertices;
    VulkanBuffer m_indices;
};
struct ImageState {
    vk::ImageLayout m_layout;
    vk::PipelineStageFlags2 m_stage;
    vk::AccessFlags2 m_access;
};
ImageState imageState(Access access, bool depth) {
    switch (access) {
    case Access::Undefined:
        return {vk::ImageLayout::eUndefined, vk::PipelineStageFlagBits2::eAllCommands,
                vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite};
    case Access::ColorAttachment:
        return {vk::ImageLayout::eColorAttachmentOptimal, vk::PipelineStageFlagBits2::eColorAttachmentOutput,
                vk::AccessFlagBits2::eColorAttachmentRead | vk::AccessFlagBits2::eColorAttachmentWrite};
    case Access::DepthAttachment:
        return {vk::ImageLayout::eDepthAttachmentOptimal,
                vk::PipelineStageFlagBits2::eEarlyFragmentTests | vk::PipelineStageFlagBits2::eLateFragmentTests,
                vk::AccessFlagBits2::eDepthStencilAttachmentRead | vk::AccessFlagBits2::eDepthStencilAttachmentWrite};
    case Access::Sampled:
        return {depth ? vk::ImageLayout::eDepthReadOnlyOptimal : vk::ImageLayout::eShaderReadOnlyOptimal,
                vk::PipelineStageFlagBits2::eVertexShader | vk::PipelineStageFlagBits2::eFragmentShader,
                vk::AccessFlagBits2::eShaderSampledRead};
    case Access::CopySource:
        return {vk::ImageLayout::eTransferSrcOptimal, vk::PipelineStageFlagBits2::eTransfer,
                vk::AccessFlagBits2::eTransferRead};
    case Access::Present:
        return {vk::ImageLayout::ePresentSrcKHR, vk::PipelineStageFlagBits2::eAllCommands, {}};
    }
    throw std::invalid_argument("Invalid GPU access");
}
void barrier(vk::CommandBuffer command, const VkTextureObject &texture, Access before, Access after) {
    const bool depth = texture.m_format == Format::Depth32;
    const auto source = imageState(before, depth), destination = imageState(after, depth);
    const auto info = vk::ImageMemoryBarrier2{}
                          .setImage(texture.m_image)
                          .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                          .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                          .setSubresourceRange(vk::ImageSubresourceRange{
                              depth ? vk::ImageAspectFlagBits::eDepth : vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1})
                          .setOldLayout(source.m_layout)
                          .setNewLayout(destination.m_layout)
                          .setSrcStageMask(source.m_stage)
                          .setSrcAccessMask(source.m_access)
                          .setDstStageMask(destination.m_stage)
                          .setDstAccessMask(destination.m_access);
    command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(info));
    texture.m_access = after;
}
vk::UniqueShaderModule loadShader(vk::Device device, const std::string &name) {
    std::ifstream file{std::string{CANDY_VK_SHADERS_DIR} + "/" + name + ".spv", std::ios::binary | std::ios::ate};
    if (!file) {
        throw std::runtime_error("Cannot open shader: " + name);
    }
    const auto size = static_cast<size_t>(file.tellg());
    if (!size || size % 4) {
        throw std::runtime_error("Invalid SPIR-V: " + name);
    }
    std::vector<uint32_t> code(size / 4);
    file.seekg(0);
    file.read(reinterpret_cast<char *>(code.data()), static_cast<std::streamsize>(size));
    if (!file) {
        throw std::runtime_error("Cannot read shader: " + name);
    }
    return device.createShaderModuleUnique(vk::ShaderModuleCreateInfo{}.setCode(code));
}

} // namespace

void VulkanCommandList::reset(vk::Device device, vk::CommandBuffer command, vk::DescriptorPool descriptors) {
    m_device = device;
    m_command = command;
    m_descriptors = descriptors;
    m_pipeline = nullptr;
}

VulkanRhi::VulkanRhi(Window &window, VulkanValidationState *validation, bool automated)
    : m_window(window), m_validation(validation ? *validation : m_ownedValidation), m_automated(automated) {}

VulkanRhi::~VulkanRhi() {
    if (m_context.getDevice().device != VK_NULL_HANDLE) {
        try {
            waitIdle();
        } catch (const std::exception &error) {
            Log::error("Vulkan RHI shutdown: {}", error.what());
        }
    }
    m_target = {};
    m_color = {};
    m_depth = {};
    m_swapchain.reset();
    // FrameState destruction releases command buffers before their pools.
    m_uploadPool.reset();
}

void VulkanRhi::initialize() {
    m_context.initialize(m_window, m_validation, m_automated);
    m_resources = std::make_unique<VulkanResources>(
        vk::Instance{m_context.getInstance().instance},
        vk::PhysicalDevice{m_context.getDevice().physical_device.physical_device}, m_context.getVkDevice());
    vulkan::failVulkanAfter("allocator");
    const auto device = m_context.getVkDevice();
    for (auto &frame : m_frames) {
        frame.m_pool = device.createCommandPoolUnique(
            vk::CommandPoolCreateInfo{}.setQueueFamilyIndex(m_context.getGraphicsFamily()));
        frame.m_command = std::move(
            device
                .allocateCommandBuffersUnique(
                    vk::CommandBufferAllocateInfo{}.setCommandPool(*frame.m_pool).setCommandBufferCount(1))
                .front());
        frame.m_acquired = device.createSemaphoreUnique({});
        frame.m_complete =
            device.createFenceUnique(vk::FenceCreateInfo{}.setFlags(vk::FenceCreateFlagBits::eSignaled));
        const std::array sizes{vk::DescriptorPoolSize{vk::DescriptorType::eUniformBuffer, 8192},
                               vk::DescriptorPoolSize{vk::DescriptorType::eStorageBuffer, 24576},
                               vk::DescriptorPoolSize{vk::DescriptorType::eCombinedImageSampler, 49152}};
        frame.m_descriptors =
            device.createDescriptorPoolUnique(vk::DescriptorPoolCreateInfo{}.setMaxSets(8192).setPoolSizes(sizes));
    }
    vulkan::failVulkanAfter("resources");
    recreate();
    vulkan::failVulkanAfter("swapchain");
}

void VulkanRhi::waitIdle() {
    if (m_context.getDevice().device == VK_NULL_HANDLE) {
        return;
    }
    m_context.getVkDevice().waitIdle();
    if (m_swapchain) {
        m_swapchain->waitPresentations(timeout());
    }
}

Frame VulkanRhi::beginFrame() {
    const auto [width, height] = m_window.framebufferSize();
    if (width <= 0 || height <= 0 || glfwGetWindowAttrib(m_window.handle(), GLFW_ICONIFIED)) {
        ++m_statistics.suspended;
        return {};
    }
    if (m_pending) {
        throw std::logic_error("Present the submitted frame before starting another");
    }
    if (m_dirty || width != m_width || height != m_height) {
        recreate();
    }
    auto &frame = m_frames[m_index];
    waitFrame();
    vk::ResultValue<uint32_t> acquired{vk::Result::eNotReady, 0};
    try {
        acquired = m_swapchain->acquire(timeout(), *frame.m_acquired);
    } catch (const vk::OutOfDateKHRError &) {
        m_dirty = true;
        return {};
    }
    if (acquired.result == vk::Result::eTimeout || acquired.result == vk::Result::eNotReady) {
        return {};
    }
    if (acquired.result != vk::Result::eSuccess && acquired.result != vk::Result::eSuboptimalKHR) {
        throw std::runtime_error("Vulkan acquisition failed");
    }
    m_dirty |= acquired.result == vk::Result::eSuboptimalKHR;
    m_image = acquired.value;
    const auto device = m_context.getVkDevice();
    device.resetCommandPool(*frame.m_pool);
    device.resetDescriptorPool(*frame.m_descriptors);
    m_color.m_image = m_swapchain->getImages()[m_image];
    m_color.m_view = *m_swapchain->getViews()[m_image];
    m_color.m_access = Access::Undefined;
    m_color.m_format = surfaceFormat();
    m_depth.m_image = m_swapchain->getDepth()[m_index].image;
    m_depth.m_view = *m_swapchain->getDepth()[m_index].view;
    m_depth.m_access = Access::Undefined;
    m_depth.m_format = Format::Depth32;
    const auto extent = m_swapchain->getBootstrap().extent;
    m_color.m_width = m_depth.m_width = m_target.m_width = extent.width;
    m_color.m_height = m_depth.m_height = m_target.m_height = extent.height;
    m_target.m_colors = {&m_color};
    m_target.m_depth = &m_depth;
    frame.m_command->begin(vk::CommandBufferBeginInfo{}.setFlags(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
    m_commands.reset(device, *frame.m_command, *frame.m_descriptors);
    return {&m_commands, &m_target, m_index};
}

void VulkanRhi::endFrame() {
    auto &frame = m_frames[m_index];
    m_commands.transition(m_color, m_color.m_access, Access::Present);
    frame.m_command->end();
    const auto command = vk::CommandBufferSubmitInfo{}.setCommandBuffer(*frame.m_command);
    const auto acquired = vk::SemaphoreSubmitInfo{}
                              .setSemaphore(*frame.m_acquired)
                              .setStageMask(vk::PipelineStageFlagBits2::eAllCommands);
    m_context.getVkDevice().resetFences(*frame.m_complete);
    m_context.getGraphics().submit2(
        vk::SubmitInfo2{}.setCommandBufferInfos(command).setWaitSemaphoreInfos(acquired), *frame.m_complete);
    m_pending = true;
}

void VulkanRhi::present(Window &) {
    if (!m_pending) {
        return;
    }
    m_dirty |= m_swapchain->present(m_context.getGraphics(), m_context.getPresent(), m_image);
    m_pending = false;
    m_index = (m_index + 1) % 2;
    ++m_statistics.frames;
}

bool VulkanRhi::flippedViewport() const { return false; }

Api VulkanRhi::api() const { return Api::Vulkan; }

bool VulkanRhi::supportsCompute() const { return true; }

bool VulkanRhi::wireframeSupported() const { return m_context.getNonSolid(); }

Format VulkanRhi::surfaceFormat() const {
    return m_swapchain->getBootstrap().image_format == VK_FORMAT_B8G8R8A8_UNORM ? Format::Bgra8 : Format::Rgba8;
}

std::unique_ptr<Buffer> VulkanRhi::createBuffer(size_t size, BufferUsage usage) {
    const auto limits =
        vk::PhysicalDevice{m_context.getDevice().physical_device.physical_device}.getProperties().limits;
    if (!size ||
        size > (usage == BufferUsage::Uniform ? limits.maxUniformBufferRange : limits.maxStorageBufferRange)) {
        throw std::out_of_range("GPU buffer exceeds device range");
    }
    auto out = std::make_unique<VkBufferObject>();
    out->m_size = size;
    out->m_usage = usage;
    vk::BufferUsageFlags flags = usage == BufferUsage::Uniform ? vk::BufferUsageFlagBits::eUniformBuffer
                                                                : vk::BufferUsageFlagBits::eStorageBuffer;
    if (usage == BufferUsage::StorageVertex) {
        flags |= vk::BufferUsageFlagBits::eVertexBuffer;
    }
    out->m_allocation = m_resources->buffer(size, flags, usage != BufferUsage::StorageVertex);
    return out;
}

void VulkanRhi::write(Buffer &buffer, std::span<const std::byte> data) {
    m_resources->write(dynamic_cast<VkBufferObject &>(buffer).m_allocation, data);
}

std::unique_ptr<Texture> VulkanRhi::createTexture(uint32_t width, uint32_t height, Format format,
                                                  std::span<const uint8_t> rgba) {
    if (!width || !height) {
        throw std::invalid_argument("Empty texture");
    }
    auto out = std::make_unique<VkTextureObject>();
    out->m_width = width;
    out->m_height = height;
    out->m_format = format;
    if (!rgba.empty()) {
        if (format != Format::Rgba8 && format != Format::Rgba8Srgb) {
            throw std::invalid_argument("RGBA upload requires an RGBA8 format");
        }
        std::vector<VulkanBuffer> staging;
        auto command = beginUpload();
        out->m_allocation = m_resources->uploadTexture(m_context.getVkDevice(), *command, width, height, rgba,
                                                       format == Format::Rgba8Srgb, staging);
        endUpload(*command);
        out->m_access = Access::Sampled;
    } else {
        const bool depth = format == Format::Depth32;
        out->m_allocation =
            m_resources->image(m_context.getVkDevice(), {width, height}, nativeFormat(format),
                               vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferSrc |
                                   (depth ? vk::ImageUsageFlagBits::eDepthStencilAttachment
                                          : vk::ImageUsageFlagBits::eColorAttachment),
                               depth ? vk::ImageAspectFlagBits::eDepth : vk::ImageAspectFlagBits::eColor);
    }
    out->m_image = out->m_allocation.image;
    out->m_view = *out->m_allocation.view;
    return out;
}

std::unique_ptr<Sampler> VulkanRhi::createSampler(bool comparison) {
    auto out = std::make_unique<VkSamplerObject>();
    out->m_sampler = m_context.getVkDevice().createSamplerUnique(
        vk::SamplerCreateInfo{}
            .setMagFilter(vk::Filter::eLinear)
            .setMinFilter(vk::Filter::eLinear)
            .setMipmapMode(vk::SamplerMipmapMode::eLinear)
            .setAddressModeU(comparison ? vk::SamplerAddressMode::eClampToBorder : vk::SamplerAddressMode::eRepeat)
            .setAddressModeV(comparison ? vk::SamplerAddressMode::eClampToBorder : vk::SamplerAddressMode::eRepeat)
            .setAddressModeW(comparison ? vk::SamplerAddressMode::eClampToBorder : vk::SamplerAddressMode::eRepeat)
            .setBorderColor(vk::BorderColor::eFloatOpaqueWhite)
            .setCompareEnable(comparison)
            .setCompareOp(vk::CompareOp::eLessOrEqual)
            .setMaxLod(16));
    return out;
}

std::unique_ptr<Geometry> VulkanRhi::createGeometry(std::span<const std::byte> vertices, uint32_t stride,
                                                    std::span<const VertexAttribute>,
                                                    std::span<const uint32_t> indices) {
    if (!stride || vertices.empty() || vertices.size() % stride || indices.empty()) {
        throw std::invalid_argument("Invalid GPU geometry");
    }
    auto out = std::make_unique<VkGeometryObject>();
    out->m_indexCount = static_cast<uint32_t>(indices.size());
    const auto limits = vk::PhysicalDevice{m_context.getDevice().physical_device.physical_device}.getProperties().limits;
    vk::BufferUsageFlags vertexUsage = vk::BufferUsageFlagBits::eVertexBuffer | vk::BufferUsageFlagBits::eTransferDst;
    const bool storageReadable = vertices.size() <= limits.maxStorageBufferRange;
    if (storageReadable) {
        vertexUsage |= vk::BufferUsageFlagBits::eStorageBuffer;
        out->m_vertexStorage = &out->m_vertices;
    }
    out->m_vertices.m_size = vertices.size();
    out->m_vertices.m_usage = BufferUsage::Storage;
    out->m_vertices.m_allocation = m_resources->buffer(vertices.size(), vertexUsage, false);
    out->m_indices = m_resources->buffer(
        indices.size_bytes(), vk::BufferUsageFlagBits::eIndexBuffer | vk::BufferUsageFlagBits::eTransferDst, false);
    auto vertexUpload = m_resources->buffer(vertices.size(), vk::BufferUsageFlagBits::eTransferSrc, true);
    auto indexUpload = m_resources->buffer(indices.size_bytes(), vk::BufferUsageFlagBits::eTransferSrc, true);
    m_resources->write(vertexUpload, vertices);
    m_resources->write(indexUpload, std::as_bytes(indices));
    auto command = beginUpload();
    command->copyBuffer(vertexUpload.buffer, out->m_vertices.m_allocation.buffer, vk::BufferCopy{0, 0, vertices.size()});
    command->copyBuffer(indexUpload.buffer, out->m_indices.buffer, vk::BufferCopy{0, 0, indices.size_bytes()});
    const std::array barriers{vk::BufferMemoryBarrier2{}
                                  .setBuffer(out->m_vertices.m_allocation.buffer)
                                  .setSize(VK_WHOLE_SIZE)
                                  .setSrcStageMask(vk::PipelineStageFlagBits2::eTransfer)
                                  .setSrcAccessMask(vk::AccessFlagBits2::eTransferWrite)
                                  .setDstStageMask(vk::PipelineStageFlagBits2::eVertexInput |
                                                   vk::PipelineStageFlagBits2::eComputeShader)
                                  .setDstAccessMask(vk::AccessFlagBits2::eVertexAttributeRead |
                                                    vk::AccessFlagBits2::eShaderStorageRead)
                                  .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                                  .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED),
                              vk::BufferMemoryBarrier2{}
                                  .setBuffer(out->m_indices.buffer)
                                  .setSize(VK_WHOLE_SIZE)
                                  .setSrcStageMask(vk::PipelineStageFlagBits2::eTransfer)
                                  .setSrcAccessMask(vk::AccessFlagBits2::eTransferWrite)
                                  .setDstStageMask(vk::PipelineStageFlagBits2::eIndexInput)
                                  .setDstAccessMask(vk::AccessFlagBits2::eIndexRead)
                                  .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                                  .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)};
    command->pipelineBarrier2(vk::DependencyInfo{}.setBufferMemoryBarriers(barriers));
    endUpload(*command);
    return out;
}

std::unique_ptr<RenderTarget> VulkanRhi::createTarget(std::span<const Texture *const> colors, const Texture *depth) {
    if (colors.empty() && !depth) {
        throw std::invalid_argument("Render target has no attachments");
    }
    auto out = std::make_unique<RenderTarget>();
    out->m_colors.assign(colors.begin(), colors.end());
    out->m_depth = depth;
    const auto *size = depth ? depth : colors.front();
    out->m_width = size->m_width;
    out->m_height = size->m_height;
    return out;
}

std::vector<std::byte> VulkanRhi::readTexture(const Texture &texture) {
    waitIdle();
    const auto &native = dynamic_cast<const VkTextureObject &>(texture);
    const auto before = native.m_access;
    const auto bytes = static_cast<size_t>(texture.m_width) * texture.m_height *
                       (texture.m_format == Format::Rgba32Float ? 16 : 4);
    auto buffer = m_resources->buffer(bytes, vk::BufferUsageFlagBits::eTransferDst, true);
    auto command = beginUpload();
    barrier(*command, native, before, Access::CopySource);
    const auto region =
        vk::BufferImageCopy{}
            .setImageSubresource({texture.m_format == Format::Depth32 ? vk::ImageAspectFlagBits::eDepth
                                                                      : vk::ImageAspectFlagBits::eColor,
                                  0, 0, 1})
            .setImageExtent({texture.m_width, texture.m_height, 1});
    command->copyImageToBuffer(native.m_image, vk::ImageLayout::eTransferSrcOptimal, buffer.buffer, region);
    const auto host = vk::BufferMemoryBarrier2{}
                          .setBuffer(buffer.buffer)
                          .setSize(VK_WHOLE_SIZE)
                          .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                          .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                          .setSrcStageMask(vk::PipelineStageFlagBits2::eTransfer)
                          .setSrcAccessMask(vk::AccessFlagBits2::eTransferWrite)
                          .setDstStageMask(vk::PipelineStageFlagBits2::eHost)
                          .setDstAccessMask(vk::AccessFlagBits2::eHostRead);
    command->pipelineBarrier2(vk::DependencyInfo{}.setBufferMemoryBarriers(host));
    barrier(*command, native, Access::CopySource, before);
    endUpload(*command);
    void *mapped = nullptr;
    if (vmaMapMemory(buffer.allocator, buffer.allocation, &mapped) != VK_SUCCESS) {
        throw std::runtime_error("GPU readback map failed");
    }
    const auto invalidated = vmaInvalidateAllocation(buffer.allocator, buffer.allocation, 0, VK_WHOLE_SIZE);
    std::vector<std::byte> data(bytes);
    if (invalidated == VK_SUCCESS) {
        std::memcpy(data.data(), mapped, bytes);
    }
    vmaUnmapMemory(buffer.allocator, buffer.allocation);
    if (invalidated != VK_SUCCESS) {
        throw std::runtime_error("GPU readback invalidate failed");
    }
    if (texture.m_format == Format::Bgra8) {
        for (size_t i = 0; i < bytes; i += 4) {
            std::swap(data[i], data[i + 2]);
        }
    }
    return data;
}

void VulkanCommandList::transition(const Texture &texture, Access before, Access after) {
    barrier(m_command, dynamic_cast<const VkTextureObject &>(texture), before, after);
}

void VulkanCommandList::beginRendering(const RenderTarget &target, const ClearValue &clear) {
    std::vector<vk::RenderingAttachmentInfo> colors;
    for (const auto *texture : target.m_colors) {
        vk::ClearValue value{vk::ClearColorValue{clear.m_color}};
        if (texture->m_format == Format::R32Uint) {
            value = vk::ClearValue{vk::ClearColorValue{clear.m_integerColor}};
        }
        colors.push_back(
            vk::RenderingAttachmentInfo{}
                .setImageView(dynamic_cast<const VkTextureObject &>(*texture).m_view)
                .setImageLayout(vk::ImageLayout::eColorAttachmentOptimal)
                .setLoadOp(clear.m_clearColorEnabled ? vk::AttachmentLoadOp::eClear : vk::AttachmentLoadOp::eLoad)
                .setStoreOp(vk::AttachmentStoreOp::eStore)
                .setClearValue(value));
    }
    vk::RenderingAttachmentInfo depth;
    if (target.m_depth) {
        depth.setImageView(dynamic_cast<const VkTextureObject &>(*target.m_depth).m_view)
            .setImageLayout(vk::ImageLayout::eDepthAttachmentOptimal)
            .setLoadOp(clear.m_clearDepthEnabled ? vk::AttachmentLoadOp::eClear : vk::AttachmentLoadOp::eLoad)
            .setStoreOp(vk::AttachmentStoreOp::eStore)
            .setClearValue(vk::ClearValue{vk::ClearDepthStencilValue{clear.m_depth, 0}});
    }
    auto rendering = vk::RenderingInfo{}
                         .setRenderArea(vk::Rect2D{{0, 0}, {target.m_width, target.m_height}})
                         .setLayerCount(1)
                         .setColorAttachments(colors);
    if (target.m_depth) {
        rendering.setPDepthAttachment(&depth);
    }
    m_command.beginRendering(rendering);
    m_command.setViewport(
        0, vk::Viewport{0, 0, static_cast<float>(target.m_width), static_cast<float>(target.m_height), 0, 1});
    m_command.setScissor(0, vk::Rect2D{{0, 0}, {target.m_width, target.m_height}});
}

void VulkanCommandList::endRendering() { m_command.endRendering(); }

void VulkanCommandList::bindPipeline(const Pipeline &pipeline) {
    m_pipeline = &dynamic_cast<const VkPipelineObject &>(pipeline);
    m_command.bindPipeline(m_pipeline->m_bindPoint, *m_pipeline->m_pipeline);
}

void VulkanCommandList::bindGeometry(const Geometry &geometry) {
    const auto &native = dynamic_cast<const VkGeometryObject &>(geometry);
    m_command.bindVertexBuffers(0, native.m_vertices.m_allocation.buffer, vk::DeviceSize{0});
    m_command.bindIndexBuffer(native.m_indices.buffer, 0, vk::IndexType::eUint32);
}

void VulkanCommandList::bindVertexBuffer(const Buffer &buffer) {
    const auto &native = dynamic_cast<const VkBufferObject &>(buffer);
    m_command.bindVertexBuffers(0, native.m_allocation.buffer, vk::DeviceSize{0});
}

void VulkanCommandList::dispatch(const Pipeline &pipeline, const Bindings &bindings, std::span<const std::byte> constants,
                                 uint32_t groupsX, uint32_t groupsY) {
    bindPipeline(pipeline);
    bindResources(bindings);
    if (!constants.empty()) {
        setConstants(constants);
    }
    m_command.dispatch(groupsX, groupsY, 1);
}

void VulkanCommandList::computeToVertex(const Buffer &buffer) {
    const auto &native = dynamic_cast<const VkBufferObject &>(buffer);
    const auto barrier = vk::BufferMemoryBarrier2{}
                             .setBuffer(native.m_allocation.buffer)
                             .setSize(VK_WHOLE_SIZE)
                             .setSrcStageMask(vk::PipelineStageFlagBits2::eComputeShader)
                             .setSrcAccessMask(vk::AccessFlagBits2::eShaderStorageWrite)
                             .setDstStageMask(vk::PipelineStageFlagBits2::eVertexAttributeInput)
                             .setDstAccessMask(vk::AccessFlagBits2::eVertexAttributeRead)
                             .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                             .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED);
    m_command.pipelineBarrier2(vk::DependencyInfo{}.setBufferMemoryBarriers(barrier));
}

void VulkanCommandList::bindResources(const Bindings &bindings) {
    const auto device = m_device;
    const auto set = device
                         .allocateDescriptorSets(vk::DescriptorSetAllocateInfo{}
                                                     .setDescriptorPool(m_descriptors)
                                                     .setSetLayouts(*m_pipeline->m_bindings))
                         .front();
    for (const auto &binding : bindings.m_buffers) {
        const auto &buffer = dynamic_cast<const VkBufferObject &>(*binding.m_buffer);
        const auto info = vk::DescriptorBufferInfo{buffer.m_allocation.buffer, 0, buffer.m_size};
        device.updateDescriptorSets(vk::WriteDescriptorSet{}
                                        .setDstSet(set)
                                        .setDstBinding(binding.m_slot)
                                        .setDescriptorType(buffer.m_usage == BufferUsage::Uniform
                                                               ? vk::DescriptorType::eUniformBuffer
                                                               : vk::DescriptorType::eStorageBuffer)
                                        .setBufferInfo(info),
                                    {});
    }
    for (const auto &binding : bindings.m_textures) {
        std::vector<vk::DescriptorImageInfo> images;
        for (const auto *texture : binding.m_textures) {
            images.emplace_back(*dynamic_cast<const VkSamplerObject &>(*binding.m_sampler).m_sampler,
                                dynamic_cast<const VkTextureObject &>(*texture).m_view,
                                texture->m_format == Format::Depth32 ? vk::ImageLayout::eDepthReadOnlyOptimal
                                                                     : vk::ImageLayout::eShaderReadOnlyOptimal);
        }
        device.updateDescriptorSets(vk::WriteDescriptorSet{}
                                        .setDstSet(set)
                                        .setDstBinding(binding.m_slot)
                                        .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                                        .setImageInfo(images),
                                    {});
    }
    m_command.bindDescriptorSets(m_pipeline->m_bindPoint, *m_pipeline->m_layout, 0, set, {});
}

void VulkanCommandList::setConstants(std::span<const std::byte> data) {
    if (data.size() > m_pipeline->m_desc.m_constantBytes || data.size() % 4) {
        throw std::invalid_argument("Invalid GPU constant range");
    }
    m_command.pushConstants(*m_pipeline->m_layout, m_pipeline->m_constantStages, 0,
                            static_cast<uint32_t>(data.size()), data.data());
}

void VulkanCommandList::draw(const Draw &draw) {
    m_command.draw(draw.m_count, draw.m_instances, draw.m_first, draw.m_firstInstance);
}

void VulkanCommandList::drawIndexed(const Draw &draw) {
    m_command.drawIndexed(draw.m_count, draw.m_instances, draw.m_first, draw.m_vertexOffset, draw.m_firstInstance);
}

vk::CommandBuffer VulkanRhi::current() const { return *m_frames[m_index].m_command; }

void VulkanRhi::waitFrame() {
    if (m_context.getVkDevice().waitForFences(*m_frames[m_index].m_complete, true, timeout()) !=
        vk::Result::eSuccess) {
        throw std::runtime_error("Vulkan frame fence timed out");
    }
}

const vulkan::VulkanDevice &VulkanRhi::context() const { return m_context; }

const vulkan::VulkanSwapchain &VulkanRhi::swapchain() const { return *m_swapchain; }

VulkanRenderStatistics VulkanRhi::statistics() const { return m_statistics; }

bool VulkanRhi::valid() {
    waitIdle();
    return m_validation.errors == 0;
}

uint64_t VulkanRhi::timeout() const { return m_automated ? 5'000'000'000ULL : UINT64_MAX; }

void VulkanRhi::recreate() {
    const auto [width, height] = m_window.framebufferSize();
    if (width <= 0 || height <= 0) {
        return;
    }
    waitIdle();
    auto next = std::make_unique<vulkan::VulkanSwapchain>(m_context.getDevice(), m_context.getVkDevice(),
                                                          *m_resources, width, height, m_swapchain.get());
    m_swapchain = std::move(next);
    m_width = width;
    m_height = height;
    m_dirty = false;
    ++m_statistics.recreations;
}

vk::UniqueCommandBuffer VulkanRhi::beginUpload() {
    if (!m_uploadPool) {
        m_uploadPool = m_context.getVkDevice().createCommandPoolUnique(
            vk::CommandPoolCreateInfo{}.setQueueFamilyIndex(m_context.getGraphicsFamily()));
    }
    auto command =
        std::move(m_context.getVkDevice()
                      .allocateCommandBuffersUnique(
                          vk::CommandBufferAllocateInfo{}.setCommandPool(*m_uploadPool).setCommandBufferCount(1))
                      .front());
    command->begin(vk::CommandBufferBeginInfo{}.setFlags(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
    return command;
}

void VulkanRhi::endUpload(vk::CommandBuffer command) {
    command.end();
    const auto fence = m_context.getVkDevice().createFenceUnique({});
    const auto info = vk::CommandBufferSubmitInfo{}.setCommandBuffer(command);
    m_context.getGraphics().submit2(vk::SubmitInfo2{}.setCommandBufferInfos(info), *fence);
    if (m_context.getVkDevice().waitForFences(*fence, true, timeout()) != vk::Result::eSuccess) {
        throw std::runtime_error("Vulkan upload fence timed out");
    }
}

std::unique_ptr<Pipeline> VulkanRhi::createPipeline(const PipelineDesc &desc) {
    const auto device = m_context.getVkDevice();
    auto out = std::make_unique<VkPipelineObject>();
    out->m_desc = desc;
    const bool compute = !desc.m_computeShader.empty();
    const vk::ShaderStageFlags bindingStages = compute ? vk::ShaderStageFlags{vk::ShaderStageFlagBits::eCompute}
        : vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment;
    out->m_constantStages = compute ? bindingStages : shaderStages(desc.m_constantStages);
    std::vector<vk::DescriptorSetLayoutBinding> bindings;
    for (const auto &binding : desc.m_bindings) {
        bindings.emplace_back(binding.m_slot, descriptorType(binding.m_type), binding.m_count,
                              bindingStages);
    }
    out->m_bindings = device.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(bindings));
    const auto range = vk::PushConstantRange{out->m_constantStages, 0, desc.m_constantBytes};
    auto layoutInfo = vk::PipelineLayoutCreateInfo{}.setSetLayouts(*out->m_bindings);
    if (desc.m_constantBytes) {
        layoutInfo.setPushConstantRanges(range);
    }
    out->m_layout = device.createPipelineLayoutUnique(layoutInfo);
    if (compute) {
        out->m_bindPoint = vk::PipelineBindPoint::eCompute;
        const auto shader = loadShader(device, desc.m_computeShader);
        const auto stage = vk::PipelineShaderStageCreateInfo{}
                               .setStage(vk::ShaderStageFlagBits::eCompute)
                               .setModule(*shader)
                               .setPName("main");
        out->m_pipeline = std::move(device.createComputePipelineUnique(
            {}, vk::ComputePipelineCreateInfo{}.setStage(stage).setLayout(*out->m_layout)).value);
        return out;
    }
    const auto vertex = loadShader(device, desc.m_vertexShader);
    const auto fragment =
        desc.m_fragmentShader.empty() ? vk::UniqueShaderModule{} : loadShader(device, desc.m_fragmentShader);
    std::vector<vk::PipelineShaderStageCreateInfo> stages{vk::PipelineShaderStageCreateInfo{}
                                                              .setStage(vk::ShaderStageFlagBits::eVertex)
                                                              .setModule(*vertex)
                                                              .setPName("main")};
    if (fragment) {
        stages.push_back(vk::PipelineShaderStageCreateInfo{}
                             .setStage(vk::ShaderStageFlagBits::eFragment)
                             .setModule(*fragment)
                             .setPName("main"));
    }
    std::vector<vk::VertexInputAttributeDescription> attributes;
    for (const auto &attribute : desc.m_attributes) {
        const auto format = attribute.m_type == AttributeType::Float2   ? vk::Format::eR32G32Sfloat
                            : attribute.m_type == AttributeType::Float3 ? vk::Format::eR32G32B32Sfloat
                            : attribute.m_type == AttributeType::Int4   ? vk::Format::eR32G32B32A32Sint
                                                                        : vk::Format::eR32G32B32A32Sfloat;
        attributes.emplace_back(attribute.m_location, 0, format, attribute.m_offset);
    }
    const auto binding = vk::VertexInputBindingDescription{0, desc.m_vertexStride, vk::VertexInputRate::eVertex};
    auto input = vk::PipelineVertexInputStateCreateInfo{}.setVertexAttributeDescriptions(attributes);
    if (!attributes.empty()) {
        input.setVertexBindingDescriptions(binding);
    }
    const auto assembly = vk::PipelineInputAssemblyStateCreateInfo{}.setTopology(
        desc.m_lines ? vk::PrimitiveTopology::eLineList : vk::PrimitiveTopology::eTriangleList);
    const auto viewport = vk::PipelineViewportStateCreateInfo{}.setViewportCount(1).setScissorCount(1);
    const auto raster = vk::PipelineRasterizationStateCreateInfo{}
                            .setPolygonMode(desc.m_wireframe ? vk::PolygonMode::eLine : vk::PolygonMode::eFill)
                            .setCullMode(desc.m_cullBack ? vk::CullModeFlagBits::eBack : vk::CullModeFlagBits::eNone)
                            .setFrontFace(vk::FrontFace::eCounterClockwise)
                            .setLineWidth(1)
                            .setDepthBiasEnable(desc.m_depthBias != 0 || desc.m_slopeBias != 0)
                            .setDepthBiasConstantFactor(desc.m_depthBias)
                            .setDepthBiasSlopeFactor(desc.m_slopeBias);
    const auto samples = vk::PipelineMultisampleStateCreateInfo{}.setRasterizationSamples(vk::SampleCountFlagBits::e1);
    const auto attachment = vk::PipelineColorBlendAttachmentState{}
                                .setColorWriteMask(vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                                                   vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA)
                                .setBlendEnable(desc.m_blend)
                                .setSrcColorBlendFactor(vk::BlendFactor::eSrcAlpha)
                                .setDstColorBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha)
                                .setColorBlendOp(vk::BlendOp::eAdd)
                                .setSrcAlphaBlendFactor(vk::BlendFactor::eOne)
                                .setDstAlphaBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha)
                                .setAlphaBlendOp(vk::BlendOp::eAdd);
    std::vector<vk::PipelineColorBlendAttachmentState> attachments(desc.m_colorFormats.size(), attachment);
    const auto blend = vk::PipelineColorBlendStateCreateInfo{}.setAttachments(attachments);
    const auto depth =
        vk::PipelineDepthStencilStateCreateInfo{}
            .setDepthTestEnable(desc.m_depthTest)
            .setDepthWriteEnable(desc.m_depthWrite)
            .setDepthCompareOp(desc.m_depthLessEqual ? vk::CompareOp::eLessOrEqual : vk::CompareOp::eLess);
    const std::array states{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    const auto dynamic = vk::PipelineDynamicStateCreateInfo{}.setDynamicStates(states);
    std::vector<vk::Format> formats;
    for (const auto format : desc.m_colorFormats) {
        formats.push_back(nativeFormat(format));
    }
    const auto rendering =
        vk::PipelineRenderingCreateInfo{}.setColorAttachmentFormats(formats).setDepthAttachmentFormat(
            desc.m_depthAttachment ? vk::Format::eD32Sfloat : vk::Format::eUndefined);
    const auto info = vk::GraphicsPipelineCreateInfo{}
                          .setPNext(&rendering)
                          .setStages(stages)
                          .setPVertexInputState(&input)
                          .setPInputAssemblyState(&assembly)
                          .setPViewportState(&viewport)
                          .setPRasterizationState(&raster)
                          .setPMultisampleState(&samples)
                          .setPColorBlendState(&blend)
                          .setPDepthStencilState(&depth)
                          .setPDynamicState(&dynamic)
                          .setLayout(*out->m_layout);
    out->m_pipeline = device.createGraphicsPipelineUnique(nullptr, info).value;
    return out;
}

} // namespace engine::rhi
