#include "VulkanSwapchain.hpp"
#include <stdexcept>
#include <string>

namespace engine::vulkan
{
namespace
{
template <class T> T checked(vkb::Result<T> result, const char *operation)
{
    if (!result)
        throw std::runtime_error(std::string(operation) + ": " + result.error().message());
    return std::move(result).value();
}
} // namespace
VulkanSwapchain::VulkanSwapchain(const vkb::Device &device, vk::Device vkDevice, VulkanResources &resources, int width,
                                 int height, const VulkanSwapchain *previous)
    : m_device(vkDevice)
{
    try
    {
        vkb::SwapchainBuilder builder{device};
        // Match the reference GL framebuffer: shader output is stored without sRGB encoding.
        builder.set_desired_format({VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR});
        builder.add_image_usage_flags(VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        builder.set_desired_extent(static_cast<uint32_t>(width), static_cast<uint32_t>(height))
            .set_desired_present_mode(VK_PRESENT_MODE_FIFO_KHR)
            .set_desired_min_image_count(3);
        if (previous)
        {
            builder.set_old_swapchain(previous->m_bootstrap);
        }
        m_bootstrap = checked(builder.build(), "Vulkan swapchain");
        const auto rawImages = checked(m_bootstrap.get_images(), "Vulkan swapchain images");
        const vk::Format format{m_bootstrap.image_format};
        if (format != vk::Format::eB8G8R8A8Unorm && format != vk::Format::eR8G8B8A8Unorm)
        {
            throw std::runtime_error("Reference GL color parity requires an UNORM swapchain");
        }
        const auto properties = vk::PhysicalDevice{device.physical_device.physical_device}.getFormatProperties(format);
        if (!(properties.optimalTilingFeatures & vk::FormatFeatureFlagBits::eColorAttachment))
        {
            throw std::runtime_error("Swapchain format does not support color attachments");
        }
        for (const auto image : rawImages)
        {
            m_images.emplace_back(image);
            m_views.push_back(vkDevice.createImageViewUnique(
                vk::ImageViewCreateInfo{}
                    .setImage(image)
                    .setViewType(vk::ImageViewType::e2D)
                    .setFormat(format)
                    .setSubresourceRange(vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1})));
            m_rendered.push_back(vkDevice.createSemaphoreUnique({}));
            m_presented.push_back(vkDevice.createFenceUnique({}));
        }
        const auto depthProperties =
            vk::PhysicalDevice{device.physical_device.physical_device}.getFormatProperties(vk::Format::eD32Sfloat);
        if (!(depthProperties.optimalTilingFeatures & vk::FormatFeatureFlagBits::eDepthStencilAttachment))
        {
            throw std::runtime_error("D32 depth attachment unsupported");
        }
        for (auto &attachment : m_depth)
        {
            attachment =
                resources.image(vkDevice, vk::Extent2D{m_bootstrap.extent}, vk::Format::eD32Sfloat,
                                vk::ImageUsageFlagBits::eDepthStencilAttachment, vk::ImageAspectFlagBits::eDepth);
        }
        m_pendingPresent.resize(rawImages.size(), false);
    }
    catch (...)
    {
        m_presented.clear();
        m_rendered.clear();
        m_views.clear();
        if (m_bootstrap.swapchain != VK_NULL_HANDLE)
            vkb::destroy_swapchain(m_bootstrap);
        throw;
    }
}
VulkanSwapchain::~VulkanSwapchain()
{
    m_presented.clear();
    m_rendered.clear();
    m_views.clear();
    if (m_bootstrap.swapchain != VK_NULL_HANDLE)
        vkb::destroy_swapchain(m_bootstrap);
}
vk::ResultValue<uint32_t> VulkanSwapchain::acquire(uint64_t timeout, vk::Semaphore acquired)
{
    auto result = m_device.acquireNextImageKHR(m_bootstrap.swapchain, timeout, acquired, nullptr);
    if ((result.result == vk::Result::eSuccess || result.result == vk::Result::eSuboptimalKHR) &&
        m_pendingPresent.at(result.value))
    {
        const auto fence = *m_presented.at(result.value);
        if (m_device.waitForFences(fence, true, timeout) != vk::Result::eSuccess)
            throw std::runtime_error("Vulkan presentation fence wait failed");
        m_device.resetFences(fence);
        m_pendingPresent[result.value] = false;
    }
    return result;
}
bool VulkanSwapchain::present(vk::Queue graphics, vk::Queue queue, uint32_t image)
{
    // Signal once, after all screenshot submissions for this acquired image.
    const auto signal = vk::SemaphoreSubmitInfo{}
                            .setSemaphore(*m_rendered.at(image))
                            .setStageMask(vk::PipelineStageFlagBits2::eAllCommands);
    graphics.submit2(vk::SubmitInfo2{}.setSignalSemaphoreInfos(signal));
    const vk::SwapchainKHR swapchain{m_bootstrap.swapchain};
    const auto fences = vk::SwapchainPresentFenceInfoEXT{}.setFences(*m_presented.at(image));
    const vk::Semaphore semaphore = *m_rendered.at(image);
    const auto info =
        vk::PresentInfoKHR{}.setPNext(&fences).setWaitSemaphores(semaphore).setSwapchains(swapchain).setImageIndices(
            image);
    m_pendingPresent.at(image) = true;
    try
    {
        return queue.presentKHR(info) == vk::Result::eSuboptimalKHR;
    }
    catch (const vk::OutOfDateKHRError &)
    {
        return true;
    }
    catch (const vk::OutOfHostMemoryError &)
    {
        m_pendingPresent[image] = false;
        throw;
    }
    catch (const vk::OutOfDeviceMemoryError &)
    {
        m_pendingPresent[image] = false;
        throw;
    }
}
void VulkanSwapchain::waitPresentations(uint64_t timeout) const
{
    for (size_t i = 0; i < m_presented.size(); ++i)
        if (m_pendingPresent[i] && m_device.waitForFences(*m_presented[i], true, timeout) != vk::Result::eSuccess)
            throw std::runtime_error("Vulkan presentation fence wait failed");
}
} // namespace engine::vulkan
