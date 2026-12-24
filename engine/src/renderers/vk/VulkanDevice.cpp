#define VULKAN_HPP_DISPATCH_LOADER_DYNAMIC 1
#include "VulkanDevice.hpp"
#include "engine/core/Log.hpp"
#include "engine/platform/Window.hpp"
#include <cstdlib>
#include <memory>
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
VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                             VkDebugUtilsMessageTypeFlagsEXT,
                                             const VkDebugUtilsMessengerCallbackDataEXT *data, void *user)
{
    auto &validation = *static_cast<Validation *>(user);
    if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0)
    {
        ++validation.errors;
        Log::error("Vulkan validation: {}", data->pMessage);
    }
    else if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) != 0)
    {
        ++validation.warnings;
        Log::warn("Vulkan validation: {}", data->pMessage);
    }
    return VK_FALSE;
}

} // namespace
void failVulkanAfter(const char *stage)
{
    // Allows testing cleanup after partially completed initialization.
    char *value = nullptr;
    size_t size = 0;
    if (_dupenv_s(&value, &size, "CANDY_VK_SMOKE_FAIL_AFTER") != 0)
    {
        throw std::runtime_error("Cannot read Vulkan smoke fault injection setting");
    }
    const std::unique_ptr<char, decltype(&std::free)> storage{value, &std::free};
    if (value != nullptr && std::string_view{value} == stage)
    {
        throw std::runtime_error(std::string("Injected Vulkan initialization failure after ") + stage);
    }
}

void VulkanDevice::initialize(Window &window, Validation &validationState, bool automated)
{
    if (glfwGetWindowAttrib(window.handle(), GLFW_CLIENT_API) != GLFW_NO_API)
    {
        throw std::runtime_error("Vulkan renderer requires a GLFW_NO_API window");
    }
    uint32_t count = 0;
    const auto extensions = glfwGetRequiredInstanceExtensions(&count);
    if (extensions == nullptr)
    {
        throw std::runtime_error("GLFW reports no Vulkan loader/WSI support");
    }
    vkb::InstanceBuilder builder;
    builder.set_app_name("Candy Vulkan renderer")
        .require_api_version(1, 4)
        .enable_extensions(count, extensions)
        .enable_extension(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME)
        .enable_extension(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
    bool validation = automated;
#ifndef NDEBUG
    validation = true;
#endif
    if (validation)
    {
        builder.enable_validation_layers()
            .set_debug_callback(debugCallback)
            .set_debug_callback_user_data_pointer(&validationState)
            .add_validation_feature_enable(VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT);
    }
    m_instance = checked(builder.build(), "Vulkan 1.4 instance/validation");
    VULKAN_HPP_DEFAULT_DISPATCHER.init(m_instance.fp_vkGetInstanceProcAddr);
    VULKAN_HPP_DEFAULT_DISPATCHER.init(vk::Instance{m_instance.instance});
    failVulkanAfter("instance");
    const auto surfaceResult = glfwCreateWindowSurface(m_instance.instance, window.handle(), nullptr, &m_surface);
    if (surfaceResult != VK_SUCCESS)
    {
        throw std::runtime_error("GLFW Vulkan surface: " + vk::to_string(vk::Result{surfaceResult}));
    }
    const auto features = vk::PhysicalDeviceVulkan13Features{}.setDynamicRendering(true).setSynchronization2(true).setMaintenance4(true);
    const auto maintenance = vk::PhysicalDeviceSwapchainMaintenance1FeaturesEXT{}.setSwapchainMaintenance1(true);
    const auto physical = checked(vkb::PhysicalDeviceSelector{m_instance}
                                      .set_surface(m_surface)
                                      .set_minimum_version(1, 4)
                                      .set_required_features(vk::PhysicalDeviceFeatures{}.setSamplerAnisotropy(true))
                                      .set_required_features_13(features)
                                      .add_required_extension(VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME)
                                      .add_required_extension_features(maintenance)
                                      .select(),
                                  "Vulkan device (1.4, dynamic rendering, synchronization2, swapchain maintenance1)");
    auto enabledPhysical = physical;
    m_nonSolid = vk::PhysicalDevice{physical.physical_device}.getFeatures().fillModeNonSolid != 0;
    char *forceLines = nullptr;
    size_t forceSize = 0;
    _dupenv_s(&forceLines, &forceSize, "CANDY_VK_FORCE_LINES");
    if (forceLines && std::string_view{forceLines} == "1")
    {
        m_nonSolid = false;
    }
    std::free(forceLines);
    enabledPhysical.features.fillModeNonSolid = m_nonSolid;
    Log::info("Vulkan wireframe: {}", m_nonSolid ? "fillModeNonSolid" : "indexed line fallback");
    m_device = checked(vkb::DeviceBuilder{enabledPhysical}.build(), "Vulkan logical device");
    m_vkDevice = vk::Device{m_device.device};
    VULKAN_HPP_DEFAULT_DISPATCHER.init(m_vkDevice);
    m_graphics = vk::Queue{checked(m_device.get_queue(vkb::QueueType::graphics), "graphics queue")};
    m_present = vk::Queue{checked(m_device.get_queue(vkb::QueueType::present), "present queue")};
    m_graphicsFamily = checked(m_device.get_queue_index(vkb::QueueType::graphics), "graphics queue family");
    const auto families = vk::PhysicalDevice{physical.physical_device}.getQueueFamilyProperties();
    if (!(families[m_graphicsFamily].queueFlags & vk::QueueFlagBits::eCompute)) {
        throw std::runtime_error("Vulkan graphics queue must support compute");
    }
    Log::info("Vulkan GPU: {}; validation={}, synchronization validation={}", physical.name, validation, validation);
    failVulkanAfter("device");
}
void VulkanDevice::reset() noexcept
{
    if (m_device.device != VK_NULL_HANDLE)
    {
        vkb::destroy_device(m_device);
        m_device.device = VK_NULL_HANDLE;
    }
    if (m_surface != VK_NULL_HANDLE)
    {
        vkb::destroy_surface(m_instance, m_surface);
        m_surface = VK_NULL_HANDLE;
    }
    if (m_instance.instance != VK_NULL_HANDLE)
    {
        vkb::destroy_instance(m_instance);
        m_instance.instance = VK_NULL_HANDLE;
    }
}
} // namespace engine::vulkan
