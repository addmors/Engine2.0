#pragma once
#define VULKAN_HPP_DISPATCH_LOADER_DYNAMIC 1
#include "engine/assets/Mesh.hpp"
#include <span>
#include <vk_mem_alloc.h>
#include <vulkan/vulkan.hpp>

namespace engine
{
// Move-only allocations must be retired only after their last submission fence.
struct VulkanBuffer {
    VmaAllocator allocator {};
    VmaAllocation allocation {};
    vk::Buffer buffer {};
    vk::DeviceSize size {};
    VulkanBuffer() = default;
    VulkanBuffer(const VulkanBuffer&) = delete;
    VulkanBuffer& operator=(const VulkanBuffer&) = delete;
    VulkanBuffer(VulkanBuffer&& other) noexcept;
    VulkanBuffer& operator=(VulkanBuffer&& other) noexcept;
    ~VulkanBuffer();
    void reset() noexcept;
};
struct VulkanImage {
    VmaAllocator allocator {};
    VmaAllocation allocation {};
    vk::Image image {};
    vk::UniqueImageView view;
    VulkanImage() = default;
    VulkanImage(const VulkanImage&) = delete;
    VulkanImage& operator=(const VulkanImage&) = delete;
    VulkanImage(VulkanImage&& other) noexcept;
    VulkanImage& operator=(VulkanImage&& other) noexcept;
    ~VulkanImage();
    void reset() noexcept;
};
struct VulkanMesh {
    VulkanBuffer vertices;
    VulkanBuffer indices;
    uint32_t indexCount {};
};
class VulkanResources
{
public:
    VulkanResources(vk::Instance instance, vk::PhysicalDevice physical, vk::Device device);
    ~VulkanResources();
    VulkanResources(const VulkanResources&) = delete;
    VulkanResources& operator=(const VulkanResources&) = delete;
    VulkanBuffer buffer(vk::DeviceSize size, vk::BufferUsageFlags usage, bool hostVisible);
    // Records uploads into a command buffer on the graphics queue. CPU input is copied immediately.
    // Keep returned resources and staging alive through submission completion; discard commands on failure.
    VulkanImage uploadTexture(vk::Device device, vk::CommandBuffer command, uint32_t width, uint32_t height,
        std::span<const uint8_t> rgba, bool srgb, std::vector<VulkanBuffer>& staging);
    VulkanMesh uploadMesh(const Mesh& mesh, vk::CommandBuffer command, std::vector<VulkanBuffer>& staging);
    VulkanImage image(vk::Device device, vk::Extent2D extent, vk::Format format, vk::ImageUsageFlags usage,
        vk::ImageAspectFlags aspect, uint32_t levels = 1);
    void write(const VulkanBuffer& buffer, std::span<const std::byte> data, vk::DeviceSize offset = 0);

private:
    VmaAllocator m_allocator {};
};
}
