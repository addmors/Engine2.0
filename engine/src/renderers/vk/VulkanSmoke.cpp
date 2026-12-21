// The only C API boundaries are vk-bootstrap's types and GLFW surface creation.
#define VULKAN_HPP_DISPATCH_LOADER_DYNAMIC 1
#include <vulkan/vulkan.hpp>
#include <VkBootstrap.h>
#include <imgui.h>
#include <imgui_impl_vulkan.h>
#include "engine/ui/Ui.hpp"
#include "engine/ui/VulkanUi.hpp"
#include "engine/renderers/vk/VulkanResources.hpp"
#include <cstddef>
#include "engine/renderers/Renderer.hpp"
#include "engine/assets/Image.hpp"
#include "engine/renderers/StaticSceneFixture.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include "engine/assets/Mesh.hpp"

#include "engine/renderers/vk/VulkanSmoke.hpp"
#include "engine/core/Log.hpp"
#include "engine/platform/Window.hpp"

#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <filesystem>
#include <cstring>
#include <cmath>
#include <stb_image_write.h>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

VULKAN_HPP_DEFAULT_DISPATCH_LOADER_DYNAMIC_STORAGE

namespace engine
{
    namespace
    {
        constexpr auto forever = std::numeric_limits<uint64_t>::max();

        template <class T>
        T checked(vkb::Result<T> result, const char *operation)
        {
            if (!result)
            {
                throw std::runtime_error(std::string(operation) + ": " + result.error().message());
            }
            return std::move(result).value();
        }

        struct Validation
        {
            std::atomic_uint errors{0};
            std::atomic_uint warnings{0};
        };

        VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                     VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT *data, void *user)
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

        void failAfter(const char *stage)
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

        static_assert(std::is_standard_layout_v<Vertex>);

        struct alignas(16) SceneUniform
        {
            glm::mat4 viewProjection;
            glm::vec4 camera, sunDirection, sunColor, ambient;
            glm::mat4 lightViewProjection;
            glm::vec4 shadowParams;
            glm::mat4 inverseViewProjection;
        };
        struct DrawConstants
        {
            glm::mat4 model{1.0F};
            glm::vec4 color{1.0F};
            uint32_t terrain{}, instanced{}, skinned{}, boneOffset{};
            glm::vec4 material{0.0F, 0.6F, 0.0F, 0.0F};
        };
        static_assert(sizeof(SceneUniform) == 272 && sizeof(DrawConstants) == 112);
        static_assert(offsetof(SceneUniform, camera) == 64 && offsetof(SceneUniform, ambient) == 112 && offsetof(SceneUniform, lightViewProjection) == 128 && offsetof(SceneUniform, shadowParams) == 192 && offsetof(SceneUniform, inverseViewProjection) == 208);
        static_assert(offsetof(DrawConstants, material) == 96);
        static_assert(offsetof(DrawConstants, color) == 64 && offsetof(DrawConstants, terrain) == 80 && offsetof(DrawConstants, instanced) == 84 && offsetof(DrawConstants, skinned) == 88 && offsetof(DrawConstants, boneOffset) == 92);
        struct Packet
        {
            MeshHandle mesh;
            DrawConstants constants;
            std::array<TextureHandle, 5> textures{};
            std::vector<glm::mat4> instances;
            std::vector<glm::mat4> bones;
            vk::DescriptorSet descriptor;
            uint32_t firstInstance{};
            enum class Pass
            {
                Main,
                Shadow,
                Collider,
                Wire,
                Sky
            } pass = Pass::Main;
        };
        struct Frame
        {
            VulkanBuffer uniform;
            VulkanBuffer storage;
            VulkanImage shadow;
            vk::UniqueDescriptorPool descriptors;
            std::vector<VulkanBuffer> retired;
            vk::UniqueCommandPool pool;
            vk::UniqueCommandBuffer command;
            vk::UniqueSemaphore acquired;
            vk::UniqueFence complete;
        };

        struct Swapchain
        {
            vkb::Swapchain bootstrap;
            std::vector<vk::Image> images;
            std::vector<vk::UniqueImageView> views;
            std::array<VulkanImage, 2> depth;
            // Presentation semaphores/fences belong to images, not frame contexts.
            std::vector<vk::UniqueSemaphore> rendered;
            std::vector<vk::UniqueFence> presented;
            std::vector<bool> pendingPresent;
            vk::UniquePipelineLayout layout, compositeLayout;
            vk::UniquePipeline pipeline;
            vk::UniquePipeline shadowPipeline, skyPipeline, colliderPipeline, wirePipeline;
            vk::UniquePipeline pickPipeline, outlinePipeline;

            ~Swapchain()
            {
                shadowPipeline.reset();
                skyPipeline.reset();
                colliderPipeline.reset();
                wirePipeline.reset();
                pipeline.reset();
                outlinePipeline.reset();
                pickPipeline.reset();
                compositeLayout.reset();
                layout.reset();
                presented.clear();
                rendered.clear();
                views.clear();
                if (bootstrap.swapchain != VK_NULL_HANDLE)
                {
                    vkb::destroy_swapchain(bootstrap);
                }
            }
        };

        class VulkanBackend final : public Renderer
        {
        public:
            VulkanBackend(Window &window, Validation &validation) : m_window(window), m_validation(validation) {}
            explicit VulkanBackend(Window &window) : m_window(window), m_validation(m_ownedValidation) {}
            ~VulkanBackend()
            {
                if (m_device.device != VK_NULL_HANDLE)
                {
                    // Also used on exception paths; never wait idle in the frame loop.
                    try
                    {
                        waitIdle();
                    }
                    catch (const std::exception &e)
                    {
                        Log::error("Vulkan shutdown: {}", e.what());
                    }
                    if (m_uiInitialized)
                    {
                        shutdownUi();
                    }
                    clearUiData();
                    m_swapchain.reset();
                    m_captureBuffer.reset();
                    m_uploadStaging.clear();
                    m_meshes.clear();
                    m_lines.clear();
                    for (auto &frame : m_frames)
                    {
                        frame.descriptors.reset();
                    }
                    m_viewColor.reset();
                    m_viewDepth.reset();
                    m_maskPool.reset();
                    m_maskColor.reset();
                    m_pickColor.reset();
                    m_pickDepth.reset();
                    m_pickReadback.reset();
                    m_sampler.reset();
                    m_shadowSampler.reset();
                    for (auto &texture : m_textures)
                    {
                        texture.reset();
                    }
                    for (auto &frame : m_frames)
                    {
                        frame.retired.clear();
                        frame.uniform.reset();
                        frame.storage.reset();
                        frame.shadow.reset();
                    }
                    m_maskLayout.reset();
                    m_descriptorLayout.reset();
                    m_resources.reset();
                    for (auto &frame : m_frames)
                    {
                        frame.command.reset();
                        frame.pool.reset();
                        frame.acquired.reset();
                        frame.complete.reset();
                    }
                    vkb::destroy_device(m_device);
                }
                if (m_surface != VK_NULL_HANDLE)
                {
                    vkb::destroy_surface(m_instance, m_surface);
                }
                if (m_instance.instance != VK_NULL_HANDLE)
                {
                    vkb::destroy_instance(m_instance);
                }
                if (&m_validation == &m_ownedValidation)
                {
                    Log::info("Vulkan renderer shutdown: {} validation errors, {} warnings",
                              m_validation.errors.load(), m_validation.warnings.load());
                }
            }

            std::expected<void, AssetError> init() override
            {
                try
                {
                    if (!m_initialized)
                    {
                        init(false);
                        m_initialized = true;
                    }
                    return {};
                }
                catch (const std::exception &e)
                {
                    return std::unexpected(AssetError{AssetError::Kind::Unknown, e.what()});
                }
            }
            void setViewportSize(int width, int height) override
            {
                width = std::max(width, 1);
                height = std::max(height, 1);
                if (m_viewExtent == vk::Extent2D{static_cast<uint32_t>(width), static_cast<uint32_t>(height)})
                {
                    return;
                }
                waitIdle();
                if (m_viewDescriptor)
                {
                    ImGui_ImplVulkan_RemoveTexture(m_viewDescriptor);
                    m_viewDescriptor = VK_NULL_HANDLE;
                }
                m_viewExtent = vk::Extent2D{static_cast<uint32_t>(width), static_cast<uint32_t>(height)};
                m_viewColor = m_resources->image(m_vkDevice, m_viewExtent, static_cast<vk::Format>(m_swapchain->bootstrap.image_format),
                                                 vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled, vk::ImageAspectFlagBits::eColor);
                m_viewDepth = m_resources->image(m_vkDevice, m_viewExtent, vk::Format::eD32Sfloat,
                                                 vk::ImageUsageFlagBits::eDepthStencilAttachment, vk::ImageAspectFlagBits::eDepth);
                m_maskPool.reset();
                m_maskColor.reset();
                m_pickColor.reset();
                m_pickDepth.reset();
                m_pickReadback.reset();
                m_pickReady = false;
                m_viewDescriptor = ImGui_ImplVulkan_AddTexture(static_cast<VkSampler>(*m_sampler), static_cast<VkImageView>(*m_viewColor.view), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
            uintptr_t viewportTexture() const override { return reinterpret_cast<uintptr_t>(m_viewDescriptor); }

            void resize(int width, int height) override { m_dirty = m_dirty || width != m_width || height != m_height; }
            MeshHandle uploadMesh(const Mesh &mesh) override
            {
                int maxBone = -1;
                for (const auto &vertex : mesh.vertices)
                {
                    for (size_t i = 0; i < 4; ++i)
                    {
                        const auto weight = vertex.boneWeights[i];
                        if (!std::isfinite(weight) || weight < 0.0F)
                        {
                            throw std::runtime_error("Invalid Vulkan bone weight");
                        }
                        if (weight == 0.0F)
                        {
                            continue;
                        }
                        const auto id = vertex.boneIds[i];
                        if (id < 0 || id >= 128)
                        {
                            throw std::runtime_error("Invalid Vulkan bone ID");
                        }
                        maxBone = std::max(maxBone, id);
                    }
                }
                auto command = beginUpload();
                m_meshes.push_back(m_resources->uploadMesh(mesh, command, m_uploadStaging));
                endUpload(command);
                if (!m_nonSolid)
                {
                    Mesh lines = mesh;
                    lines.indices.clear();
                    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
                    {
                        const auto a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
                        lines.indices.insert(lines.indices.end(), {a, b, b, c, c, a});
                    }
                    command = beginUpload();
                    m_lines.push_back(m_resources->uploadMesh(lines, command, m_uploadStaging));
                    endUpload(command);
                }
                else
                {
                    m_lines.emplace_back();
                }
                m_meshMaxBone.push_back(maxBone);
                return {static_cast<uint32_t>(m_meshes.size())};
            }
            TextureHandle createTextureFromFile(const std::string &path, bool srgb) override
            {
                const auto image = loadImage(path, 4);
                if (!image)
                {
                    throw std::runtime_error(image.error().message);
                }
                return createTexture(*image, srgb);
            }
            TextureHandle createTexture(const ImageData &image, bool srgb) override
            {
                if (image.width <= 0 || image.height <= 0 || image.channels != 4 || image.pixels.size() != static_cast<size_t>(image.width) * static_cast<size_t>(image.height) * 4)
                {
                    throw std::runtime_error("texture requires RGBA8 pixels");
                }
                auto command = beginUpload();
                m_textures.push_back(m_resources->uploadTexture(m_vkDevice, command,
                                                                static_cast<uint32_t>(image.width), static_cast<uint32_t>(image.height), image.pixels, srgb, m_uploadStaging));
                endUpload(command);
                return {static_cast<uint32_t>(m_textures.size())};
            }
            void releaseMesh(MeshHandle mesh) override
            {
                if (!mesh || mesh.value > m_meshes.size())
                {
                    return;
                }
                waitIdle();
                const auto index = mesh.value - 1;
                m_meshes[index] = VulkanMesh{};
                m_lines[index] = VulkanMesh{};
                m_meshMaxBone[index] = -1;
            }
            void releaseTexture(TextureHandle texture) override
            {
                // Slot 1 is the backend's white fallback, never a public upload.
                if (texture.value <= 1 || texture.value > m_textures.size())
                {
                    return;
                }
                waitIdle();
                m_textures[texture.value - 1].reset();
            }
            void beginFrame(const Environment &environment) override
            {
                m_environment = environment;
                m_packets.clear();
                m_selection.clear();
                m_selectionRequested = false;
                m_pickReady = false;
                clearUiData();
                m_hasShadow = false;
                m_inShadow = false;
            }
            void drawSelection(const SelectionDraw &value) override { m_selection.push_back(value); }
            void finishSelection() override
            {
                if (!m_viewColor.image)
                {
                    return;
                }
                m_selectionRequested = true;
                if (!m_pickColor.image)
                {
                    m_pickColor = m_resources->image(m_vkDevice, m_viewExtent, vk::Format::eR32Uint, vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eTransferSrc, vk::ImageAspectFlagBits::eColor);
                    m_maskColor = m_resources->image(m_vkDevice, m_viewExtent, vk::Format::eR32G32B32A32Sfloat, vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled, vk::ImageAspectFlagBits::eColor);
                    const auto poolSize = vk::DescriptorPoolSize{vk::DescriptorType::eCombinedImageSampler, 1};
                    m_maskPool = m_vkDevice.createDescriptorPoolUnique(vk::DescriptorPoolCreateInfo{}.setMaxSets(1).setPoolSizes(poolSize));
                    m_maskSet = m_vkDevice.allocateDescriptorSets(vk::DescriptorSetAllocateInfo{}.setDescriptorPool(*m_maskPool).setSetLayouts(*m_maskLayout)).front();
                    const auto maskImage = vk::DescriptorImageInfo{*m_sampler, *m_maskColor.view, vk::ImageLayout::eShaderReadOnlyOptimal};
                    const auto maskWrite = vk::WriteDescriptorSet{}.setDstSet(m_maskSet).setDstBinding(0).setDescriptorType(vk::DescriptorType::eCombinedImageSampler).setImageInfo(maskImage);
                    m_vkDevice.updateDescriptorSets(maskWrite, {});
                    m_pickDepth = m_resources->image(m_vkDevice, m_viewExtent, vk::Format::eD32Sfloat, vk::ImageUsageFlagBits::eDepthStencilAttachment, vk::ImageAspectFlagBits::eDepth);
                    m_pickReadback = m_resources->buffer(sizeof(uint32_t), vk::BufferUsageFlagBits::eTransferDst, true);
                }
            }
            uint32_t readPickingId(int x, int y) override
            {
                if (!m_pickReady || x < 0 || y < 0 || x >= int(m_viewExtent.width) || y >= int(m_viewExtent.height))
                {
                    return 0;
                }
                // Queue order puts this copy after the previous scene submission.
                // The upload fence also protects its command pool and the tiny readback.
                const auto command = beginUpload();
                const auto copy = vk::BufferImageCopy{}.setImageSubresource(vk::ImageSubresourceLayers{vk::ImageAspectFlagBits::eColor, 0, 0, 1}).setImageOffset(vk::Offset3D{x, y, 0}).setImageExtent(vk::Extent3D{1, 1, 1});
                command.copyImageToBuffer(m_pickColor.image, vk::ImageLayout::eTransferSrcOptimal, m_pickReadback.buffer, copy);
                const auto host = vk::BufferMemoryBarrier2{}.setBuffer(m_pickReadback.buffer).setSize(VK_WHOLE_SIZE).setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED).setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED).setSrcStageMask(vk::PipelineStageFlagBits2::eTransfer).setSrcAccessMask(vk::AccessFlagBits2::eTransferWrite).setDstStageMask(vk::PipelineStageFlagBits2::eHost).setDstAccessMask(vk::AccessFlagBits2::eHostRead);
                command.pipelineBarrier2(vk::DependencyInfo{}.setBufferMemoryBarriers(host));
                endUpload(command);
                void *data = nullptr;
                if (vmaMapMemory(m_pickReadback.allocator, m_pickReadback.allocation, &data) != VK_SUCCESS)
                {
                    return 0;
                }
                const auto result = vmaInvalidateAllocation(m_pickReadback.allocator, m_pickReadback.allocation, 0, VK_WHOLE_SIZE);
                uint32_t id = 0;
                if (result == VK_SUCCESS)
                {
                    std::memcpy(&id, data, 4);
                }
                vmaUnmapMemory(m_pickReadback.allocator, m_pickReadback.allocation);
                return id;
            }
            void beginMainPass() override {}
            void endMainPass() override {}
            void beginShadowPass(const glm::mat4 &light) override
            {
                m_light = light;
                m_hasShadow = true;
                m_inShadow = true;
            }
            void endShadowPass() override { m_inShadow = false; }
            void beginOverlayPass() override {}
            void endOverlayPass() override {}
            void renderUi(Ui &ui) override { ui.renderFrame(); }
            bool saveScreenshot(const std::string &path) override
            {
                if (path.empty())
                {
                    return false;
                }
                m_capturePath = path;
                try
                {
                    const bool rendered = draw(true);
                    if (!rendered)
                    {
                        m_capturePath.clear();
                    }
                    return rendered;
                }
                catch (const std::exception &e)
                {
                    m_capturePath.clear();
                    m_captureBuffer.reset();
                    Log::error("Vulkan screenshot: {}", e.what());
                    return false;
                }
            }
            void present(Window &) override
            {
                if (m_pendingImage)
                {
                    presentRecorded();
                }
                else
                {
                    (void)draw();
                }
            }
            void draw(const MeshDraw &value) override
            {
                Packet packet;
                packet.mesh = value.mesh;
                packet.constants.model = value.model;
                packet.constants.material = glm::vec4{value.material.metallic, value.material.roughness, 0.0F, 0.0F};
                packet.constants.color = glm::vec4{value.color, 1};
                packet.pass = m_inShadow ? Packet::Pass::Shadow : Packet::Pass::Main;
                m_packets.push_back(std::move(packet));
            }
            void draw(const InstancedDraw &value) override
            {
                if (value.instances.empty())
                {
                    return;
                }
                Packet packet;
                packet.mesh = value.mesh;
                packet.instances = value.instances;
                packet.constants.instanced = 1;
                packet.constants.color = glm::vec4{value.color, 1};
                packet.constants.material = glm::vec4{value.material.metallic, value.material.roughness, 0.0F, 0.0F};
                packet.pass = m_inShadow ? Packet::Pass::Shadow : Packet::Pass::Main;
                m_packets.push_back(std::move(packet));
            }
            void draw(const TerrainDraw &value) override
            {
                Packet packet;
                packet.mesh = value.mesh;
                packet.textures = value.textures;
                packet.constants.terrain = 1;
                packet.constants.material = glm::vec4{value.material.metallic, value.material.roughness, 0.0F, 0.0F};
                packet.pass = m_inShadow ? Packet::Pass::Shadow : Packet::Pass::Main;
                m_packets.push_back(std::move(packet));
            }
            void draw(const SkinnedDraw &value) override
            {
                if (!value.mesh || value.mesh.value > m_meshes.size() || value.bones.empty() || value.bones.size() > 128 || m_meshMaxBone[value.mesh.value - 1] >= static_cast<int>(value.bones.size()))
                {
                    throw std::runtime_error("Invalid Vulkan skinned mesh/palette range");
                }
                for (const auto &bone : value.bones)
                {
                    for (int c = 0; c < 4; ++c)
                    {
                        for (int r = 0; r < 4; ++r)
                        {
                            if (!std::isfinite(bone[c][r]))
                            {
                                throw std::runtime_error("Non-finite Vulkan bone matrix");
                            }
                        }
                    }
                }
                Packet packet;
                packet.mesh = value.mesh;
                packet.constants.model = value.model;
                packet.constants.material = glm::vec4{value.material.metallic, value.material.roughness, 0.0F, 0.0F};
                packet.constants.skinned = 1;
                packet.bones = value.bones;
                std::copy(value.textures.begin(), value.textures.end(), packet.textures.begin());
                packet.pass = m_inShadow ? Packet::Pass::Shadow : Packet::Pass::Main;
                m_packets.push_back(std::move(packet));
            }
            void draw(const ColliderDraw &value) override
            {
                if (m_inShadow || !value.mesh || value.instances.empty())
                {
                    return;
                }
                Packet packet;
                packet.mesh = value.mesh;
                packet.instances = value.instances;
                packet.constants.instanced = 1;
                packet.constants.color = glm::vec4{value.color, value.alpha};
                packet.pass = Packet::Pass::Collider;
                m_packets.push_back(std::move(packet));
            }
            void draw(const WireframeDraw &value) override
            {
                if (m_inShadow || !value.mesh)
                {
                    return;
                }
                Packet packet;
                packet.mesh = value.mesh;
                packet.constants.color = glm::vec4{value.color, value.alpha};
                packet.pass = Packet::Pass::Wire;
                m_packets.push_back(std::move(packet));
            }
            void drawSky() override
            {
                Packet packet;
                packet.pass = Packet::Pass::Sky;
                m_packets.push_back(std::move(packet));
            }

            void init(bool automated)
            {
                m_automated = automated;
                m_waitTimeout = automated ? 5'000'000'000ULL : forever;
                if (glfwGetWindowAttrib(m_window.handle(), GLFW_CLIENT_API) != GLFW_NO_API)
                {
                    throw std::runtime_error("Vulkan smoke requires a GLFW_NO_API window");
                }
                uint32_t count = 0;
                const auto extensions = glfwGetRequiredInstanceExtensions(&count);
                if (extensions == nullptr)
                {
                    throw std::runtime_error("GLFW reports no Vulkan loader/WSI support");
                }
                vkb::InstanceBuilder builder;
                builder.set_app_name("Candy Vulkan smoke").require_api_version(1, 4).enable_extensions(count, extensions).enable_extension(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME).enable_extension(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
                bool validation = automated;
#ifndef NDEBUG
                validation = true;
#endif
                if (validation)
                {
                    builder.enable_validation_layers().set_debug_callback(debugCallback).set_debug_callback_user_data_pointer(&m_validation).add_validation_feature_enable(VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT);
                }
                m_instance = checked(builder.build(), "Vulkan 1.4 instance/validation");
                VULKAN_HPP_DEFAULT_DISPATCHER.init(m_instance.fp_vkGetInstanceProcAddr);
                VULKAN_HPP_DEFAULT_DISPATCHER.init(vk::Instance{m_instance.instance});
                failAfter("instance");
                const auto surfaceResult = glfwCreateWindowSurface(m_instance.instance, m_window.handle(), nullptr, &m_surface);
                if (surfaceResult != VK_SUCCESS)
                {
                    throw std::runtime_error("GLFW Vulkan surface: " + vk::to_string(vk::Result{surfaceResult}));
                }
                const auto features = vk::PhysicalDeviceVulkan13Features{}.setDynamicRendering(true).setSynchronization2(true);
                const auto maintenance = vk::PhysicalDeviceSwapchainMaintenance1FeaturesEXT{}.setSwapchainMaintenance1(true);
                const auto physical = checked(vkb::PhysicalDeviceSelector{m_instance}.set_surface(m_surface).set_minimum_version(1, 4).set_required_features(vk::PhysicalDeviceFeatures{}.setSamplerAnisotropy(true)).set_required_features_13(features).add_required_extension(VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME).add_required_extension_features(maintenance).select(),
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
                Log::info("Vulkan GPU: {}; validation={}, synchronization validation={}", physical.name, validation, validation);
                failAfter("device");
                m_resources = std::make_unique<VulkanResources>(vk::Instance{m_instance.instance},
                                                                vk::PhysicalDevice{physical.physical_device}, m_vkDevice);
                failAfter("allocator");
                for (auto &frame : m_frames)
                {
                    frame.pool = m_vkDevice.createCommandPoolUnique(vk::CommandPoolCreateInfo{}
                                                                        .setQueueFamilyIndex(m_graphicsFamily));
                    auto commands = m_vkDevice.allocateCommandBuffersUnique(vk::CommandBufferAllocateInfo{}
                                                                                .setCommandPool(*frame.pool)
                                                                                .setCommandBufferCount(1));
                    frame.command = std::move(commands.front());
                    frame.acquired = m_vkDevice.createSemaphoreUnique({});
                    frame.complete = m_vkDevice.createFenceUnique(vk::FenceCreateInfo{}.setFlags(vk::FenceCreateFlagBits::eSignaled));
                    name(*frame.pool, "smoke frame command pool");
                    name(*frame.command, "static scene commands");
                    name(*frame.acquired, "smoke acquired image");
                    name(*frame.complete, "smoke frame complete");
                }
                initResources();
                failAfter("resources");
                recreate();
                failAfter("swapchain");
            }

            void initializeUi()
            {
                if (m_uiInitialized)
                {
                    throw std::runtime_error("Vulkan UI already initialized");
                }
                m_uiFormat = m_swapchain->bootstrap.image_format;
                ImGui_ImplVulkan_InitInfo info{};
                info.ApiVersion = VK_API_VERSION_1_4;
                info.Instance = m_instance.instance;
                info.PhysicalDevice = m_device.physical_device.physical_device;
                info.Device = m_device.device;
                info.QueueFamily = m_graphicsFamily;
                info.Queue = static_cast<VkQueue>(m_graphics);
                info.DescriptorPoolSize = 128;
                info.MinImageCount = 2;
                info.ImageCount = static_cast<uint32_t>(m_swapchain->images.size());
                info.UseDynamicRendering = true;
                info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
                auto &rendering = info.PipelineInfoMain.PipelineRenderingCreateInfo;
                rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
                rendering.colorAttachmentCount = 1;
                rendering.pColorAttachmentFormats = &m_uiFormat;
                rendering.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
                rendering.stencilAttachmentFormat = VK_FORMAT_UNDEFINED;
                info.CheckVkResultFn = [](VkResult result)
                {
                    if (result < 0)
                    {
                        throw std::runtime_error("ImGui Vulkan: " + vk::to_string(vk::Result{result}));
                    }
                };
                try
                {
                    if (!ImGui_ImplVulkan_Init(&info))
                    {
                        throw std::runtime_error("ImGui Vulkan initialization failed");
                    }
                }
                catch (...)
                {
                    if (ImGui::GetIO().BackendRendererUserData)
                    {
                        ImGui_ImplVulkan_Shutdown();
                    }
                    throw;
                }
                m_uiInitialized = true;
                try
                {
                    failAfter("ui");
                }
                catch (...)
                {
                    shutdownUi();
                    throw;
                }
            }
            void shutdownUi()
            {
                if (!m_uiInitialized)
                {
                    return;
                }
                try
                {
                    waitIdle();
                }
                catch (const std::exception &e)
                {
                    Log::error("Vulkan UI shutdown wait: {}", e.what());
                }
                clearUiData();
                if (m_viewDescriptor)
                {
                    ImGui_ImplVulkan_RemoveTexture(m_viewDescriptor);
                    m_viewDescriptor = VK_NULL_HANDLE;
                }
                ImGui_ImplVulkan_Shutdown();
                m_uiInitialized = false;
            }
            void beginUiFrame()
            {
                // The backend cycles its own vertex/index buffers; GPU completion precedes reuse.
                wait(*m_frames[m_frame].complete);
                ImGui_ImplVulkan_NewFrame();
            }
            void clearUiData()
            {
                for (auto *list : m_uiData.CmdLists)
                {
                    IM_DELETE(list);
                }
                m_uiData.Clear();
            }
            void queueUi()
            {
                clearUiData();
                auto *source = ImGui::GetDrawData();
                if (source->Textures)
                {
                    bool update = false;
                    for (auto *texture : *source->Textures)
                    {
                        update |= texture->Status != ImTextureStatus_OK;
                    }
                    if (update)
                    {
                        // Font atlas updates may replace resources referenced by either frame.
                        for (auto &frame : m_frames)
                        {
                            wait(*frame.complete);
                        }
                        for (auto *texture : *source->Textures)
                        {
                            if (texture->Status != ImTextureStatus_OK)
                            {
                                ImGui_ImplVulkan_UpdateTexture(texture);
                            }
                        }
                    }
                }
                m_uiData.Valid = source->Valid;
                m_uiData.OwnerViewport = source->OwnerViewport;
                m_uiData.DisplayPos = source->DisplayPos;
                m_uiData.DisplaySize = source->DisplaySize;
                m_uiData.FramebufferScale = source->FramebufferScale;
                m_uiData.TotalIdxCount = source->TotalIdxCount;
                m_uiData.TotalVtxCount = source->TotalVtxCount;
                for (auto *list : source->CmdLists)
                {
                    m_uiData.CmdLists.push_back(list->CloneOutput());
                }
                m_uiData.CmdListsCount = m_uiData.CmdLists.Size;
            }

            void requestCapture(const std::string &path) { m_capturePath = path; }
            bool validationPassed()
            {
                waitIdle();
                return m_validation.errors == 0;
            }
            bool draw(bool deferPresent = false)
            {
                const auto [width, height] = m_window.framebufferSize();
                // Windows may retain a nonzero client size while iconified.
                if (width <= 0 || height <= 0 || glfwGetWindowAttrib(m_window.handle(), GLFW_ICONIFIED))
                {
                    ++suspended;
                    return false;
                }
                if (!m_swapchain || m_dirty || m_width != width || m_height != height)
                {
                    recreate();
                }
                auto &frame = m_frames[m_frame];
                wait(*frame.complete);
                retired += static_cast<unsigned>(frame.retired.size());
                frame.retired.clear();
                if (m_automated && (frames == 35 || frames == 95))
                {
                    auto &other = m_frames[(m_frame + 1) % m_frames.size()];
                    other.retired.push_back(std::move(other.storage));
                    // Descriptors continue to reference the retained allocation until its fence.
                }
                prepareFrame(frame);
                uint32_t image = m_pendingImage.value_or(0);
                vk::Result acquired = vk::Result::eSuccess;
                const bool alreadyAcquired = m_pendingImage.has_value();
                if (!alreadyAcquired)
                {
                    try
                    {
                        const auto result = m_vkDevice.acquireNextImageKHR(m_swapchain->bootstrap.swapchain,
                                                                           m_waitTimeout, *frame.acquired, nullptr);
                        acquired = result.result;
                        image = result.value;
                    }
                    catch (const vk::OutOfDateKHRError &)
                    {
                        m_dirty = true;
                        return false; // The signaled frame fence remains reusable.
                    }
                    if (acquired != vk::Result::eSuccess && acquired != vk::Result::eSuboptimalKHR)
                    {
                        if (acquired == vk::Result::eTimeout || acquired == vk::Result::eNotReady)
                        {
                            return false;
                        }
                        throw std::runtime_error("Vulkan image acquisition: " + vk::to_string(acquired));
                    }
                    if (m_swapchain->pendingPresent[image])
                    {
                        wait(*m_swapchain->presented[image]);
                        m_vkDevice.resetFences(*m_swapchain->presented[image]);
                        m_swapchain->pendingPresent[image] = false;
                    }
                }
                m_vkDevice.resetCommandPool(*frame.pool);
                record(*frame.command, image);
                // Reset only once acquisition and recording have succeeded.
                m_vkDevice.resetFences(*frame.complete);
                const auto waitInfo = vk::SemaphoreSubmitInfo{}.setSemaphore(*frame.acquired).setStageMask(vk::PipelineStageFlagBits2::eColorAttachmentOutput);
                const auto commandInfo = vk::CommandBufferSubmitInfo{}.setCommandBuffer(*frame.command);
                auto submit = vk::SubmitInfo2{}.setCommandBufferInfos(commandInfo);
                if (!alreadyAcquired)
                {
                    submit.setWaitSemaphoreInfos(waitInfo);
                }
                m_graphics.submit2(submit, *frame.complete);
                m_dirty = m_dirty || acquired == vk::Result::eSuboptimalKHR;
                m_pendingImage = image;
                if (m_captureBuffer.buffer)
                {
                    wait(*frame.complete);
                    saveValidationCapture();
                    m_captureBuffer.reset();
                }
                if (!deferPresent)
                {
                    presentRecorded();
                }
                return true;
            }

            void presentRecorded()
            {
                const uint32_t image = *m_pendingImage;
                // Signal once, after all screenshot submissions for this acquired image.
                const auto signal = vk::SemaphoreSubmitInfo{}.setSemaphore(*m_swapchain->rendered[image]).setStageMask(vk::PipelineStageFlagBits2::eAllCommands);
                m_graphics.submit2(vk::SubmitInfo2{}.setSignalSemaphoreInfos(signal));
                const vk::SwapchainKHR swapchain{m_swapchain->bootstrap.swapchain};
                const vk::Fence presentFence = *m_swapchain->presented[image];
                const auto fences = vk::SwapchainPresentFenceInfoEXT{}.setFences(presentFence);
                const vk::Semaphore rendered = *m_swapchain->rendered[image];
                const auto presentInfo = vk::PresentInfoKHR{}.setPNext(&fences).setWaitSemaphores(rendered).setSwapchains(swapchain).setImageIndices(image);
                m_swapchain->pendingPresent[image] = true;
                try
                {
                    m_dirty = (m_present.presentKHR(presentInfo) == vk::Result::eSuboptimalKHR) || m_dirty;
                }
                catch (const vk::OutOfDateKHRError &)
                {
                    m_dirty = true;
                }
                catch (const vk::OutOfHostMemoryError &)
                {
                    m_swapchain->pendingPresent[image] = false;
                    throw;
                }
                catch (const vk::OutOfDeviceMemoryError &)
                {
                    m_swapchain->pendingPresent[image] = false;
                    throw;
                }

                m_frame = (m_frame + 1) % m_frames.size();
                ++frames;
                m_pendingImage.reset();
            }

            void waitIdle()
            {
                if (m_pendingImage)
                {
                    presentRecorded();
                }
                m_vkDevice.waitIdle();
                if (m_swapchain)
                {
                    for (size_t i = 0; i < m_swapchain->presented.size(); ++i)
                    {
                        if (m_swapchain->pendingPresent[i])
                        {
                            wait(*m_swapchain->presented[i]);
                        }
                    }
                }
            }

            unsigned retired = 0;
            unsigned frames = 0;
            unsigned recreations = 0;
            unsigned suspended = 0;

        private:
            template <class Handle>
            void name(Handle handle, const char *label)
            {
                if (m_instance.debug_messenger != VK_NULL_HANDLE)
                {
                    m_vkDevice.setDebugUtilsObjectNameEXT(vk::DebugUtilsObjectNameInfoEXT{}
                                                              .setObjectType(Handle::objectType)
                                                              .setObjectHandle(std::bit_cast<uint64_t>(static_cast<typename Handle::CType>(handle)))
                                                              .setPObjectName(label));
                }
            }

            void wait(vk::Fence fence)
            {
                if (m_vkDevice.waitForFences(fence, true, m_waitTimeout) != vk::Result::eSuccess)
                {
                    throw std::runtime_error("Vulkan fence wait failed");
                }
            }

            vk::UniqueShaderModule shader(const char *file)
            {
                const auto path = std::string(CANDY_VK_SHADERS_DIR) + "/" + file;
                std::ifstream input(path, std::ios::binary | std::ios::ate);
                if (!input)
                {
                    throw std::runtime_error("Cannot open SPIR-V: " + path);
                }
                const auto size = static_cast<std::streamsize>(input.tellg());
                if (size <= 0 || size % 4 != 0)
                {
                    throw std::runtime_error("Invalid SPIR-V size: " + path);
                }
                std::vector<uint32_t> words(static_cast<size_t>(size) / 4);
                input.seekg(0);
                if (!input.read(reinterpret_cast<char *>(words.data()), size))
                {
                    throw std::runtime_error("Cannot read SPIR-V: " + path);
                }
                return m_vkDevice.createShaderModuleUnique(vk::ShaderModuleCreateInfo{}.setCode(words));
            }

            vk::CommandBuffer beginUpload()
            {
                auto &frame = m_frames[0];
                wait(*frame.complete);
                m_vkDevice.resetCommandPool(*frame.pool);
                auto command = *frame.command;
                command.begin(vk::CommandBufferBeginInfo{}.setFlags(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
                return command;
            }
            void endUpload(vk::CommandBuffer command)
            {
                command.end();
                auto &frame = m_frames[0];
                m_vkDevice.resetFences(*frame.complete);
                const auto info = vk::CommandBufferSubmitInfo{}.setCommandBuffer(command);
                m_graphics.submit2(vk::SubmitInfo2{}.setCommandBufferInfos(info), *frame.complete);
                wait(*frame.complete);
                m_uploadStaging.clear();
            }
            void initResources()
            {
                const std::array bindings{
                    vk::DescriptorSetLayoutBinding{0, vk::DescriptorType::eUniformBuffer, 1, vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment},
                    vk::DescriptorSetLayoutBinding{1, vk::DescriptorType::eCombinedImageSampler, 5, vk::ShaderStageFlagBits::eFragment},
                    vk::DescriptorSetLayoutBinding{2, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment},
                    vk::DescriptorSetLayoutBinding{3, vk::DescriptorType::eStorageBuffer, 1, vk::ShaderStageFlagBits::eVertex}};
                const auto maskBinding = vk::DescriptorSetLayoutBinding{0, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment};
                m_maskLayout = m_vkDevice.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(maskBinding));
                m_descriptorLayout = m_vkDevice.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(bindings));
                m_sampler = m_vkDevice.createSamplerUnique(vk::SamplerCreateInfo{}.setMagFilter(vk::Filter::eLinear).setMinFilter(vk::Filter::eLinear).setMipmapMode(vk::SamplerMipmapMode::eLinear).setAnisotropyEnable(true).setMaxAnisotropy(vk::PhysicalDevice{m_device.physical_device.physical_device}.getProperties().limits.maxSamplerAnisotropy).setAddressModeU(vk::SamplerAddressMode::eRepeat).setAddressModeV(vk::SamplerAddressMode::eRepeat).setMaxLod(VK_LOD_CLAMP_NONE));
                m_shadowSampler = m_vkDevice.createSamplerUnique(vk::SamplerCreateInfo{}
                                                                     .setMagFilter(vk::Filter::eLinear)
                                                                     .setMinFilter(vk::Filter::eLinear)
                                                                     .setAddressModeU(vk::SamplerAddressMode::eClampToBorder)
                                                                     .setAddressModeV(vk::SamplerAddressMode::eClampToBorder)
                                                                     .setCompareEnable(true)
                                                                     .setCompareOp(vk::CompareOp::eLessOrEqual)
                                                                     .setBorderColor(vk::BorderColor::eFloatOpaqueWhite));
                const auto shadowFeatures = vk::PhysicalDevice{m_device.physical_device.physical_device}
                                                .getFormatProperties(vk::Format::eD32Sfloat)
                                                .optimalTilingFeatures;
                const auto required = vk::FormatFeatureFlagBits::eDepthStencilAttachment | vk::FormatFeatureFlagBits::eSampledImage | vk::FormatFeatureFlagBits::eSampledImageFilterLinear;
                if ((shadowFeatures & required) != required)
                {
                    throw std::runtime_error("D32 filtered shadow maps unsupported");
                }
                for (auto &frame : m_frames)
                {
                    frame.shadow = m_resources->image(m_vkDevice, {4096, 4096}, vk::Format::eD32Sfloat,
                                                      vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eSampled, vk::ImageAspectFlagBits::eDepth);
                    frame.uniform = m_resources->buffer(sizeof(SceneUniform), vk::BufferUsageFlagBits::eUniformBuffer, true);
                    const std::array sizes{vk::DescriptorPoolSize{vk::DescriptorType::eUniformBuffer, 1024},
                                           vk::DescriptorPoolSize{vk::DescriptorType::eCombinedImageSampler, 6144},
                                           vk::DescriptorPoolSize{vk::DescriptorType::eStorageBuffer, 1024}};
                    frame.descriptors = m_vkDevice.createDescriptorPoolUnique(vk::DescriptorPoolCreateInfo{}.setMaxSets(1024).setPoolSizes(sizes));
                }
                auto command = beginUpload();
                const std::array<uint8_t, 4> white{255, 255, 255, 255};
                m_textures.push_back(m_resources->uploadTexture(m_vkDevice, command, 1, 1, white, false, m_uploadStaging));
                endUpload(command);
            }
            void prepareFrame(Frame &frame)
            {
                if (m_packets.size() > 1024)
                {
                    throw std::runtime_error("Vulkan frame exceeds 1024 draws");
                }
                const auto maxMatrices = vk::PhysicalDevice{m_device.physical_device.physical_device}
                                             .getProperties()
                                             .limits.maxStorageBufferRange /
                                         sizeof(glm::mat4);
                // Input projections retain OpenGL clip space for the shared CPU frustum.
                // Convert only the GPU projection: [-w,w] -> [0,w], Y down.
                glm::mat4 clip{1.0F};
                clip[1][1] = -1;
                clip[2][2] = 0.5F;
                clip[3][2] = 0.5F;
                const SceneUniform uniform{clip * m_environment.projection * m_environment.view,
                                           glm::vec4{m_environment.cameraPosition, 1}, glm::vec4{m_environment.sunDirection, 0},
                                           glm::vec4{m_environment.sunColor, 0}, glm::vec4{m_environment.ambient, 0}, clip * m_light,
                                           glm::vec4{m_hasShadow ? 1.0F : 0.0F, 1.0F / 4096.0F, 0, 0},
                                           glm::inverse(clip * m_environment.projection * m_environment.view)};
                m_resources->write(frame.uniform, std::as_bytes(std::span{&uniform, 1}));
                std::vector<glm::mat4> instances{glm::mat4{1}};
                for (auto &packet : m_packets)
                {
                    if (packet.pass == Packet::Pass::Sky)
                    {
                        continue;
                    }
                    if (!packet.mesh || packet.mesh.value > m_meshes.size() || !m_meshes[packet.mesh.value - 1].vertices.buffer)
                    {
                        throw std::runtime_error("Invalid Vulkan mesh handle");
                    }
                    if (packet.instances.size() > maxMatrices || packet.bones.size() > maxMatrices || instances.size() > maxMatrices - packet.instances.size() || instances.size() + packet.instances.size() > maxMatrices - packet.bones.size())
                    {
                        throw std::runtime_error("Vulkan draw matrix storage limit exceeded");
                    }
                    packet.firstInstance = static_cast<uint32_t>(instances.size());
                    instances.insert(instances.end(), packet.instances.begin(), packet.instances.end());
                    packet.constants.boneOffset = static_cast<uint32_t>(instances.size());
                    instances.insert(instances.end(), packet.bones.begin(), packet.bones.end());
                }
                const auto bytes = std::as_bytes(std::span{instances});
                if (bytes.size() > vk::PhysicalDevice{m_device.physical_device.physical_device}.getProperties().limits.maxStorageBufferRange)
                {
                    throw std::runtime_error("Vulkan instance storage limit exceeded");
                }
                if (frame.storage.size < bytes.size())
                {
                    frame.storage = m_resources->buffer(bytes.size(), vk::BufferUsageFlagBits::eStorageBuffer, true);
                }
                m_resources->write(frame.storage, bytes);
                m_vkDevice.resetDescriptorPool(*frame.descriptors);
                for (auto &packet : m_packets)
                {
                    packet.descriptor = m_vkDevice.allocateDescriptorSets(vk::DescriptorSetAllocateInfo{}
                                                                              .setDescriptorPool(*frame.descriptors)
                                                                              .setSetLayouts(*m_descriptorLayout))
                                            .front();
                    const auto ubo = vk::DescriptorBufferInfo{frame.uniform.buffer, 0, sizeof(SceneUniform)};
                    const auto ssbo = vk::DescriptorBufferInfo{frame.storage.buffer, 0, bytes.size()};
                    std::array<vk::DescriptorImageInfo, 5> images;
                    for (size_t i = 0; i < images.size(); ++i)
                    {
                        const auto handle = packet.textures[i].value;
                        if (handle > m_textures.size() || (handle && !m_textures[handle - 1].view) || ((packet.constants.terrain || (packet.constants.skinned && i < 3)) && !handle))
                        {
                            throw std::runtime_error("Invalid Vulkan texture handle");
                        }
                        images[i] = vk::DescriptorImageInfo{*m_sampler, *m_textures[handle ? handle - 1 : 0].view, vk::ImageLayout::eShaderReadOnlyOptimal};
                    }
                    const vk::DescriptorImageInfo shadowImage{*m_shadowSampler, *frame.shadow.view, vk::ImageLayout::eDepthReadOnlyOptimal};
                    const std::array writes{
                        vk::WriteDescriptorSet{}.setDstSet(packet.descriptor).setDstBinding(0).setDescriptorType(vk::DescriptorType::eUniformBuffer).setBufferInfo(ubo),
                        vk::WriteDescriptorSet{}.setDstSet(packet.descriptor).setDstBinding(1).setDescriptorType(vk::DescriptorType::eCombinedImageSampler).setImageInfo(images),
                        vk::WriteDescriptorSet{}.setDstSet(packet.descriptor).setDstBinding(2).setDescriptorType(vk::DescriptorType::eCombinedImageSampler).setImageInfo(shadowImage),
                        vk::WriteDescriptorSet{}.setDstSet(packet.descriptor).setDstBinding(3).setDescriptorType(vk::DescriptorType::eStorageBuffer).setBufferInfo(ssbo)};
                    m_vkDevice.updateDescriptorSets(writes, {});
                }
            }

            void saveValidationCapture()
            {
                const auto extent = m_swapchain->bootstrap.extent;
                std::vector<uint8_t> pixels(static_cast<size_t>(m_captureBuffer.size));
                void *mapped = nullptr;
                if (vmaMapMemory(m_captureBuffer.allocator, m_captureBuffer.allocation, &mapped) != VK_SUCCESS)
                {
                    throw std::runtime_error("Validation capture map failed");
                }
                const auto invalidated = vmaInvalidateAllocation(m_captureBuffer.allocator, m_captureBuffer.allocation, 0, VK_WHOLE_SIZE);
                if (invalidated == VK_SUCCESS)
                {
                    std::memcpy(pixels.data(), mapped, pixels.size());
                }
                vmaUnmapMemory(m_captureBuffer.allocator, m_captureBuffer.allocation);
                if (invalidated != VK_SUCCESS)
                {
                    throw std::runtime_error("Validation capture invalidate failed");
                }
                if (m_swapchain->bootstrap.image_format == VK_FORMAT_B8G8R8A8_UNORM)
                {
                    for (size_t i = 0; i < pixels.size(); i += 4)
                    {
                        std::swap(pixels[i], pixels[i + 2]);
                    }
                }
                const auto path = m_capturePath.empty() ? std::string{"artifacts/vulkan-stage5/static-vulkan.png"} : m_capturePath;
                const auto parent = std::filesystem::path{path}.parent_path();
                if (!parent.empty())
                {
                    std::filesystem::create_directories(parent);
                }
                if (!stbi_write_png(path.c_str(), static_cast<int>(extent.width),
                                    static_cast<int>(extent.height), 4, pixels.data(), static_cast<int>(extent.width) * 4))
                {
                    throw std::runtime_error("Validation capture PNG failed");
                }
                Log::info("Validation capture saved: {}", path);
                m_capturePath.clear();
            }

            void recreate()
            {
                const auto [width, height] = m_window.framebufferSize();
                if (width <= 0 || height <= 0)
                {
                    return;
                }
                waitIdle();
                auto next = std::make_unique<Swapchain>();
                vkb::SwapchainBuilder builder{m_device};
                // Match the reference GL framebuffer: shader output is stored without sRGB encoding.
                builder.set_desired_format({VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR});
                builder.add_image_usage_flags(VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
                builder.set_desired_extent(static_cast<uint32_t>(width), static_cast<uint32_t>(height))
                    .set_desired_present_mode(VK_PRESENT_MODE_FIFO_KHR)
                    .set_desired_min_image_count(3);
                if (m_swapchain)
                {
                    builder.set_old_swapchain(m_swapchain->bootstrap);
                }
                next->bootstrap = checked(builder.build(), "Vulkan swapchain");
                const auto images = checked(next->bootstrap.get_images(), "Vulkan swapchain images");
                const vk::Format format{next->bootstrap.image_format};
                if (format != vk::Format::eB8G8R8A8Unorm && format != vk::Format::eR8G8B8A8Unorm)
                {
                    throw std::runtime_error("Reference GL color parity requires an UNORM swapchain");
                }
                if (m_uiInitialized && next->bootstrap.image_format != m_uiFormat)
                {
                    throw std::runtime_error("Swapchain format changed while ImGui is active");
                }
                const auto properties = vk::PhysicalDevice{m_device.physical_device.physical_device}.getFormatProperties(format);
                if (!(properties.optimalTilingFeatures & vk::FormatFeatureFlagBits::eColorAttachment))
                {
                    throw std::runtime_error("Swapchain format does not support color attachments");
                }
                for (const auto image : images)
                {
                    next->images.emplace_back(image);
                    next->views.push_back(m_vkDevice.createImageViewUnique(vk::ImageViewCreateInfo{}
                                                                               .setImage(image)
                                                                               .setViewType(vk::ImageViewType::e2D)
                                                                               .setFormat(format)
                                                                               .setSubresourceRange(vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1})));
                    next->rendered.push_back(m_vkDevice.createSemaphoreUnique({}));
                    next->presented.push_back(m_vkDevice.createFenceUnique({}));
                    name(next->images.back(), "smoke swapchain image");
                    name(*next->views.back(), "smoke swapchain color view");
                    name(*next->rendered.back(), "smoke image render finished");
                    name(*next->presented.back(), "smoke image presentation complete");
                }
                const auto depthProperties = vk::PhysicalDevice{m_device.physical_device.physical_device}
                                                 .getFormatProperties(vk::Format::eD32Sfloat);
                if (!(depthProperties.optimalTilingFeatures & vk::FormatFeatureFlagBits::eDepthStencilAttachment))
                {
                    throw std::runtime_error("D32 depth attachment unsupported");
                }
                for (auto &depth : next->depth)
                {
                    depth = m_resources->image(m_vkDevice, vk::Extent2D{next->bootstrap.extent},
                                               vk::Format::eD32Sfloat, vk::ImageUsageFlagBits::eDepthStencilAttachment,
                                               vk::ImageAspectFlagBits::eDepth);
                }
                next->pendingPresent.resize(images.size(), false);
                const auto push = vk::PushConstantRange{vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0, sizeof(DrawConstants)};
                next->layout = m_vkDevice.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo{}.setSetLayouts(*m_descriptorLayout).setPushConstantRanges(push));
                const auto vertex = shader("static.vert.spv");
                const auto fragment = shader("static.frag.spv");
                const std::array stages{
                    vk::PipelineShaderStageCreateInfo{}.setStage(vk::ShaderStageFlagBits::eVertex).setModule(*vertex).setPName("main"),
                    vk::PipelineShaderStageCreateInfo{}.setStage(vk::ShaderStageFlagBits::eFragment).setModule(*fragment).setPName("main")};
                const auto binding = vk::VertexInputBindingDescription{0, sizeof(Vertex), vk::VertexInputRate::eVertex};
                const std::array attributes{
                    vk::VertexInputAttributeDescription{0, 0, vk::Format::eR32G32B32Sfloat, offsetof(Vertex, position)},
                    vk::VertexInputAttributeDescription{1, 0, vk::Format::eR32G32Sfloat, offsetof(Vertex, uv)},
                    vk::VertexInputAttributeDescription{2, 0, vk::Format::eR32G32B32Sfloat, offsetof(Vertex, normal)},
                    vk::VertexInputAttributeDescription{3, 0, vk::Format::eR32G32B32Sfloat, offsetof(Vertex, tangent)},
                    vk::VertexInputAttributeDescription{4, 0, vk::Format::eR32G32B32A32Sint, offsetof(Vertex, boneIds)},
                    vk::VertexInputAttributeDescription{5, 0, vk::Format::eR32G32B32A32Sfloat, offsetof(Vertex, boneWeights)}};
                auto vertexInput = vk::PipelineVertexInputStateCreateInfo{}
                                       .setVertexBindingDescriptions(binding)
                                       .setVertexAttributeDescriptions(attributes);
                auto assembly = vk::PipelineInputAssemblyStateCreateInfo{}.setTopology(vk::PrimitiveTopology::eTriangleList);
                const auto viewport = vk::PipelineViewportStateCreateInfo{}.setViewportCount(1).setScissorCount(1);
                auto raster = vk::PipelineRasterizationStateCreateInfo{}.setPolygonMode(vk::PolygonMode::eFill).setCullMode(vk::CullModeFlagBits::eBack).setFrontFace(vk::FrontFace::eCounterClockwise).setLineWidth(1.0f);
                const auto samples = vk::PipelineMultisampleStateCreateInfo{}.setRasterizationSamples(vk::SampleCountFlagBits::e1);
                auto attachment = vk::PipelineColorBlendAttachmentState{}.setColorWriteMask(
                    vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                    vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA);
                auto blend = vk::PipelineColorBlendStateCreateInfo{}.setAttachments(attachment);
                const std::array dynamicStates{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
                const auto dynamic = vk::PipelineDynamicStateCreateInfo{}.setDynamicStates(dynamicStates);
                auto rendering = vk::PipelineRenderingCreateInfo{}.setColorAttachmentFormats(format).setDepthAttachmentFormat(vk::Format::eD32Sfloat).setStencilAttachmentFormat(vk::Format::eUndefined);
                auto depthState = vk::PipelineDepthStencilStateCreateInfo{}.setDepthTestEnable(true).setDepthWriteEnable(true).setDepthCompareOp(vk::CompareOp::eLess);
                auto pipeline = vk::GraphicsPipelineCreateInfo{}.setPNext(&rendering).setStages(stages).setPVertexInputState(&vertexInput).setPInputAssemblyState(&assembly).setPViewportState(&viewport).setPRasterizationState(&raster).setPMultisampleState(&samples).setPColorBlendState(&blend).setPDynamicState(&dynamic).setPDepthStencilState(&depthState).setLayout(*next->layout);
                next->pipeline = m_vkDevice.createGraphicsPipelineUnique(nullptr, pipeline).value;
                // All pipelines share the descriptor/push-constant contract.
                const auto shadowVertex = shader("shadow.vert.spv");
                const auto shadowStage = vk::PipelineShaderStageCreateInfo{}.setStage(vk::ShaderStageFlagBits::eVertex).setModule(*shadowVertex).setPName("main");
                raster.setCullMode(vk::CullModeFlagBits::eNone)
                    .setDepthBiasEnable(true)
                    .setDepthBiasSlopeFactor(1.75F)
                    .setDepthBiasConstantFactor(1.0F);
                rendering.setDepthAttachmentFormat(vk::Format::eD32Sfloat).setStencilAttachmentFormat(vk::Format::eUndefined);
                rendering.setColorAttachmentCount(0).setPColorAttachmentFormats(nullptr);
                blend.setAttachmentCount(0).setPAttachments(nullptr);
                pipeline.setStages(shadowStage);
                next->shadowPipeline = m_vkDevice.createGraphicsPipelineUnique(nullptr, pipeline).value;
                rendering.setColorAttachmentFormats(format);
                rendering.setDepthAttachmentFormat(vk::Format::eD32Sfloat).setStencilAttachmentFormat(vk::Format::eUndefined);
                raster.setCullMode(vk::CullModeFlagBits::eBack).setDepthBiasEnable(false);
                const auto overlayVertex = shader("overlay.vert.spv"), overlayFragment = shader("overlay.frag.spv");
                const std::array overlayStages{
                    vk::PipelineShaderStageCreateInfo{}.setStage(vk::ShaderStageFlagBits::eVertex).setModule(*overlayVertex).setPName("main"),
                    vk::PipelineShaderStageCreateInfo{}.setStage(vk::ShaderStageFlagBits::eFragment).setModule(*overlayFragment).setPName("main")};
                pipeline.setStages(overlayStages);
                // Overlay shaders consume only position; avoid unused-attribute validation warnings.
                vertexInput.setVertexAttributeDescriptions(attributes.front());
                // Keep the composed scene opaque when sampled by ImGui.
                attachment.setBlendEnable(true).setSrcColorBlendFactor(vk::BlendFactor::eSrcAlpha).setDstColorBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha).setColorBlendOp(vk::BlendOp::eAdd).setSrcAlphaBlendFactor(vk::BlendFactor::eOne).setDstAlphaBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha).setAlphaBlendOp(vk::BlendOp::eAdd);
                blend.setAttachments(attachment);
                depthState.setDepthTestEnable(false).setDepthWriteEnable(false);
                next->colliderPipeline = m_vkDevice.createGraphicsPipelineUnique(nullptr, pipeline).value;
                depthState.setDepthTestEnable(true);
                if (m_nonSolid)
                {
                    raster.setPolygonMode(vk::PolygonMode::eLine);
                }
                else
                {
                    assembly.setTopology(vk::PrimitiveTopology::eLineList);
                    raster.setCullMode(vk::CullModeFlagBits::eNone)
                        .setDepthBiasEnable(true)
                        .setDepthBiasSlopeFactor(1.75F)
                        .setDepthBiasConstantFactor(1.0F);
                }
                next->wirePipeline = m_vkDevice.createGraphicsPipelineUnique(nullptr, pipeline).value;
                raster.setPolygonMode(vk::PolygonMode::eFill).setCullMode(vk::CullModeFlagBits::eBack).setDepthBiasEnable(false);
                assembly.setTopology(vk::PrimitiveTopology::eTriangleList);
                const std::array editorAttributes{attributes[0]};
                vertexInput.setVertexAttributeDescriptions(editorAttributes);
                const auto editorVertex = shader("editor.vert.spv"), pickFragment = shader("editor_pick.frag.spv"), outlineFragment = shader("editor_outline.frag.spv");
                std::array editorStages{
                    vk::PipelineShaderStageCreateInfo{}.setStage(vk::ShaderStageFlagBits::eVertex).setModule(*editorVertex).setPName("main"),
                    vk::PipelineShaderStageCreateInfo{}.setStage(vk::ShaderStageFlagBits::eFragment).setModule(*pickFragment).setPName("main")};
                pipeline.setStages(editorStages);
                attachment.setBlendEnable(false);
                blend.setAttachments(attachment);
                depthState.setDepthTestEnable(true).setDepthWriteEnable(true);
                const std::array pickFormat{vk::Format::eR32Uint, vk::Format::eR32G32B32A32Sfloat};
                const std::array pickBlend{attachment, attachment};
                blend.setAttachments(pickBlend);
                rendering.setColorAttachmentFormats(pickFormat).setDepthAttachmentFormat(vk::Format::eD32Sfloat).setStencilAttachmentFormat(vk::Format::eUndefined);
                next->pickPipeline = m_vkDevice.createGraphicsPipelineUnique(nullptr, pipeline).value;
                rendering.setColorAttachmentFormats(format).setDepthAttachmentFormat(vk::Format::eD32Sfloat).setStencilAttachmentFormat(vk::Format::eUndefined);
                const auto outlineRange = vk::PushConstantRange{vk::ShaderStageFlagBits::eFragment, 0, sizeof(int32_t)};
                next->compositeLayout = m_vkDevice.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo{}.setSetLayouts(*m_maskLayout).setPushConstantRanges(outlineRange));
                const auto compositeVertex = shader("editor_composite.vert.spv");
                editorStages[0].setModule(*compositeVertex);
                editorStages[1].setModule(*outlineFragment);
                pipeline.setStages(editorStages).setLayout(*next->compositeLayout);
                vertexInput.setVertexBindingDescriptionCount(0).setVertexAttributeDescriptionCount(0);
                raster.setCullMode(vk::CullModeFlagBits::eNone);
                depthState.setDepthTestEnable(true).setDepthWriteEnable(false).setDepthCompareOp(vk::CompareOp::eLessOrEqual);
                attachment.setBlendEnable(true).setSrcColorBlendFactor(vk::BlendFactor::eSrcAlpha).setDstColorBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha).setColorBlendOp(vk::BlendOp::eAdd).setSrcAlphaBlendFactor(vk::BlendFactor::eOne).setDstAlphaBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha).setAlphaBlendOp(vk::BlendOp::eAdd);
                blend.setAttachments(attachment);
                next->outlinePipeline = m_vkDevice.createGraphicsPipelineUnique(nullptr, pipeline).value;
                pipeline.setLayout(*next->layout);
                rendering.setDepthAttachmentFormat(vk::Format::eD32Sfloat).setStencilAttachmentFormat(vk::Format::eUndefined);
                const auto skyVertex = shader("sky.vert.spv"), skyFragment = shader("sky.frag.spv");
                const std::array skyStages{
                    vk::PipelineShaderStageCreateInfo{}.setStage(vk::ShaderStageFlagBits::eVertex).setModule(*skyVertex).setPName("main"),
                    vk::PipelineShaderStageCreateInfo{}.setStage(vk::ShaderStageFlagBits::eFragment).setModule(*skyFragment).setPName("main")};
                pipeline.setStages(skyStages);
                vertexInput.setVertexBindingDescriptionCount(0).setVertexAttributeDescriptionCount(0);
                assembly.setTopology(vk::PrimitiveTopology::eTriangleList);
                raster.setPolygonMode(vk::PolygonMode::eFill).setCullMode(vk::CullModeFlagBits::eNone);
                depthState.setDepthTestEnable(false);
                attachment.setBlendEnable(false);
                blend.setAttachments(attachment);
                next->skyPipeline = m_vkDevice.createGraphicsPipelineUnique(nullptr, pipeline).value;
                name(*next->pipeline, "static scene pipeline");
                name(*next->layout, "static scene pipeline layout");
                m_swapchain = std::move(next);
                m_width = width;
                m_height = height;
                m_dirty = false;
                ++recreations;
                Log::info("Vulkan swapchain: {}x{}, {} images, {}", m_swapchain->bootstrap.extent.width,
                          m_swapchain->bootstrap.extent.height, images.size(), vk::to_string(format));
            }

            void recordPacket(vk::CommandBuffer command, const Packet &packet)
            {
                command.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, *m_swapchain->layout, 0, packet.descriptor, {});
                if (packet.pass == Packet::Pass::Sky)
                {
                    command.draw(3, 1, 0, 0);
                    return;
                }
                const auto &mesh = packet.pass == Packet::Pass::Wire && !m_nonSolid
                                       ? m_lines[packet.mesh.value - 1]
                                       : m_meshes[packet.mesh.value - 1];
                const vk::DeviceSize offset = 0;
                command.bindVertexBuffers(0, mesh.vertices.buffer, offset);
                command.bindIndexBuffer(mesh.indices.buffer, 0, vk::IndexType::eUint32);
                command.pushConstants(*m_swapchain->layout, vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
                                      0, sizeof(DrawConstants), &packet.constants);
                command.drawIndexed(mesh.indexCount, packet.constants.instanced ? static_cast<uint32_t>(packet.instances.size()) : 1,
                                    0, 0, packet.constants.instanced ? packet.firstInstance : 0);
            }

            void record(vk::CommandBuffer command, uint32_t image)
            {
                const vk::Extent2D extent{m_swapchain->bootstrap.extent};
                command.begin(vk::CommandBufferBeginInfo{}.setFlags(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
                // A separate shadow image per frame is reused only after its completion fence.
                auto shadowBarrier = vk::ImageMemoryBarrier2{}.setImage(m_frames[m_frame].shadow.image).setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED).setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED).setSubresourceRange(vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eDepth, 0, 1, 0, 1}).setOldLayout(vk::ImageLayout::eUndefined).setNewLayout(vk::ImageLayout::eDepthAttachmentOptimal).setSrcStageMask(vk::PipelineStageFlagBits2::eFragmentShader).setSrcAccessMask(vk::AccessFlagBits2::eShaderSampledRead).setDstStageMask(vk::PipelineStageFlagBits2::eEarlyFragmentTests | vk::PipelineStageFlagBits2::eLateFragmentTests).setDstAccessMask(vk::AccessFlagBits2::eDepthStencilAttachmentWrite);
                command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(shadowBarrier));
                const auto shadowDepth = vk::RenderingAttachmentInfo{}.setImageView(*m_frames[m_frame].shadow.view).setImageLayout(vk::ImageLayout::eDepthAttachmentOptimal).setLoadOp(vk::AttachmentLoadOp::eClear).setStoreOp(vk::AttachmentStoreOp::eStore).setClearValue(vk::ClearValue{vk::ClearDepthStencilValue{1, 0}});
                command.beginRendering(vk::RenderingInfo{}.setRenderArea(vk::Rect2D{{0, 0}, {4096, 4096}}).setLayerCount(1).setPDepthAttachment(&shadowDepth));
                command.setViewport(0, vk::Viewport{0, 0, 4096, 4096, 0, 1});
                command.setScissor(0, vk::Rect2D{{0, 0}, {4096, 4096}});
                command.bindPipeline(vk::PipelineBindPoint::eGraphics, *m_swapchain->shadowPipeline);
                for (const auto &packet : m_packets)
                {
                    if (packet.pass == Packet::Pass::Shadow)
                    {
                        recordPacket(command, packet);
                    }
                }
                command.endRendering();
                shadowBarrier.setOldLayout(vk::ImageLayout::eDepthAttachmentOptimal).setNewLayout(vk::ImageLayout::eDepthReadOnlyOptimal).setSrcStageMask(vk::PipelineStageFlagBits2::eEarlyFragmentTests | vk::PipelineStageFlagBits2::eLateFragmentTests).setSrcAccessMask(vk::AccessFlagBits2::eDepthStencilAttachmentWrite).setDstStageMask(vk::PipelineStageFlagBits2::eFragmentShader).setDstAccessMask(vk::AccessFlagBits2::eShaderSampledRead);
                command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(shadowBarrier));
                auto barrier = vk::ImageMemoryBarrier2{}.setImage(m_swapchain->images[image]).setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED).setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED).setSubresourceRange(vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}).setOldLayout(vk::ImageLayout::eUndefined).setNewLayout(vk::ImageLayout::eColorAttachmentOptimal).setSrcStageMask(vk::PipelineStageFlagBits2::eColorAttachmentOutput).setDstStageMask(vk::PipelineStageFlagBits2::eColorAttachmentOutput).setDstAccessMask(vk::AccessFlagBits2::eColorAttachmentWrite);
                command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(barrier));
                const auto sceneExtent = m_viewColor.image ? m_viewExtent : extent;
                if (m_viewColor.image)
                {
                    auto targetBarrier = barrier;
                    targetBarrier.setImage(m_viewColor.image).setSrcStageMask(vk::PipelineStageFlagBits2::eFragmentShader).setSrcAccessMask(vk::AccessFlagBits2::eShaderSampledRead);
                    command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(targetBarrier));
                }
                const auto depthBarrier = vk::ImageMemoryBarrier2{}
                                              .setImage(m_viewColor.image ? m_viewDepth.image : m_swapchain->depth[m_frame].image)
                                              .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                                              .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                                              .setSubresourceRange(vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eDepth, 0, 1, 0, 1})
                                              .setOldLayout(vk::ImageLayout::eUndefined)
                                              .setNewLayout(vk::ImageLayout::eDepthAttachmentOptimal)
                                              .setSrcStageMask(vk::PipelineStageFlagBits2::eEarlyFragmentTests | vk::PipelineStageFlagBits2::eLateFragmentTests)
                                              .setSrcAccessMask(vk::AccessFlagBits2::eDepthStencilAttachmentWrite)
                                              .setDstStageMask(vk::PipelineStageFlagBits2::eEarlyFragmentTests | vk::PipelineStageFlagBits2::eLateFragmentTests)
                                              .setDstAccessMask(vk::AccessFlagBits2::eDepthStencilAttachmentRead | vk::AccessFlagBits2::eDepthStencilAttachmentWrite);
                command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(depthBarrier));
                const auto depth = vk::RenderingAttachmentInfo{}.setImageView(m_viewColor.image ? *m_viewDepth.view : *m_swapchain->depth[m_frame].view).setImageLayout(vk::ImageLayout::eDepthAttachmentOptimal).setLoadOp(vk::AttachmentLoadOp::eClear).setStoreOp(vk::AttachmentStoreOp::eStore).setClearValue(vk::ClearValue{vk::ClearDepthStencilValue{1.0f, 0}});
                const auto color = vk::RenderingAttachmentInfo{}.setImageView(m_viewColor.image ? *m_viewColor.view : *m_swapchain->views[image]).setImageLayout(vk::ImageLayout::eColorAttachmentOptimal).setLoadOp(vk::AttachmentLoadOp::eClear).setStoreOp(vk::AttachmentStoreOp::eStore).setClearValue(vk::ClearValue{vk::ClearColorValue{std::array{0.18f, 0.30f, 0.48f, 1.0f}}});
                command.beginRendering(vk::RenderingInfo{}.setRenderArea(vk::Rect2D{{0, 0}, sceneExtent}).setLayerCount(1).setColorAttachments(color).setPDepthAttachment(&depth));
                command.bindPipeline(vk::PipelineBindPoint::eGraphics, *m_swapchain->pipeline);
                command.setViewport(0, vk::Viewport{0, 0, static_cast<float>(sceneExtent.width), static_cast<float>(sceneExtent.height), 0, 1});
                command.setScissor(0, vk::Rect2D{{0, 0}, sceneExtent});
                for (const auto &packet : m_packets)
                {
                    if (packet.pass == Packet::Pass::Shadow)
                    {
                        continue;
                    }
                    vk::Pipeline selected = *m_swapchain->pipeline;
                    if (packet.pass == Packet::Pass::Sky)
                    {
                        selected = *m_swapchain->skyPipeline;
                    }
                    if (packet.pass == Packet::Pass::Collider)
                    {
                        selected = *m_swapchain->colliderPipeline;
                    }
                    if (packet.pass == Packet::Pass::Wire)
                    {
                        selected = *m_swapchain->wirePipeline;
                    }
                    command.bindPipeline(vk::PipelineBindPoint::eGraphics, selected);
                    recordPacket(command, packet);
                }
                if (m_selectionRequested)
                {
                    command.endRendering();
                    auto pickBarrier = barrier;
                    pickBarrier.setImage(m_pickColor.image).setOldLayout(vk::ImageLayout::eUndefined).setSrcStageMask(vk::PipelineStageFlagBits2::eTransfer | vk::PipelineStageFlagBits2::eColorAttachmentOutput).setSrcAccessMask(vk::AccessFlagBits2::eTransferRead | vk::AccessFlagBits2::eColorAttachmentWrite);
                    command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(pickBarrier));
                    auto maskBarrier = pickBarrier;
                    maskBarrier.setImage(m_maskColor.image).setSrcStageMask(vk::PipelineStageFlagBits2::eFragmentShader | vk::PipelineStageFlagBits2::eColorAttachmentOutput).setSrcAccessMask(vk::AccessFlagBits2::eShaderSampledRead | vk::AccessFlagBits2::eColorAttachmentWrite);
                    command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(maskBarrier));
                    auto pickDepthBarrier = depthBarrier;
                    pickDepthBarrier.setImage(m_pickDepth.image).setSubresourceRange(vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eDepth, 0, 1, 0, 1}).setNewLayout(vk::ImageLayout::eDepthAttachmentOptimal);
                    command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(pickDepthBarrier));
                    auto pickColor = color;
                    pickColor.setImageView(*m_pickColor.view).setClearValue(vk::ClearValue{vk::ClearColorValue{std::array<uint32_t, 4>{0, 0, 0, 0}}});
                    auto pickDepth = depth;
                    pickDepth.setImageView(*m_pickDepth.view).setImageLayout(vk::ImageLayout::eDepthAttachmentOptimal);
                    auto maskColor = color;
                    maskColor.setImageView(*m_maskColor.view).setClearValue(vk::ClearValue{vk::ClearColorValue{std::array<float, 4>{0, 0, 0, 0}}});
                    const std::array pickAttachments{pickColor, maskColor};
                    command.beginRendering(vk::RenderingInfo{}.setRenderArea(vk::Rect2D{{0, 0}, sceneExtent}).setLayerCount(1).setColorAttachments(pickAttachments).setPDepthAttachment(&pickDepth));
                    command.bindPipeline(vk::PipelineBindPoint::eGraphics, *m_swapchain->pickPipeline);
                    for (const auto &item : m_selection)
                    {
                        if (!item.mesh || item.mesh.value > m_meshes.size() || !m_meshes[item.mesh.value - 1].indexCount)
                        {
                            continue;
                        }
                        Packet packet;
                        packet.mesh = item.mesh;
                        packet.constants.model = item.model;
                        packet.constants.terrain = item.objectId;
                        packet.constants.instanced = item.selected ? 1U : 0U;
                        packet.constants.skinned = item.hovered ? 1U : 0U;
                        packet.descriptor = m_packets.empty() ? vk::DescriptorSet{} : m_packets.front().descriptor;
                        if (packet.descriptor)
                        {
                            const auto &mesh = m_meshes[item.mesh.value - 1];
                            const vk::DeviceSize offset = 0;
                            command.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, *m_swapchain->layout, 0, packet.descriptor, {});
                            command.bindVertexBuffers(0, mesh.vertices.buffer, offset);
                            command.bindIndexBuffer(mesh.indices.buffer, 0, vk::IndexType::eUint32);
                            command.pushConstants(*m_swapchain->layout, vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0, sizeof(DrawConstants), &packet.constants);
                            command.drawIndexed(mesh.indexCount, 1, 0, 0, 0);
                        }
                    }
                    command.endRendering();
                    pickBarrier.setOldLayout(vk::ImageLayout::eColorAttachmentOptimal).setNewLayout(vk::ImageLayout::eTransferSrcOptimal).setSrcStageMask(vk::PipelineStageFlagBits2::eColorAttachmentOutput).setSrcAccessMask(vk::AccessFlagBits2::eColorAttachmentWrite).setDstStageMask(vk::PipelineStageFlagBits2::eTransfer).setDstAccessMask(vk::AccessFlagBits2::eTransferRead);
                    command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(pickBarrier));
                    maskBarrier.setOldLayout(vk::ImageLayout::eColorAttachmentOptimal).setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal).setSrcStageMask(vk::PipelineStageFlagBits2::eColorAttachmentOutput).setSrcAccessMask(vk::AccessFlagBits2::eColorAttachmentWrite).setDstStageMask(vk::PipelineStageFlagBits2::eFragmentShader).setDstAccessMask(vk::AccessFlagBits2::eShaderSampledRead);
                    command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(maskBarrier));
                    const bool highlighted = std::any_of(m_selection.begin(), m_selection.end(), [](const SelectionDraw &item)
                                                         { return item.selected || item.hovered; });
                    if (highlighted)
                    {
                        auto compositeBarrier = barrier;
                        compositeBarrier.setImage(m_viewColor.image).setOldLayout(vk::ImageLayout::eColorAttachmentOptimal).setSrcStageMask(vk::PipelineStageFlagBits2::eColorAttachmentOutput).setSrcAccessMask(vk::AccessFlagBits2::eColorAttachmentWrite).setDstAccessMask(vk::AccessFlagBits2::eColorAttachmentRead | vk::AccessFlagBits2::eColorAttachmentWrite);
                        command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(compositeBarrier));
                        auto compositeDepthBarrier = depthBarrier;
                        compositeDepthBarrier.setOldLayout(vk::ImageLayout::eDepthAttachmentOptimal);
                        command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(compositeDepthBarrier));
                        auto compositeDepth = depth;
                        compositeDepth.setLoadOp(vk::AttachmentLoadOp::eLoad);
                        auto compositeColor = color;
                        compositeColor.setLoadOp(vk::AttachmentLoadOp::eLoad);
                        command.beginRendering(vk::RenderingInfo{}.setRenderArea(vk::Rect2D{{0, 0}, sceneExtent}).setLayerCount(1).setColorAttachments(compositeColor).setPDepthAttachment(&compositeDepth));
                        command.bindPipeline(vk::PipelineBindPoint::eGraphics, *m_swapchain->outlinePipeline);
                        command.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, *m_swapchain->compositeLayout, 0, m_maskSet, {});
                        // Composite hover and selection separately; selection has final priority.
                        for (const int32_t channel : {1, 0})
                        {
                            const bool active = std::any_of(m_selection.begin(), m_selection.end(), [channel](const SelectionDraw &item)
                                                            { return channel == 0 ? item.selected : item.hovered && !item.selected; });
                            if (!active)
                            {
                                continue;
                            }
                            command.pushConstants(*m_swapchain->compositeLayout, vk::ShaderStageFlagBits::eFragment, 0, sizeof(channel), &channel);
                            command.draw(3, 1, 0, 0);
                        }
                        command.endRendering();
                    }
                    m_pickReady = true;
                }
                if (m_viewColor.image)
                {
                    if (!m_selectionRequested)
                    {
                        command.endRendering();
                    }
                    auto sampled = barrier;
                    sampled.setImage(m_viewColor.image).setOldLayout(vk::ImageLayout::eColorAttachmentOptimal).setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal).setSrcAccessMask(vk::AccessFlagBits2::eColorAttachmentWrite).setDstStageMask(vk::PipelineStageFlagBits2::eFragmentShader).setDstAccessMask(vk::AccessFlagBits2::eShaderSampledRead);
                    command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(sampled));
                    auto uiDepthBarrier = depthBarrier;
                    uiDepthBarrier.setImage(m_swapchain->depth[m_frame].image);
                    command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(uiDepthBarrier));
                    auto uiDepth = depth;
                    uiDepth.setImageView(*m_swapchain->depth[m_frame].view);
                    auto uiColor = color;
                    uiColor.setImageView(*m_swapchain->views[image]);
                    command.beginRendering(vk::RenderingInfo{}.setRenderArea(vk::Rect2D{{0, 0}, extent}).setLayerCount(1).setColorAttachments(uiColor).setPDepthAttachment(&uiDepth));
                }
                if (m_uiData.Valid)
                {
                    ImGui_ImplVulkan_RenderDrawData(&m_uiData, static_cast<VkCommandBuffer>(command));
                }
                command.endRendering();
                // Readback follows scene and UI rendering, with a fence before host access.
                const bool capture = !m_capturePath.empty() || (m_automated && frames == 10);
                if (capture)
                {
                    m_captureBuffer = m_resources->buffer(static_cast<vk::DeviceSize>(extent.width) * extent.height * 4,
                                                          vk::BufferUsageFlagBits::eTransferDst, true);
                    barrier.setOldLayout(vk::ImageLayout::eColorAttachmentOptimal).setNewLayout(vk::ImageLayout::eTransferSrcOptimal).setSrcStageMask(vk::PipelineStageFlagBits2::eColorAttachmentOutput).setSrcAccessMask(vk::AccessFlagBits2::eColorAttachmentWrite).setDstStageMask(vk::PipelineStageFlagBits2::eTransfer).setDstAccessMask(vk::AccessFlagBits2::eTransferRead);
                    command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(barrier));
                    const auto copy = vk::BufferImageCopy{}.setImageSubresource(vk::ImageSubresourceLayers{vk::ImageAspectFlagBits::eColor, 0, 0, 1}).setImageExtent(vk::Extent3D{extent.width, extent.height, 1});
                    command.copyImageToBuffer(m_swapchain->images[image], vk::ImageLayout::eTransferSrcOptimal, m_captureBuffer.buffer, copy);
                    const auto host = vk::BufferMemoryBarrier2{}.setBuffer(m_captureBuffer.buffer).setSize(VK_WHOLE_SIZE).setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED).setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED).setSrcStageMask(vk::PipelineStageFlagBits2::eTransfer).setSrcAccessMask(vk::AccessFlagBits2::eTransferWrite).setDstStageMask(vk::PipelineStageFlagBits2::eHost).setDstAccessMask(vk::AccessFlagBits2::eHostRead);
                    command.pipelineBarrier2(vk::DependencyInfo{}.setBufferMemoryBarriers(host));
                }
                barrier.setOldLayout(capture ? vk::ImageLayout::eTransferSrcOptimal : vk::ImageLayout::eColorAttachmentOptimal).setNewLayout(vk::ImageLayout::ePresentSrcKHR).setSrcStageMask(capture ? vk::PipelineStageFlagBits2::eTransfer : vk::PipelineStageFlagBits2::eColorAttachmentOutput).setSrcAccessMask(capture ? vk::AccessFlagBits2::eTransferRead : vk::AccessFlagBits2::eColorAttachmentWrite).setDstStageMask(vk::PipelineStageFlagBits2::eNone).setDstAccessMask(vk::AccessFlagBits2::eNone);
                command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(barrier));
                command.end();
            }

            vk::Extent2D m_viewExtent{};
            VulkanImage m_viewColor, m_viewDepth, m_pickColor, m_pickDepth;
            VulkanBuffer m_pickReadback;
            bool m_pickReady = false;
            bool m_selectionRequested = false;
            std::vector<SelectionDraw> m_selection;
            VkDescriptorSet m_viewDescriptor = VK_NULL_HANDLE;
            Window &m_window;
            Validation m_ownedValidation;
            Validation &m_validation;
            std::vector<int> m_meshMaxBone;
            vkb::Instance m_instance;
            VkSurfaceKHR m_surface = VK_NULL_HANDLE;
            vkb::Device m_device;
            vk::Device m_vkDevice;
            vk::Queue m_graphics;
            vk::Queue m_present;
            uint32_t m_graphicsFamily = 0;
            std::string m_capturePath;
            VulkanBuffer m_captureBuffer;
            std::vector<VulkanBuffer> m_uploadStaging;
            std::vector<VulkanMesh> m_meshes;
            std::vector<VulkanMesh> m_lines;
            bool m_nonSolid = false, m_hasShadow = false, m_inShadow = false;
            glm::mat4 m_light{1.0F};
            std::vector<Packet> m_packets;
            Environment m_environment;
            vk::UniqueDescriptorSetLayout m_descriptorLayout, m_maskLayout;
            vk::UniqueDescriptorPool m_maskPool;
            vk::DescriptorSet m_maskSet;
            VulkanImage m_maskColor;
            vk::UniqueSampler m_sampler, m_shadowSampler;
            std::vector<VulkanImage> m_textures;
            std::unique_ptr<VulkanResources> m_resources;
            std::array<Frame, 2> m_frames;
            std::unique_ptr<Swapchain> m_swapchain;
            size_t m_frame = 0;
            int m_width = 0;
            int m_height = 0;
            bool m_dirty = false;
            ImDrawData m_uiData;
            VkFormat m_uiFormat = VK_FORMAT_UNDEFINED;
            bool m_uiInitialized = false;
            bool m_initialized = false;
            std::optional<uint32_t> m_pendingImage;
            bool m_automated = false;
            uint64_t m_waitTimeout = forever;
        };
    } // namespace

    std::unique_ptr<Renderer> createVulkanRenderer(Window &window)
    {
        return std::make_unique<VulkanBackend>(window);
    }

    void initializeVulkanUi(Renderer &renderer) { dynamic_cast<VulkanBackend &>(renderer).initializeUi(); }
    void shutdownVulkanUi(Renderer &renderer) { dynamic_cast<VulkanBackend &>(renderer).shutdownUi(); }
    void beginVulkanUiFrame(Renderer &renderer) { dynamic_cast<VulkanBackend &>(renderer).beginUiFrame(); }
    void renderVulkanUi(Renderer &renderer) { dynamic_cast<VulkanBackend &>(renderer).queueUi(); }

    void requestVulkanValidationCapture(Renderer &renderer, const std::string &path)
    {
        dynamic_cast<VulkanBackend &>(renderer).requestCapture(path);
    }

    bool finishVulkanValidation(Renderer &renderer)
    {
        return dynamic_cast<VulkanBackend &>(renderer).validationPassed();
    }

    bool runVulkanSmoke(Window &window, bool automated)
    {
        Validation validation;
        bool passed = false;
        try
        {
            // Destruction and its validation messages are included in the result.
            VulkanBackend smoke{window, validation};
            smoke.init(automated);
            const auto fixture = uploadStaticSceneFixture(smoke);
            const auto started = std::chrono::steady_clock::now();
            unsigned step = 0;
            unsigned minimized = 0;
            unsigned restored = 0;
            for (; !window.shouldClose(); ++step)
            {
                Window::pollEvents();
                if (window.keyPressed(GLFW_KEY_ESCAPE))
                {
                    window.requestClose();
                }
                if (automated)
                {
                    if (std::chrono::steady_clock::now() - started > std::chrono::seconds{30})
                    {
                        throw std::runtime_error("Vulkan automated smoke timed out");
                    }
                    if (step == 20 || step == 100)
                    {
                        glfwSetWindowSize(window.handle(), 800, 600);
                    }
                    if (step == 40 || step == 120)
                    {
                        glfwSetWindowSize(window.handle(), 1100, 620);
                    }
                    if (step == 60 || step == 140)
                    {
                        glfwIconifyWindow(window.handle());
                    }
                    if (step == 70 || step == 150)
                    {
                        glfwRestoreWindow(window.handle());
                    }
                    Window::pollEvents();
                    if (glfwGetWindowAttrib(window.handle(), GLFW_ICONIFIED))
                    {
                        ++minimized;
                    }
                    if ((step == 80 || step == 160) && !glfwGetWindowAttrib(window.handle(), GLFW_ICONIFIED))
                    {
                        ++restored;
                    }
                }
                const auto [width, height] = window.framebufferSize();
                smoke.beginFrame(staticSceneEnvironment(static_cast<float>(width) / static_cast<float>(std::max(height, 1))));
                drawStaticSceneFixture(smoke, fixture);
                const bool drew = smoke.draw();
                if (!drew)
                {
                    glfwWaitEventsTimeout(0.02);
                }
                if (automated && step >= 200 && smoke.frames >= 120)
                {
                    smoke.waitIdle();
                    passed = smoke.recreations >= 5 && smoke.suspended > 0 && minimized > 0 && restored == 2 && smoke.retired == 2;
                    Log::info("Vulkan retired resource buffers: {}", smoke.retired);
                    Log::info("Vulkan smoke: {} frames, {} swapchains, {} suspended, {} minimized, {} restores",
                              smoke.frames, smoke.recreations, smoke.suspended, minimized, restored);
                    break;
                }
            }
            if (!automated)
            {
                passed = true;
            }
        }
        catch (const std::exception &e)
        {
            Log::error("Vulkan smoke failed: {}", e.what());
        }
        Log::info("Vulkan smoke result: {}, {} validation errors, {} warnings",
                  passed ? "passed" : "failed", validation.errors.load(), validation.warnings.load());
        return passed && validation.errors == 0;
    }
} // namespace engine
