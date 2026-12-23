#pragma once

#include <engine/renderers/vk/VulkanValidation.hpp>
// The only C API boundaries are vk-bootstrap's types and GLFW surface creation.
#define VULKAN_HPP_DISPATCH_LOADER_DYNAMIC 1
#include <vulkan/vulkan.hpp>
#include <VkBootstrap.h>
#include "engine/renderers/vk/VulkanResources.hpp"
#include <cstddef>
#include "engine/renderers/Renderer.hpp"

#include "engine/renderers/vk/VulkanRender.hpp"
#include "VulkanDevice.hpp"
#include "VulkanUiRenderer.hpp"
#include "VulkanSwapchain.hpp"
#include "VulkanPipelines.hpp"
#include "VulkanShaderContract.hpp"

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace engine
{
    class VulkanRenderer final : public Renderer
    {
        using Validation = vulkan::Validation;
        using DrawConstants = vulkan::DrawConstants;
        using SceneUniform = vulkan::SceneUniform;
        using VulkanDevice = vulkan::VulkanDevice;
        using VulkanSwapchain = vulkan::VulkanSwapchain;
        using VulkanPipelines = vulkan::VulkanPipelines;
        using VulkanUiRenderer = vulkan::VulkanUiRenderer;
        static constexpr auto m_forever = std::numeric_limits<uint64_t>::max();

        struct Packet;
        struct Frame;

    public:
        VulkanRenderer(Window &window, Validation &validation);
        explicit VulkanRenderer(Window &window);
        ~VulkanRenderer();

        std::expected<void, AssetError> init() override;
        void setViewportSize(int width, int height) override;
        uintptr_t viewportTexture() const override;

        void resize(int width, int height) override;
        MeshHandle uploadMesh(const Mesh &mesh) override;
        TextureHandle createTextureFromFile(const std::string &path, bool srgb) override;
        TextureHandle createTexture(const ImageData &image, bool srgb) override;
        void releaseMesh(MeshHandle mesh) override;
        void releaseTexture(TextureHandle texture) override;
        void beginFrame(const Environment &environment) override;
        void drawSelection(const SelectionDraw &value) override;
        void finishSelection() override;
        uint32_t readPickingId(int x, int y) override;
        void beginMainPass() override;
        void endMainPass() override;
        void beginShadowPass(const glm::mat4 &light) override;
        void endShadowPass() override;
        void beginOverlayPass() override;
        void endOverlayPass() override;
        void renderUi(Ui &ui) override;
        bool saveScreenshot(const std::string &path) override;
        void present(Window &) override;
        void draw(const MeshDraw &value) override;
        void draw(const InstancedDraw &value) override;
        void draw(const TerrainDraw &value) override;
        void draw(const SkinnedDraw &value) override;
        void draw(const ColliderDraw &value) override;
        void draw(const WireframeDraw &value) override;
        void drawSky() override;

        void init(bool automated);

        void initializeUi();
        void shutdownUi();
        void beginUiFrame();
        void queueUi();

        void requestStorageRetirement();
        void requestCapture(const std::string &path);
        bool validationPassed();
        bool draw(bool deferPresent = false);

        void presentRecorded();

        void waitIdle();

        unsigned m_retired = 0;
        unsigned m_frameCount = 0;
        unsigned m_recreations = 0;
        unsigned m_suspended = 0;

    private:
        template <class Handle>
        void name(Handle handle, const char *label);

        void wait(vk::Fence fence);

        vk::CommandBuffer beginUpload();
        void endUpload(vk::CommandBuffer command);
        void initResources();
        void prepareFrame(Frame &frame);

        void saveValidationCapture();

        void recreate();

        void recordPacket(vk::CommandBuffer command, const Packet &packet);

        void record(vk::CommandBuffer command, uint32_t image);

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
        VulkanDevice m_context;
        std::string m_capturePath;
        VulkanBuffer m_captureBuffer;
        std::vector<VulkanBuffer> m_uploadStaging;
        std::vector<VulkanMesh> m_meshes;
        std::vector<VulkanMesh> m_lines;
        bool m_hasShadow = false, m_inShadow = false;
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
        std::vector<Frame> m_frames;
        std::unique_ptr<VulkanSwapchain> m_swapchain;
        std::unique_ptr<VulkanPipelines> m_pipelines;
        vk::Format m_pipelineFormat = vk::Format::eUndefined;
        size_t m_frame = 0;
        int m_width = 0;
        int m_height = 0;
        bool m_dirty = false;
        VulkanUiRenderer m_ui;
        bool m_initialized = false;
        std::optional<uint32_t> m_pendingImage;
        bool m_retireStorageRequested = false;
        uint64_t m_waitTimeout = m_forever;
    };

} // namespace engine
