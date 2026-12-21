#define VMA_IMPLEMENTATION
#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include "engine/renderers/vk/VulkanResources.hpp"
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include <algorithm>
#include <cmath>
#include <cstring>
#include <execution>
#include <numeric>
#include <stdexcept>
#include <utility>
namespace engine
{
    VulkanBuffer::VulkanBuffer(VulkanBuffer &&other) noexcept { *this = std::move(other); }
    VulkanBuffer &VulkanBuffer::operator=(VulkanBuffer &&other) noexcept
    {
        if (this != &other)
        {
            reset();
            allocator = std::exchange(other.allocator, {});
            allocation = std::exchange(other.allocation, {});
            buffer = std::exchange(other.buffer, {});
            size = std::exchange(other.size, {});
        }
        return *this;
    }
    VulkanBuffer::~VulkanBuffer() { reset(); }
    void VulkanBuffer::reset() noexcept
    {
        if (allocation)
        {
            vmaDestroyBuffer(allocator, static_cast<VkBuffer>(buffer), allocation);
        }
        allocation = {};
        buffer = nullptr;
        size = 0;
        allocator = {};
    }
    VulkanImage::VulkanImage(VulkanImage &&other) noexcept { *this = std::move(other); }
    VulkanImage &VulkanImage::operator=(VulkanImage &&other) noexcept
    {
        if (this != &other)
        {
            reset();
            allocator = std::exchange(other.allocator, {});
            allocation = std::exchange(other.allocation, {});
            image = std::exchange(other.image, {});
            view = std::move(other.view);
        }
        return *this;
    }
    VulkanImage::~VulkanImage() { reset(); }
    void VulkanImage::reset() noexcept
    {
        view.reset();
        if (allocation)
        {
            vmaDestroyImage(allocator, static_cast<VkImage>(image), allocation);
        }
        allocation = {};
        image = nullptr;
        allocator = {};
    }
    VulkanImage VulkanResources::uploadTexture(vk::Device device, vk::CommandBuffer command, uint32_t width,
                                               uint32_t height, std::span<const uint8_t> rgba, bool srgb, std::vector<VulkanBuffer> &staging)
    {
        if (!width || !height || uint64_t(width) * height * 4 != rgba.size())
        {
            throw std::invalid_argument("Invalid RGBA texture");
        }
        const auto format = srgb ? vk::Format::eR8G8B8A8Srgb : vk::Format::eR8G8B8A8Unorm;
        std::vector<uint8_t> pixels(rgba.begin(), rgba.end());
        std::vector<vk::BufferImageCopy> regions;
        uint32_t w = width, h = height, level = 0;
        size_t offset = 0;
        for (;;)
        {
            regions.emplace_back(offset, 0, 0,
                                 vk::ImageSubresourceLayers{vk::ImageAspectFlagBits::eColor, level, 0, 1}, vk::Offset3D{},
                                 vk::Extent3D{w, h, 1});
            ++level;
            if (w == 1 && h == 1)
            {
                break;
            }
            const auto nw = std::max(1u, w / 2), nh = std::max(1u, h / 2);
            std::vector<uint8_t> next(size_t(nw) * nh * 4);
            // Rows write disjoint destinations and read the completed previous
            // level. Keep small levels serial to avoid scheduling overhead.
            const auto filterRow = [&](uint32_t y)
            {
                for (uint32_t x = 0; x < nw; ++x)
                    for (uint32_t c = 0; c < 4; ++c)
                    {
                        float sum = 0;
                        unsigned count = 0;
                        const auto beginX = x * w / nw, endX = (x + 1) * w / nw;
                        const auto beginY = y * h / nh, endY = (y + 1) * h / nh;
                        for (uint32_t sy = beginY; sy < endY; ++sy)
                            for (uint32_t sx = beginX; sx < endX; ++sx)
                            {
                                float value = pixels[offset + (size_t(sy) * w + sx) * 4 + c] / 255.0f;
                                if (srgb && c < 3)
                                {
                                    value = value <= 0.04045f ? value / 12.92f
                                                              : std::pow((value + 0.055f) / 1.055f, 2.4f);
                                }
                                sum += value;
                                ++count;
                            }
                        float value = sum / static_cast<float>(count);
                        if (srgb && c < 3)
                        {
                            value = value <= 0.0031308f ? value * 12.92f
                                                        : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
                        }
                        next[(size_t(y) * nw + x) * 4 + c] = static_cast<uint8_t>(std::clamp(std::lround(value * 255), 0L, 255L));
                    }
            };
            std::vector<uint32_t> rows(nh);
            std::iota(rows.begin(), rows.end(), 0U);
            if (size_t(nw) * nh >= 4096)
            {
                std::for_each(std::execution::par, rows.begin(), rows.end(), filterRow);
            }
            else
            {
                std::for_each(rows.begin(), rows.end(), filterRow);
            }
            offset = pixels.size();
            pixels.insert(pixels.end(), next.begin(), next.end());
            w = nw;
            h = nh;
        }
        auto result = image(device, {width, height}, format,
                            vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled,
                            vk::ImageAspectFlagBits::eColor, level);
        auto source = buffer(pixels.size(), vk::BufferUsageFlagBits::eTransferSrc, true);
        write(source, std::as_bytes(std::span{pixels}));
        auto barrier = vk::ImageMemoryBarrier2{}
                           .setImage(result.image)
                           .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                           .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                           .setSubresourceRange(
                               vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0, level, 0, 1})
                           .setOldLayout(vk::ImageLayout::eUndefined)
                           .setNewLayout(vk::ImageLayout::eTransferDstOptimal)
                           .setDstStageMask(vk::PipelineStageFlagBits2::eTransfer)
                           .setDstAccessMask(vk::AccessFlagBits2::eTransferWrite);
        command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(barrier));
        command.copyBufferToImage(source.buffer, result.image, vk::ImageLayout::eTransferDstOptimal, regions);
        barrier.setOldLayout(vk::ImageLayout::eTransferDstOptimal)
            .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
            .setSrcStageMask(vk::PipelineStageFlagBits2::eTransfer)
            .setSrcAccessMask(vk::AccessFlagBits2::eTransferWrite)
            .setDstStageMask(vk::PipelineStageFlagBits2::eFragmentShader)
            .setDstAccessMask(vk::AccessFlagBits2::eShaderSampledRead);
        command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(barrier));
        staging.push_back(std::move(source));
        return result;
    }
    VulkanMesh VulkanResources::uploadMesh(
        const Mesh &mesh, vk::CommandBuffer command, std::vector<VulkanBuffer> &staging)
    {
        static_assert(sizeof(unsigned) == sizeof(uint32_t));
        if (mesh.vertices.empty() || mesh.indices.empty())
        {
            throw std::invalid_argument("Empty Vulkan mesh");
        }
        for (const auto index : mesh.indices)
        {
            if (index >= mesh.vertices.size())
            {
                throw std::out_of_range("Vulkan mesh index");
            }
        }
        if (mesh.indices.size() > UINT32_MAX)
        {
            throw std::length_error("Vulkan mesh too large");
        }
        VulkanMesh result;
        const auto upload = [&](auto data, vk::BufferUsageFlags usage, vk::AccessFlags2 access)
        {
            auto source = buffer(data.size_bytes(), vk::BufferUsageFlagBits::eTransferSrc, true);
            write(source, data);
            auto target = buffer(data.size_bytes(), usage | vk::BufferUsageFlagBits::eTransferDst, false);
            command.copyBuffer(source.buffer, target.buffer, vk::BufferCopy{0, 0, data.size_bytes()});
            const auto barrier = vk::BufferMemoryBarrier2{}
                                     .setBuffer(target.buffer)
                                     .setOffset(0)
                                     .setSize(VK_WHOLE_SIZE)
                                     .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                                     .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                                     .setSrcStageMask(vk::PipelineStageFlagBits2::eTransfer)
                                     .setSrcAccessMask(vk::AccessFlagBits2::eTransferWrite)
                                     .setDstStageMask(vk::PipelineStageFlagBits2::eVertexInput)
                                     .setDstAccessMask(access);
            command.pipelineBarrier2(vk::DependencyInfo{}.setBufferMemoryBarriers(barrier));
            staging.push_back(std::move(source));
            return target;
        };
        result.vertices = upload(std::as_bytes(std::span{mesh.vertices}),
                                 vk::BufferUsageFlagBits::eVertexBuffer, vk::AccessFlagBits2::eVertexAttributeRead);
        result.indices = upload(std::as_bytes(std::span{mesh.indices}), vk::BufferUsageFlagBits::eIndexBuffer,
                                vk::AccessFlagBits2::eIndexRead);
        result.indexCount = static_cast<uint32_t>(mesh.indices.size());
        return result;
    }
    VulkanImage VulkanResources::image(vk::Device device, vk::Extent2D extent, vk::Format format,
                                       vk::ImageUsageFlags usage, vk::ImageAspectFlags aspect, uint32_t levels)
    {
        const auto info = vk::ImageCreateInfo{}
                              .setImageType(vk::ImageType::e2D)
                              .setFormat(format)
                              .setExtent(vk::Extent3D{extent.width, extent.height, 1})
                              .setMipLevels(levels)
                              .setArrayLayers(1)
                              .setSamples(vk::SampleCountFlagBits::e1)
                              .setTiling(vk::ImageTiling::eOptimal)
                              .setUsage(usage);
        VmaAllocationCreateInfo allocationInfo{};
        allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        VulkanImage result;
        VkImage raw{};
        if (vmaCreateImage(m_allocator, reinterpret_cast<const VkImageCreateInfo *>(&info), &allocationInfo, &raw,
                           &result.allocation, nullptr) != VK_SUCCESS)
        {
            throw std::runtime_error("VMA image allocation failed");
        }
        result.allocator = m_allocator;
        result.image = raw;
        result.view = device.createImageViewUnique(vk::ImageViewCreateInfo{}
                                                       .setImage(result.image)
                                                       .setViewType(vk::ImageViewType::e2D)
                                                       .setFormat(format)
                                                       .setSubresourceRange(vk::ImageSubresourceRange{aspect, 0, levels, 0, 1}));
        return result;
    }
    VulkanResources::VulkanResources(vk::Instance instance, vk::PhysicalDevice physical, vk::Device device)
    {
        VmaAllocatorCreateInfo info{};
        info.instance = instance;
        info.physicalDevice = physical;
        info.device = device;
        info.vulkanApiVersion = VK_API_VERSION_1_4;
        if (vmaCreateAllocator(&info, &m_allocator) != VK_SUCCESS)
        {
            throw std::runtime_error("VMA allocator creation failed");
        }
    }
    VulkanResources::~VulkanResources()
    {
        if (m_allocator)
        {
            vmaDestroyAllocator(m_allocator);
        }
    }
    VulkanBuffer VulkanResources::buffer(vk::DeviceSize size, vk::BufferUsageFlags usage, bool hostVisible)
    {
        if (!size)
        {
            throw std::invalid_argument("Empty Vulkan buffer");
        }
        const auto info = vk::BufferCreateInfo{}.setSize(size).setUsage(usage);
        VmaAllocationCreateInfo allocationInfo{};
        allocationInfo.usage = VMA_MEMORY_USAGE_AUTO;
        if (hostVisible)
        {
            allocationInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
        }
        VulkanBuffer result;
        VkBuffer raw{};
        if (vmaCreateBuffer(m_allocator, reinterpret_cast<const VkBufferCreateInfo *>(&info), &allocationInfo,
                            &raw, &result.allocation, nullptr) != VK_SUCCESS)
        {
            throw std::runtime_error("VMA buffer allocation failed");
        }
        result.allocator = m_allocator;
        result.buffer = raw;
        result.size = size;
        return result;
    }
    void VulkanResources::write(
        const VulkanBuffer &buffer, std::span<const std::byte> data, vk::DeviceSize offset)
    {
        if (offset > buffer.size || data.size() > buffer.size - offset)
        {
            throw std::out_of_range("Vulkan buffer write");
        }
        void *mapped{};
        if (vmaMapMemory(m_allocator, buffer.allocation, &mapped) != VK_SUCCESS)
        {
            throw std::runtime_error("VMA map failed");
        }
        std::memcpy(static_cast<std::byte *>(mapped) + offset, data.data(), data.size());
        const auto result = vmaFlushAllocation(m_allocator, buffer.allocation, offset, data.size());
        vmaUnmapMemory(m_allocator, buffer.allocation);
        if (result != VK_SUCCESS)
        {
            throw std::runtime_error("VMA flush failed");
        }
    }
}
