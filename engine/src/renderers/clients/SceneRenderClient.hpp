#pragma once
#include "engine/renderers/SceneRenderer.hpp"
#include "engine/renderers/rhi/Device.hpp"
#include "engine/renderers/rhi/RenderGraph.hpp"
#include "engine/renderers/clients/SceneShaderData.hpp"
#include <optional>

namespace engine {

class SceneRenderClient final : public SceneRenderer {
  public:
    explicit SceneRenderClient(std::unique_ptr<rhi::Device> device);
    ~SceneRenderClient() override;
    std::expected<void, AssetError> init() override;
    void resize(int, int) override {}
    void setViewportSize(int width, int height) override;
    uintptr_t viewportTexture() const override;
    bool viewportFlipped() const override {
        return m_device->flippedViewport();
    }
    uint32_t readPickingId(int x, int y) override;
    MeshHandle uploadMesh(const Mesh &mesh) override;
    MeshHandle uploadTerrainMesh(const Mesh &mesh) override;
    TextureHandle createTextureFromFile(const std::string &path, bool srgb) override;
    TextureHandle createTexture(const ImageData &image, bool srgb) override;
    void releaseMesh(MeshHandle mesh) override;
    void releaseTexture(TextureHandle texture) override;
    void beginFrame(const Environment &environment) override;
    void beginShadowPass(const glm::mat4 &light) override;
    void endShadowPass() override {
        m_inShadow = false;
    }
    void beginMainPass() override {}
    void endMainPass() override {}
    void beginOverlayPass() override {}
    void endOverlayPass() override {}
    void drawSelection(const SelectionDraw &draw) override {
        m_selection.push_back(draw);
    }
    void finishSelection() override {
        m_selectionRequested = true;
    }
    void renderUi(Ui &ui) override;
    void present(Window &window) override;
    bool saveScreenshot(const std::string &path) override;
    void draw(const MeshDraw &draw) override;
    void draw(const TerrainDraw &draw) override;
    void draw(const SkinnedDraw &draw) override;
    void draw(const InstancedDraw &draw) override;
    void draw(const ColliderDraw &draw) override;
    void draw(const WireframeDraw &draw) override;
    void drawSky() override;

    rhi::Device &device() const override {
        return *m_device;
    }
    void releaseUiTextures();
    bool finishFrame();
    void requestCapture(const std::string &path) {
        m_capture = path;
    }
    void requestStorageRetirement() {
        m_retireStorage = true;
    }
    unsigned retiredBuffers() const {
        return m_retiredBuffers;
    }

  private:
    enum class Technique { Opaque, Terrain, Skinned, Shadow, TerrainShadow, Sky, Collider, Wire };
    struct Packet {
        MeshHandle m_mesh;
        DrawConstants m_constants;
        std::array<TextureHandle, 5> m_textures{};
        std::vector<glm::mat4> m_instances, m_bones;
        Technique m_technique = Technique::Opaque;
        size_t m_requiredTextures = 0;
        uint32_t m_firstInstance = 0;
        rhi::Bindings m_bindings;
        const rhi::Buffer *m_deformedVertices = nullptr;
    };
    struct GpuMesh {
        std::unique_ptr<rhi::Geometry> m_geometry, m_lines;
        uint32_t m_vertexCount = 0;
        int m_maxBone = -1;
        bool m_terrain = false;
    };
    struct FrameStorage {
        std::unique_ptr<rhi::Buffer> m_uniform, m_matrices;
        std::vector<std::unique_ptr<rhi::Buffer>> m_deformedVertices;
        std::unique_ptr<rhi::Texture> m_shadow;
        std::unique_ptr<rhi::RenderTarget> m_shadowTarget;
    };
    rhi::Format colorFormat() const {
        return m_viewportSize ? rhi::Format::Rgba8 : m_device->surfaceFormat();
    }
    template<class T>
    MeshHandle uploadGeometry(std::span<const T> vertices, std::span<const unsigned> indices,
                              int maxBone = -1);
    const rhi::Pipeline &opaquePipeline();
    const rhi::Pipeline &terrainPipeline();
    const rhi::Pipeline &skinnedPipeline();
    const rhi::Pipeline &shadowPipeline();
    const rhi::Pipeline &terrainShadowPipeline();
    const rhi::Pipeline &skinnedShadowPipeline();
    const rhi::Pipeline &skyPipeline();
    const rhi::Pipeline &colliderPipeline();
    const rhi::Pipeline &wirePipeline();
    const rhi::Pipeline &terrainWirePipeline();
    const rhi::Pipeline &pickingPipeline();
    const rhi::Pipeline &terrainPickingPipeline();
    const rhi::Pipeline &highlightPipeline();
    bool recordScene();
    void prepareFrame(FrameStorage &storage);
    void deformMeshes(FrameStorage &storage);
    void addScenePasses(rhi::RenderGraph &graph, const rhi::RenderTarget &target, FrameStorage &storage);
    void addSelectionPasses(rhi::RenderGraph &graph, const rhi::RenderTarget &target,
                            const rhi::Bindings &sceneBindings, std::vector<DrawConstants> &constants,
                            const std::array<int32_t, 2> &channels, const rhi::Bindings &maskBindings);
    bool capture(const std::string &path);
    Technique sceneTechnique(Technique technique = Technique::Opaque) const {
        return m_inShadow ? Technique::Shadow : technique;
    }

    std::unique_ptr<rhi::Device> m_device;
    std::vector<GpuMesh> m_meshes;
    std::vector<std::unique_ptr<rhi::Texture>> m_textures;
    std::unique_ptr<rhi::Texture> m_white, m_viewColor, m_viewDepth, m_pickColor, m_pickMask, m_pickDepth;
    std::unique_ptr<rhi::RenderTarget> m_viewTarget, m_pickTarget;
    std::unique_ptr<rhi::Texture> m_defaultDepth;
    std::unique_ptr<rhi::RenderTarget> m_defaultDepthTarget;
    bool m_defaultDepthInitialized = false;
    std::unique_ptr<rhi::Sampler> m_sampler, m_shadowSampler;
    std::unique_ptr<rhi::Pipeline> m_opaquePipeline, m_terrainPipeline, m_skinnedPipeline, m_shadowPipeline,
        m_terrainShadowPipeline, m_skinnedShadowPipeline, m_colliderPipeline, m_wirePipeline, m_terrainWirePipeline,
        m_pickPipeline, m_terrainPickPipeline, m_skyPipeline, m_highlightPipeline;
    std::unique_ptr<rhi::Pipeline> m_skinningPipeline;
    std::array<FrameStorage, 2> m_storage;
    std::vector<Packet> m_packets;
    std::vector<SelectionDraw> m_selection;
    std::vector<std::byte> m_pickingPixels;
    Environment m_environment;
    glm::mat4 m_light{1.0F};
    rhi::Frame m_frame;
    mutable uintptr_t m_viewTexture = 0;
    // An empty extent suspends offscreen rendering; no extent selects the window target.
    std::optional<glm::ivec2> m_viewportSize;
    bool m_inShadow = false, m_hasShadow = false, m_selectionRequested = false;
    bool m_attempted = false, m_recorded = false, m_submitted = false, m_pickReady = false, m_retireStorage = false;
    unsigned m_retiredBuffers = 0;
    std::string m_capture;
    bool m_frameRequested = false;
};

uintptr_t registerUiTexture(rhi::Device &device, const rhi::Texture &texture, const rhi::Sampler &sampler);
void unregisterUiTexture(rhi::Device &device, uintptr_t texture);
} // namespace engine
