#include "VulkanRenderer.hpp"

#include <imgui.h>
#include <imgui_impl_vulkan.h>
#include "engine/ui/Ui.hpp"
#include "engine/assets/Image.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include "engine/assets/Mesh.hpp"
#include "engine/core/Log.hpp"
#include "engine/platform/Window.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdlib>
#include <fstream>
#include <filesystem>
#include <cstring>
#include <cmath>
#include <stb_image_write.h>
#include <stdexcept>

namespace engine
{
    struct VulkanRenderer::Packet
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
    struct VulkanRenderer::Frame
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


    VulkanRenderer::VulkanRenderer(Window &window, Validation &validation) : m_window(window), m_validation(validation), m_frames(2)
    {
    }

    VulkanRenderer::VulkanRenderer(Window &window) : m_window(window), m_validation(m_ownedValidation), m_frames(2)
    {
    }

    VulkanRenderer::~VulkanRenderer()
    {
        if (m_context.getDevice().device != VK_NULL_HANDLE)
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
            if (m_ui.initialized())
            {
                shutdownUi();
            }
            m_pipelines.reset();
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
        }
        m_context.reset();
        if (&m_validation == &m_ownedValidation)
        {
            Log::info("Vulkan renderer shutdown: {} validation errors, {} warnings",
                      m_validation.errors.load(), m_validation.warnings.load());
        }
    }

    std::expected<void, AssetError> VulkanRenderer::init()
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

    void VulkanRenderer::setViewportSize(int width, int height)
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
        m_viewColor = m_resources->image(m_context.getVkDevice(), m_viewExtent, static_cast<vk::Format>(m_swapchain->getBootstrap().image_format),
                                         vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled, vk::ImageAspectFlagBits::eColor);
        m_viewDepth = m_resources->image(m_context.getVkDevice(), m_viewExtent, vk::Format::eD32Sfloat,
                                         vk::ImageUsageFlagBits::eDepthStencilAttachment, vk::ImageAspectFlagBits::eDepth);
        m_maskPool.reset();
        m_maskColor.reset();
        m_pickColor.reset();
        m_pickDepth.reset();
        m_pickReadback.reset();
        m_pickReady = false;
        m_viewDescriptor = ImGui_ImplVulkan_AddTexture(static_cast<VkSampler>(*m_sampler), static_cast<VkImageView>(*m_viewColor.view), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }

    uintptr_t VulkanRenderer::viewportTexture() const
    {
        return reinterpret_cast<uintptr_t>(m_viewDescriptor);
    }

    void VulkanRenderer::resize(int width, int height)
    {
        m_dirty = m_dirty || width != m_width || height != m_height;
    }

    MeshHandle VulkanRenderer::uploadMesh(const Mesh &mesh)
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
        if (!m_context.getNonSolid())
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

    TextureHandle VulkanRenderer::createTextureFromFile(const std::string &path, bool srgb)
    {
        const auto image = loadImage(path, 4);
        if (!image)
        {
            throw std::runtime_error(image.error().message);
        }
        return createTexture(*image, srgb);
    }

    TextureHandle VulkanRenderer::createTexture(const ImageData &image, bool srgb)
    {
        if (image.width <= 0 || image.height <= 0 || image.channels != 4 || image.pixels.size() != static_cast<size_t>(image.width) * static_cast<size_t>(image.height) * 4)
        {
            throw std::runtime_error("texture requires RGBA8 pixels");
        }
        auto command = beginUpload();
        m_textures.push_back(m_resources->uploadTexture(m_context.getVkDevice(), command,
                                                        static_cast<uint32_t>(image.width), static_cast<uint32_t>(image.height), image.pixels, srgb, m_uploadStaging));
        endUpload(command);
        return {static_cast<uint32_t>(m_textures.size())};
    }

    void VulkanRenderer::releaseMesh(MeshHandle mesh)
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

    void VulkanRenderer::releaseTexture(TextureHandle texture)
    {
        // Slot 1 is the backend's white fallback, never a public upload.
        if (texture.value <= 1 || texture.value > m_textures.size())
        {
            return;
        }
        waitIdle();
        m_textures[texture.value - 1].reset();
    }

    void VulkanRenderer::beginFrame(const Environment &environment)
    {
        m_environment = environment;
        m_packets.clear();
        m_selection.clear();
        m_selectionRequested = false;
        m_pickReady = false;
        m_ui.discard();
        m_hasShadow = false;
        m_inShadow = false;
    }

    void VulkanRenderer::drawSelection(const SelectionDraw &value)
    {
        m_selection.push_back(value);
    }

    void VulkanRenderer::finishSelection()
    {
        if (!m_viewColor.image)
        {
            return;
        }
        m_selectionRequested = true;
        if (!m_pickColor.image)
        {
            m_pickColor = m_resources->image(m_context.getVkDevice(), m_viewExtent, vk::Format::eR32Uint, vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eTransferSrc, vk::ImageAspectFlagBits::eColor);
            m_maskColor = m_resources->image(m_context.getVkDevice(), m_viewExtent, vk::Format::eR32G32B32A32Sfloat, vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled, vk::ImageAspectFlagBits::eColor);
            const auto poolSize = vk::DescriptorPoolSize{vk::DescriptorType::eCombinedImageSampler, 1};
            m_maskPool = m_context.getVkDevice().createDescriptorPoolUnique(vk::DescriptorPoolCreateInfo{}.setMaxSets(1).setPoolSizes(poolSize));
            m_maskSet = m_context.getVkDevice().allocateDescriptorSets(vk::DescriptorSetAllocateInfo{}.setDescriptorPool(*m_maskPool).setSetLayouts(*m_maskLayout)).front();
            const auto maskImage = vk::DescriptorImageInfo{*m_sampler, *m_maskColor.view, vk::ImageLayout::eShaderReadOnlyOptimal};
            const auto maskWrite = vk::WriteDescriptorSet{}.setDstSet(m_maskSet).setDstBinding(0).setDescriptorType(vk::DescriptorType::eCombinedImageSampler).setImageInfo(maskImage);
            m_context.getVkDevice().updateDescriptorSets(maskWrite, {});
            m_pickDepth = m_resources->image(m_context.getVkDevice(), m_viewExtent, vk::Format::eD32Sfloat, vk::ImageUsageFlagBits::eDepthStencilAttachment, vk::ImageAspectFlagBits::eDepth);
            m_pickReadback = m_resources->buffer(sizeof(uint32_t), vk::BufferUsageFlagBits::eTransferDst, true);
        }
    }

    uint32_t VulkanRenderer::readPickingId(int x, int y)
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

    void VulkanRenderer::beginMainPass()
    {
    }

    void VulkanRenderer::endMainPass()
    {
    }

    void VulkanRenderer::beginShadowPass(const glm::mat4 &light)
    {
        m_light = light;
        m_hasShadow = true;
        m_inShadow = true;
    }

    void VulkanRenderer::endShadowPass()
    {
        m_inShadow = false;
    }

    void VulkanRenderer::beginOverlayPass()
    {
    }

    void VulkanRenderer::endOverlayPass()
    {
    }

    void VulkanRenderer::renderUi(Ui &ui)
    {
        ui.renderFrame();
    }

    bool VulkanRenderer::saveScreenshot(const std::string &path)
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

    void VulkanRenderer::present(Window &)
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

    void VulkanRenderer::draw(const MeshDraw &value)
    {
        Packet packet;
        packet.mesh = value.mesh;
        packet.constants.model = value.model;
        packet.constants.material = glm::vec4{value.material.metallic, value.material.roughness, 0.0F, 0.0F};
        packet.constants.color = glm::vec4{value.color, 1};
        packet.pass = m_inShadow ? Packet::Pass::Shadow : Packet::Pass::Main;
        m_packets.push_back(std::move(packet));
    }

    void VulkanRenderer::draw(const InstancedDraw &value)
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

    void VulkanRenderer::draw(const TerrainDraw &value)
    {
        Packet packet;
        packet.mesh = value.mesh;
        packet.textures = value.textures;
        packet.constants.terrain = 1;
        packet.constants.material = glm::vec4{value.material.metallic, value.material.roughness, 0.0F, 0.0F};
        packet.pass = m_inShadow ? Packet::Pass::Shadow : Packet::Pass::Main;
        m_packets.push_back(std::move(packet));
    }

    void VulkanRenderer::draw(const SkinnedDraw &value)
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

    void VulkanRenderer::draw(const ColliderDraw &value)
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

    void VulkanRenderer::draw(const WireframeDraw &value)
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

    void VulkanRenderer::drawSky()
    {
        Packet packet;
        packet.pass = Packet::Pass::Sky;
        m_packets.push_back(std::move(packet));
    }

    void VulkanRenderer::init(bool automated)
    {
        m_waitTimeout = automated ? 5'000'000'000ULL : m_forever;
        m_context.initialize(m_window, m_validation, automated);
        m_resources = std::make_unique<VulkanResources>(vk::Instance{m_context.getInstance().instance},
                                                        vk::PhysicalDevice{m_context.getDevice().physical_device.physical_device}, m_context.getVkDevice());
        vulkan::failVulkanAfter("allocator");
        for (auto &frame : m_frames)
        {
            frame.pool = m_context.getVkDevice().createCommandPoolUnique(vk::CommandPoolCreateInfo{}
                                                                .setQueueFamilyIndex(m_context.getGraphicsFamily()));
            auto commands = m_context.getVkDevice().allocateCommandBuffersUnique(vk::CommandBufferAllocateInfo{}
                                                                        .setCommandPool(*frame.pool)
                                                                        .setCommandBufferCount(1));
            frame.command = std::move(commands.front());
            frame.acquired = m_context.getVkDevice().createSemaphoreUnique({});
            frame.complete = m_context.getVkDevice().createFenceUnique(vk::FenceCreateInfo{}.setFlags(vk::FenceCreateFlagBits::eSignaled));
            name(*frame.pool, "renderer frame command pool");
            name(*frame.command, "static scene commands");
            name(*frame.acquired, "renderer acquired image");
            name(*frame.complete, "renderer frame complete");
        }
        initResources();
        vulkan::failVulkanAfter("resources");
        recreate();
        vulkan::failVulkanAfter("swapchain");
    }

    void VulkanRenderer::initializeUi()
    {
        m_ui.initialize(m_context, m_swapchain->getBootstrap().image_format,
            static_cast<uint32_t>(m_swapchain->getImages().size()));
    }

    void VulkanRenderer::shutdownUi()
    {
        if (!m_ui.initialized()) return;
        try { waitIdle(); }
        catch (const std::exception& e) { Log::error("Vulkan UI shutdown wait: {}", e.what()); }
        if (m_viewDescriptor)
        {
            ImGui_ImplVulkan_RemoveTexture(m_viewDescriptor);
            m_viewDescriptor = VK_NULL_HANDLE;
        }
        m_ui.shutdown();
    }

    void VulkanRenderer::beginUiFrame()
    {
        wait(*m_frames[m_frame].complete);
        m_ui.beginFrame();
    }

    void VulkanRenderer::queueUi()
    {
        m_ui.queue([this] { for (auto& frame : m_frames) wait(*frame.complete); });
    }

    void VulkanRenderer::requestStorageRetirement()
    {
        m_retireStorageRequested = true;
    }

    void VulkanRenderer::requestCapture(const std::string &path)
    {
        m_capturePath = path;
    }

    bool VulkanRenderer::validationPassed()
    {
        waitIdle();
        return m_validation.errors == 0;
    }

    bool VulkanRenderer::draw(bool deferPresent)
    {
        const auto [width, height] = m_window.framebufferSize();
        // Windows may retain a nonzero client size while iconified.
        if (width <= 0 || height <= 0 || glfwGetWindowAttrib(m_window.handle(), GLFW_ICONIFIED))
        {
            ++m_suspended;
            return false;
        }
        if (!m_swapchain || m_dirty || m_width != width || m_height != height)
        {
            recreate();
        }
        auto &frame = m_frames[m_frame];
        wait(*frame.complete);
        m_retired += static_cast<unsigned>(frame.retired.size());
        frame.retired.clear();
        if (m_retireStorageRequested)
        {
            m_retireStorageRequested = false;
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
                const auto result = m_swapchain->acquire(m_waitTimeout, *frame.acquired);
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
        }
        m_context.getVkDevice().resetCommandPool(*frame.pool);
        record(*frame.command, image);
        // Reset only once acquisition and recording have succeeded.
        m_context.getVkDevice().resetFences(*frame.complete);
        const auto waitInfo = vk::SemaphoreSubmitInfo{}.setSemaphore(*frame.acquired).setStageMask(vk::PipelineStageFlagBits2::eColorAttachmentOutput);
        const auto commandInfo = vk::CommandBufferSubmitInfo{}.setCommandBuffer(*frame.command);
        auto submit = vk::SubmitInfo2{}.setCommandBufferInfos(commandInfo);
        if (!alreadyAcquired)
        {
            submit.setWaitSemaphoreInfos(waitInfo);
        }
        m_context.getGraphics().submit2(submit, *frame.complete);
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

    void VulkanRenderer::presentRecorded()
    {
        const uint32_t image = *m_pendingImage;
        m_dirty = m_swapchain->present(m_context.getGraphics(), m_context.getPresent(), image) || m_dirty;

        m_frame = (m_frame + 1) % m_frames.size();
        ++m_frameCount;
        m_pendingImage.reset();
    }

    void VulkanRenderer::waitIdle()
    {
        if (m_pendingImage)
        {
            presentRecorded();
        }
        m_context.getVkDevice().waitIdle();
        if (m_swapchain) m_swapchain->waitPresentations(m_waitTimeout);
    }

    template <class Handle>
    void VulkanRenderer::name(Handle handle, const char *label)
    {
        if (m_context.getInstance().debug_messenger != VK_NULL_HANDLE)
        {
            m_context.getVkDevice().setDebugUtilsObjectNameEXT(vk::DebugUtilsObjectNameInfoEXT{}
                                                      .setObjectType(Handle::objectType)
                                                      .setObjectHandle(std::bit_cast<uint64_t>(static_cast<typename Handle::CType>(handle)))
                                                      .setPObjectName(label));
        }
    }

    void VulkanRenderer::wait(vk::Fence fence)
    {
        if (m_context.getVkDevice().waitForFences(fence, true, m_waitTimeout) != vk::Result::eSuccess)
        {
            throw std::runtime_error("Vulkan fence wait failed");
        }
    }

    vk::CommandBuffer VulkanRenderer::beginUpload()
    {
        auto &frame = m_frames[0];
        wait(*frame.complete);
        m_context.getVkDevice().resetCommandPool(*frame.pool);
        auto command = *frame.command;
        command.begin(vk::CommandBufferBeginInfo{}.setFlags(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
        return command;
    }

    void VulkanRenderer::endUpload(vk::CommandBuffer command)
    {
        command.end();
        auto &frame = m_frames[0];
        m_context.getVkDevice().resetFences(*frame.complete);
        const auto info = vk::CommandBufferSubmitInfo{}.setCommandBuffer(command);
        m_context.getGraphics().submit2(vk::SubmitInfo2{}.setCommandBufferInfos(info), *frame.complete);
        wait(*frame.complete);
        m_uploadStaging.clear();
    }

    void VulkanRenderer::initResources()
    {
        const std::array bindings{
            vk::DescriptorSetLayoutBinding{0, vk::DescriptorType::eUniformBuffer, 1, vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment},
            vk::DescriptorSetLayoutBinding{1, vk::DescriptorType::eCombinedImageSampler, 5, vk::ShaderStageFlagBits::eFragment},
            vk::DescriptorSetLayoutBinding{2, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment},
            vk::DescriptorSetLayoutBinding{3, vk::DescriptorType::eStorageBuffer, 1, vk::ShaderStageFlagBits::eVertex}};
        const auto maskBinding = vk::DescriptorSetLayoutBinding{0, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment};
        m_maskLayout = m_context.getVkDevice().createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(maskBinding));
        m_descriptorLayout = m_context.getVkDevice().createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(bindings));
        m_sampler = m_context.getVkDevice().createSamplerUnique(vk::SamplerCreateInfo{}.setMagFilter(vk::Filter::eLinear).setMinFilter(vk::Filter::eLinear).setMipmapMode(vk::SamplerMipmapMode::eLinear).setAnisotropyEnable(true).setMaxAnisotropy(vk::PhysicalDevice{m_context.getDevice().physical_device.physical_device}.getProperties().limits.maxSamplerAnisotropy).setAddressModeU(vk::SamplerAddressMode::eRepeat).setAddressModeV(vk::SamplerAddressMode::eRepeat).setMaxLod(VK_LOD_CLAMP_NONE));
        m_shadowSampler = m_context.getVkDevice().createSamplerUnique(vk::SamplerCreateInfo{}
                                                             .setMagFilter(vk::Filter::eLinear)
                                                             .setMinFilter(vk::Filter::eLinear)
                                                             .setAddressModeU(vk::SamplerAddressMode::eClampToBorder)
                                                             .setAddressModeV(vk::SamplerAddressMode::eClampToBorder)
                                                             .setCompareEnable(true)
                                                             .setCompareOp(vk::CompareOp::eLessOrEqual)
                                                             .setBorderColor(vk::BorderColor::eFloatOpaqueWhite));
        const auto shadowFeatures = vk::PhysicalDevice{m_context.getDevice().physical_device.physical_device}
                                        .getFormatProperties(vk::Format::eD32Sfloat)
                                        .optimalTilingFeatures;
        const auto required = vk::FormatFeatureFlagBits::eDepthStencilAttachment | vk::FormatFeatureFlagBits::eSampledImage | vk::FormatFeatureFlagBits::eSampledImageFilterLinear;
        if ((shadowFeatures & required) != required)
        {
            throw std::runtime_error("D32 filtered shadow maps unsupported");
        }
        for (auto &frame : m_frames)
        {
            frame.shadow = m_resources->image(m_context.getVkDevice(), {4096, 4096}, vk::Format::eD32Sfloat,
                                              vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eSampled, vk::ImageAspectFlagBits::eDepth);
            frame.uniform = m_resources->buffer(sizeof(SceneUniform), vk::BufferUsageFlagBits::eUniformBuffer, true);
            const std::array sizes{vk::DescriptorPoolSize{vk::DescriptorType::eUniformBuffer, 1024},
                                   vk::DescriptorPoolSize{vk::DescriptorType::eCombinedImageSampler, 6144},
                                   vk::DescriptorPoolSize{vk::DescriptorType::eStorageBuffer, 1024}};
            frame.descriptors = m_context.getVkDevice().createDescriptorPoolUnique(vk::DescriptorPoolCreateInfo{}.setMaxSets(1024).setPoolSizes(sizes));
        }
        auto command = beginUpload();
        const std::array<uint8_t, 4> white{255, 255, 255, 255};
        m_textures.push_back(m_resources->uploadTexture(m_context.getVkDevice(), command, 1, 1, white, false, m_uploadStaging));
        endUpload(command);
    }

    void VulkanRenderer::prepareFrame(Frame &frame)
    {
        if (m_packets.size() > 1024)
        {
            throw std::runtime_error("Vulkan frame exceeds 1024 draws");
        }
        const auto maxMatrices = vk::PhysicalDevice{m_context.getDevice().physical_device.physical_device}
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
        if (bytes.size() > vk::PhysicalDevice{m_context.getDevice().physical_device.physical_device}.getProperties().limits.maxStorageBufferRange)
        {
            throw std::runtime_error("Vulkan instance storage limit exceeded");
        }
        if (frame.storage.size < bytes.size())
        {
            frame.storage = m_resources->buffer(bytes.size(), vk::BufferUsageFlagBits::eStorageBuffer, true);
        }
        m_resources->write(frame.storage, bytes);
        m_context.getVkDevice().resetDescriptorPool(*frame.descriptors);
        for (auto &packet : m_packets)
        {
            packet.descriptor = m_context.getVkDevice().allocateDescriptorSets(vk::DescriptorSetAllocateInfo{}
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
            m_context.getVkDevice().updateDescriptorSets(writes, {});
        }
    }

    void VulkanRenderer::saveValidationCapture()
    {
        const auto extent = m_swapchain->getBootstrap().extent;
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
        if (m_swapchain->getBootstrap().image_format == VK_FORMAT_B8G8R8A8_UNORM)
        {
            for (size_t i = 0; i < pixels.size(); i += 4)
            {
                std::swap(pixels[i], pixels[i + 2]);
            }
        }
        const auto path = m_capturePath;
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

    void VulkanRenderer::recreate()
    {
        const auto [width, height] = m_window.framebufferSize();
        if (width <= 0 || height <= 0)
        {
            return;
        }
        waitIdle();
        auto next = std::make_unique<VulkanSwapchain>(m_context.getDevice(), m_context.getVkDevice(), *m_resources,
            width, height, m_swapchain.get());
        const vk::Format format{next->getBootstrap().image_format};
        if (m_ui.initialized() && next->getBootstrap().image_format != m_ui.format())
        {
            throw std::runtime_error("Swapchain format changed while ImGui is active");
        }
        if (!m_pipelines || format != m_pipelineFormat)
        {
            auto pipelines = std::make_unique<VulkanPipelines>(m_context.getVkDevice(), format,
                *m_descriptorLayout, *m_maskLayout, m_context.getNonSolid());
            m_pipelines = std::move(pipelines);
            m_pipelineFormat = format;
        }
        m_swapchain = std::move(next);
        m_width = width;
        m_height = height;
        m_dirty = false;
        ++m_recreations;
        Log::info("Vulkan swapchain: {}x{}, {} images, {}", m_swapchain->getBootstrap().extent.width,
                  m_swapchain->getBootstrap().extent.height, m_swapchain->getImages().size(), vk::to_string(format));
    }

    void VulkanRenderer::recordPacket(vk::CommandBuffer command, const Packet &packet)
    {
        command.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, *m_pipelines->getLayout(), 0, packet.descriptor, {});
        if (packet.pass == Packet::Pass::Sky)
        {
            command.draw(3, 1, 0, 0);
            return;
        }
        const auto &mesh = packet.pass == Packet::Pass::Wire && !m_context.getNonSolid()
                               ? m_lines[packet.mesh.value - 1]
                               : m_meshes[packet.mesh.value - 1];
        const vk::DeviceSize offset = 0;
        command.bindVertexBuffers(0, mesh.vertices.buffer, offset);
        command.bindIndexBuffer(mesh.indices.buffer, 0, vk::IndexType::eUint32);
        command.pushConstants(*m_pipelines->getLayout(), vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
                              0, sizeof(DrawConstants), &packet.constants);
        command.drawIndexed(mesh.indexCount, packet.constants.instanced ? static_cast<uint32_t>(packet.instances.size()) : 1,
                            0, 0, packet.constants.instanced ? packet.firstInstance : 0);
    }

    void VulkanRenderer::record(vk::CommandBuffer command, uint32_t image)
    {
        const vk::Extent2D extent{m_swapchain->getBootstrap().extent};
        command.begin(vk::CommandBufferBeginInfo{}.setFlags(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
        // A separate shadow image per frame is reused only after its completion fence.
        auto shadowBarrier = vk::ImageMemoryBarrier2{}.setImage(m_frames[m_frame].shadow.image).setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED).setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED).setSubresourceRange(vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eDepth, 0, 1, 0, 1}).setOldLayout(vk::ImageLayout::eUndefined).setNewLayout(vk::ImageLayout::eDepthAttachmentOptimal).setSrcStageMask(vk::PipelineStageFlagBits2::eFragmentShader).setSrcAccessMask(vk::AccessFlagBits2::eShaderSampledRead).setDstStageMask(vk::PipelineStageFlagBits2::eEarlyFragmentTests | vk::PipelineStageFlagBits2::eLateFragmentTests).setDstAccessMask(vk::AccessFlagBits2::eDepthStencilAttachmentWrite);
        command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(shadowBarrier));
        const auto shadowDepth = vk::RenderingAttachmentInfo{}.setImageView(*m_frames[m_frame].shadow.view).setImageLayout(vk::ImageLayout::eDepthAttachmentOptimal).setLoadOp(vk::AttachmentLoadOp::eClear).setStoreOp(vk::AttachmentStoreOp::eStore).setClearValue(vk::ClearValue{vk::ClearDepthStencilValue{1, 0}});
        command.beginRendering(vk::RenderingInfo{}.setRenderArea(vk::Rect2D{{0, 0}, {4096, 4096}}).setLayerCount(1).setPDepthAttachment(&shadowDepth));
        command.setViewport(0, vk::Viewport{0, 0, 4096, 4096, 0, 1});
        command.setScissor(0, vk::Rect2D{{0, 0}, {4096, 4096}});
        command.bindPipeline(vk::PipelineBindPoint::eGraphics, *m_pipelines->getShadowPipeline());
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
        auto barrier = vk::ImageMemoryBarrier2{}.setImage(m_swapchain->getImages()[image]).setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED).setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED).setSubresourceRange(vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}).setOldLayout(vk::ImageLayout::eUndefined).setNewLayout(vk::ImageLayout::eColorAttachmentOptimal).setSrcStageMask(vk::PipelineStageFlagBits2::eColorAttachmentOutput).setDstStageMask(vk::PipelineStageFlagBits2::eColorAttachmentOutput).setDstAccessMask(vk::AccessFlagBits2::eColorAttachmentWrite);
        command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(barrier));
        const auto sceneExtent = m_viewColor.image ? m_viewExtent : extent;
        if (m_viewColor.image)
        {
            auto targetBarrier = barrier;
            targetBarrier.setImage(m_viewColor.image).setSrcStageMask(vk::PipelineStageFlagBits2::eFragmentShader).setSrcAccessMask(vk::AccessFlagBits2::eShaderSampledRead);
            command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(targetBarrier));
        }
        const auto depthBarrier = vk::ImageMemoryBarrier2{}
                                      .setImage(m_viewColor.image ? m_viewDepth.image : m_swapchain->getDepth()[m_frame].image)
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
        const auto depth = vk::RenderingAttachmentInfo{}.setImageView(m_viewColor.image ? *m_viewDepth.view : *m_swapchain->getDepth()[m_frame].view).setImageLayout(vk::ImageLayout::eDepthAttachmentOptimal).setLoadOp(vk::AttachmentLoadOp::eClear).setStoreOp(vk::AttachmentStoreOp::eStore).setClearValue(vk::ClearValue{vk::ClearDepthStencilValue{1.0f, 0}});
        const auto color = vk::RenderingAttachmentInfo{}.setImageView(m_viewColor.image ? *m_viewColor.view : *m_swapchain->getViews()[image]).setImageLayout(vk::ImageLayout::eColorAttachmentOptimal).setLoadOp(vk::AttachmentLoadOp::eClear).setStoreOp(vk::AttachmentStoreOp::eStore).setClearValue(vk::ClearValue{vk::ClearColorValue{std::array{0.18f, 0.30f, 0.48f, 1.0f}}});
        command.beginRendering(vk::RenderingInfo{}.setRenderArea(vk::Rect2D{{0, 0}, sceneExtent}).setLayerCount(1).setColorAttachments(color).setPDepthAttachment(&depth));
        command.bindPipeline(vk::PipelineBindPoint::eGraphics, *m_pipelines->getPipeline());
        command.setViewport(0, vk::Viewport{0, 0, static_cast<float>(sceneExtent.width), static_cast<float>(sceneExtent.height), 0, 1});
        command.setScissor(0, vk::Rect2D{{0, 0}, sceneExtent});
        for (const auto &packet : m_packets)
        {
            if (packet.pass == Packet::Pass::Shadow)
            {
                continue;
            }
            vk::Pipeline selected = *m_pipelines->getPipeline();
            if (packet.pass == Packet::Pass::Sky)
            {
                selected = *m_pipelines->getSkyPipeline();
            }
            if (packet.pass == Packet::Pass::Collider)
            {
                selected = *m_pipelines->getColliderPipeline();
            }
            if (packet.pass == Packet::Pass::Wire)
            {
                selected = *m_pipelines->getWirePipeline();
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
            command.bindPipeline(vk::PipelineBindPoint::eGraphics, *m_pipelines->getPickPipeline());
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
                    command.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, *m_pipelines->getLayout(), 0, packet.descriptor, {});
                    command.bindVertexBuffers(0, mesh.vertices.buffer, offset);
                    command.bindIndexBuffer(mesh.indices.buffer, 0, vk::IndexType::eUint32);
                    command.pushConstants(*m_pipelines->getLayout(), vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0, sizeof(DrawConstants), &packet.constants);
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
                command.bindPipeline(vk::PipelineBindPoint::eGraphics, *m_pipelines->getOutlinePipeline());
                command.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, *m_pipelines->getCompositeLayout(), 0, m_maskSet, {});
                // Composite hover and selection separately; selection has final priority.
                for (const int32_t channel : {1, 0})
                {
                    const bool active = std::any_of(m_selection.begin(), m_selection.end(), [channel](const SelectionDraw &item)
                                                    { return channel == 0 ? item.selected : item.hovered && !item.selected; });
                    if (!active)
                    {
                        continue;
                    }
                    command.pushConstants(*m_pipelines->getCompositeLayout(), vk::ShaderStageFlagBits::eFragment, 0, sizeof(channel), &channel);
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
            uiDepthBarrier.setImage(m_swapchain->getDepth()[m_frame].image);
            command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(uiDepthBarrier));
            auto uiDepth = depth;
            uiDepth.setImageView(*m_swapchain->getDepth()[m_frame].view);
            auto uiColor = color;
            uiColor.setImageView(*m_swapchain->getViews()[image]);
            command.beginRendering(vk::RenderingInfo{}.setRenderArea(vk::Rect2D{{0, 0}, extent}).setLayerCount(1).setColorAttachments(uiColor).setPDepthAttachment(&uiDepth));
        }
        m_ui.record(command);
        command.endRendering();
        // Readback follows scene and UI rendering, with a fence before host access.
        const bool capture = !m_capturePath.empty();
        if (capture)
        {
            m_captureBuffer = m_resources->buffer(static_cast<vk::DeviceSize>(extent.width) * extent.height * 4,
                                                  vk::BufferUsageFlagBits::eTransferDst, true);
            barrier.setOldLayout(vk::ImageLayout::eColorAttachmentOptimal).setNewLayout(vk::ImageLayout::eTransferSrcOptimal).setSrcStageMask(vk::PipelineStageFlagBits2::eColorAttachmentOutput).setSrcAccessMask(vk::AccessFlagBits2::eColorAttachmentWrite).setDstStageMask(vk::PipelineStageFlagBits2::eTransfer).setDstAccessMask(vk::AccessFlagBits2::eTransferRead);
            command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(barrier));
            const auto copy = vk::BufferImageCopy{}.setImageSubresource(vk::ImageSubresourceLayers{vk::ImageAspectFlagBits::eColor, 0, 0, 1}).setImageExtent(vk::Extent3D{extent.width, extent.height, 1});
            command.copyImageToBuffer(m_swapchain->getImages()[image], vk::ImageLayout::eTransferSrcOptimal, m_captureBuffer.buffer, copy);
            const auto host = vk::BufferMemoryBarrier2{}.setBuffer(m_captureBuffer.buffer).setSize(VK_WHOLE_SIZE).setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED).setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED).setSrcStageMask(vk::PipelineStageFlagBits2::eTransfer).setSrcAccessMask(vk::AccessFlagBits2::eTransferWrite).setDstStageMask(vk::PipelineStageFlagBits2::eHost).setDstAccessMask(vk::AccessFlagBits2::eHostRead);
            command.pipelineBarrier2(vk::DependencyInfo{}.setBufferMemoryBarriers(host));
        }
        barrier.setOldLayout(capture ? vk::ImageLayout::eTransferSrcOptimal : vk::ImageLayout::eColorAttachmentOptimal).setNewLayout(vk::ImageLayout::ePresentSrcKHR).setSrcStageMask(capture ? vk::PipelineStageFlagBits2::eTransfer : vk::PipelineStageFlagBits2::eColorAttachmentOutput).setSrcAccessMask(capture ? vk::AccessFlagBits2::eTransferRead : vk::AccessFlagBits2::eColorAttachmentWrite).setDstStageMask(vk::PipelineStageFlagBits2::eNone).setDstAccessMask(vk::AccessFlagBits2::eNone);
        command.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(barrier));
        command.end();
    }

} // namespace engine
