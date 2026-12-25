#define _CRT_SECURE_NO_WARNINGS
#include "SceneRenderClient.hpp"
#include "engine/renderers/clients/MeshVertexLayout.hpp"
#include "engine/assets/Image.hpp"
#include "engine/assets/Mesh.hpp"
#include "engine/core/Log.hpp"
#include "engine/ui/Ui.hpp"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <utility>

namespace engine
{
    SceneRenderClient::SceneRenderClient(std::unique_ptr<rhi::Device> device) : m_device(std::move(device)) {}
    SceneRenderClient::~SceneRenderClient()
    {
        try
        {
            m_device->waitIdle();
            releaseUiTextures();
        }
        catch (const std::exception &error)
        {
            Log::error("SceneRenderer shutdown: {}", error.what());
        }
    }

    std::expected<void, AssetError> SceneRenderClient::init()
    {
        try
        {
            m_device->initialize();
            return {};
        }
        catch (const std::exception &error)
        {
            return std::unexpected(AssetError{AssetError::Kind::Unknown, error.what()});
        }
    }
    void SceneRenderClient::releaseUiTextures()
    {
        if (m_viewTexture)
        {
            unregisterUiTexture(*m_device, m_viewTexture);
            m_viewTexture = 0;
        }
    }
    uintptr_t SceneRenderClient::viewportTexture() const
    {
        if (!m_viewTexture && m_viewColor)
        {
            m_viewTexture = registerUiTexture(*m_device, *m_viewColor, *m_sampler);
        }
        return m_viewTexture;
    }
    void SceneRenderClient::setViewportSize(int width, int height)
    {
        width = std::max(width, 0);
        height = std::max(height, 0);
        const glm::ivec2 size{width, height};
        if (m_viewportSize == size && (m_viewTarget || !width || !height))
        {
            return;
        }
        m_device->waitIdle();
        releaseUiTextures();
        m_viewportSize = size;
        m_viewTarget.reset();
        m_pickTarget.reset();
        m_viewColor.reset();
        m_viewDepth.reset();
        m_pickColor.reset();
        m_pickMask.reset();
        m_pickDepth.reset();
        m_pickReady = false;
        m_pickingPixels.clear();
        if (!width || !height)
        {
            return;
        }
        if (!m_sampler)
        {
            m_sampler = m_device->createSampler();
        }
        const auto w = static_cast<uint32_t>(width), h = static_cast<uint32_t>(height);
        m_viewColor = m_device->createTexture(w, h, rhi::Format::Rgba8);
        m_viewDepth = m_device->createTexture(w, h, rhi::Format::Depth32);
        const std::array colors{m_viewColor.get()};
        m_viewTarget = m_device->createTarget(colors, m_viewDepth.get());
    }
    uint32_t SceneRenderClient::readPickingId(int x, int y)
    {
        if (!m_pickReady || !m_viewportSize || x < 0 || y < 0 || x >= m_viewportSize->x || y >= m_viewportSize->y)
        {
            return 0;
        }
        if (m_pickingPixels.empty())
        {
            m_pickingPixels = m_device->readTexture(*m_pickColor);
        }
        uint32_t id = 0;
        std::memcpy(&id, m_pickingPixels.data() + (static_cast<size_t>(y) * m_viewportSize->x + x) * 4, 4);
        return id;
    }
    MeshHandle SceneRenderClient::uploadMesh(const Mesh &mesh)
    {
        int maxBone = -1;
        for (const auto &vertex : mesh.vertices)
        {
            for (size_t i = 0; i < 4; ++i)
            {
                const auto weight = vertex.boneWeights[i];
                if (!std::isfinite(weight) || weight < 0 ||
                    (weight > 0 && (vertex.boneIds[i] < 0 || vertex.boneIds[i] >= 128)))
                {
                    throw std::runtime_error("Invalid mesh bone influence");
                }
                if (weight > 0)
                {
                    maxBone = std::max(maxBone, vertex.boneIds[i]);
                }
            }
        }
        return uploadGeometry(std::span{mesh.vertices}, mesh.indices, maxBone);
    }
    MeshHandle SceneRenderClient::uploadTerrainMesh(const Mesh &mesh)
    {
        std::vector<TerrainVertex> vertices;
        vertices.reserve(mesh.vertices.size());
        for (const auto &vertex : mesh.vertices)
        {
            vertices.push_back({vertex.position, vertex.uv, vertex.normal});
        }
        return uploadGeometry(std::span<const TerrainVertex>{vertices}, mesh.indices);
    }
    template <class T>
    MeshHandle SceneRenderClient::uploadGeometry(std::span<const T> vertices, std::span<const unsigned> indices,
                                                 int maxBone)
    {
        for (const auto index : indices)
        {
            if (index >= vertices.size())
            {
                throw std::invalid_argument("Mesh index outside vertex buffer");
            }
        }
        const auto &layout = meshVertexLayout<T>();
        const auto bytes = std::as_bytes(vertices);
        GpuMesh gpu;
        gpu.m_vertexCount = static_cast<uint32_t>(vertices.size());
        gpu.m_maxBone = maxBone;
        gpu.m_shader = std::is_same_v<T, TerrainVertex> ? &m_terrainShader : &m_surfaceShader;
        gpu.m_geometry = m_device->createGeometry(bytes, layout.m_stride, layout.m_attributes, indices);
        if (!m_device->wireframeSupported())
        {
            std::vector<uint32_t> lines;
            for (size_t i = 0; i + 2 < indices.size(); i += 3)
            {
                const auto a = indices[i], b = indices[i + 1], c = indices[i + 2];
                lines.insert(lines.end(), {a, b, b, c, c, a});
            }
            gpu.m_lines = m_device->createGeometry(bytes, layout.m_stride, layout.m_attributes, lines);
        }
        m_meshes.push_back(std::move(gpu));
        return {static_cast<uint32_t>(m_meshes.size())};
    }
    TextureHandle SceneRenderClient::createTextureFromFile(const std::string &path, bool srgb)
    {
        const auto image = loadImage(path, 4);
        if (!image)
        {
            Log::error("{}", image.error().message);
            return {};
        }
        return createTexture(*image, srgb);
    }
    TextureHandle SceneRenderClient::createTexture(const ImageData &image, bool srgb)
    {
        if (image.width <= 0 || image.height <= 0 || image.channels != 4)
        {
            throw std::invalid_argument("SceneRenderer requires an RGBA image");
        }
        m_textures.push_back(m_device->createTexture(static_cast<uint32_t>(image.width),
                                                     static_cast<uint32_t>(image.height),
                                                     srgb ? rhi::Format::Rgba8Srgb : rhi::Format::Rgba8, image.pixels));
        return {static_cast<uint32_t>(m_textures.size())};
    }
    void SceneRenderClient::releaseMesh(MeshHandle mesh)
    {
        if (mesh && mesh.value <= m_meshes.size())
        {
            m_device->waitIdle();
            m_meshes[mesh.value - 1] = {};
        }
    }
    void SceneRenderClient::releaseTexture(TextureHandle texture)
    {
        if (texture && texture.value <= m_textures.size())
        {
            m_device->waitIdle();
            m_textures[texture.value - 1].reset();
        }
    }
    void SceneRenderClient::beginFrame(const Environment &environment)
    {
        m_frameRequested = true;
        m_environment = environment;
        m_packets.clear();
        m_lists.clear();
        m_selection.clear();
        m_pickingPixels.clear();
        m_inShadow = m_hasShadow = m_selectionRequested = m_pickReady = m_attempted = m_recorded = m_submitted = false;
        m_frame = {};
    }
    void SceneRenderClient::beginShadowPass(const glm::mat4 &light)
    {
        m_light = light;
        m_hasShadow = m_inShadow = true;
    }
    void SceneRenderClient::submit(PassKind pass, Packet &&packet)
    {
        // Keep contiguous ranges so blended overlays retain submission order.
        if (m_lists.empty() || m_lists.back().m_pass != pass)
        {
            m_lists.push_back({pass, m_packets.size(), 0});
        }
        m_packets.push_back(std::move(packet));
        ++m_lists.back().m_count;
    }
    void SceneRenderClient::draw(const MeshDraw &draw)
    {
        Packet packet;
        packet.m_mesh = draw.mesh;
        packet.m_constants.m_model = draw.model;
        packet.m_textures = draw.m_maps;
        packet.m_constants.m_color = {draw.color, 1};
        packet.m_constants.m_material = {draw.material.metallic, draw.material.roughness, 0, 0};
        packet.m_constants.m_material.z = draw.m_maps[static_cast<size_t>(MaterialMap::Normal)] ? 1.0F : 0.0F;
        submitSurface(std::move(packet));
    }
    void SceneRenderClient::draw(const InstancedDraw &draw)
    {
        if (draw.instances.empty())
        {
            return;
        }
        Packet packet;
        packet.m_mesh = draw.mesh;
        packet.m_instances = draw.instances;
        packet.m_constants.m_instanced = 1;
        packet.m_constants.m_color = {draw.color, 1};
        packet.m_constants.m_material = {draw.material.metallic, draw.material.roughness, 0, 0};
        submitSurface(std::move(packet));
    }
    void SceneRenderClient::draw(const TerrainDraw &draw)
    {
        Packet packet;
        packet.m_mesh = draw.mesh;
        packet.m_textures = draw.textures;
        packet.m_requiredTextures = draw.textures.size();
        packet.m_constants.m_material = {draw.material.metallic, draw.material.roughness, 0, 0};
        packet.m_shader = &m_terrainShader;
        submitSurface(std::move(packet));
    }
    void SceneRenderClient::draw(const SkinnedDraw &draw)
    {
        if (!draw.mesh || draw.mesh.value > m_meshes.size() || draw.bones.empty() || draw.bones.size() > 128)
        {
            throw std::runtime_error("Invalid skinned mesh/palette");
        }
        const auto &mesh = m_meshes[draw.mesh.value - 1];
        if (mesh.m_shader->m_layout != Layout::Mesh || mesh.m_maxBone >= static_cast<int>(draw.bones.size()))
        {
            throw std::runtime_error("Invalid skinned mesh/palette");
        }
        for (const auto &bone : draw.bones)
        {
            for (int c = 0; c < 4; ++c)
            {
                for (int r = 0; r < 4; ++r)
                {
                    if (!std::isfinite(bone[c][r]))
                    {
                        throw std::runtime_error("Non-finite bone matrix");
                    }
                }
            }
        }
        Packet packet;
        packet.m_mesh = draw.mesh;
        packet.m_constants.m_model = draw.model;
        packet.m_requiredTextures = draw.textures.size();
        packet.m_constants.m_material = {draw.material.metallic, draw.material.roughness, 0, 0};
        packet.m_bones = draw.bones;
        std::copy(draw.textures.begin(), draw.textures.end(), packet.m_textures.begin());
        packet.m_shader = &m_skinnedShader;
        submitSurface(std::move(packet));
    }
    void SceneRenderClient::draw(const ColliderDraw &draw)
    {
        if (m_inShadow || !draw.mesh || draw.instances.empty())
        {
            return;
        }
        Packet packet;
        packet.m_mesh = draw.mesh;
        packet.m_instances = draw.instances;
        packet.m_constants.m_instanced = 1;
        packet.m_constants.m_color = {draw.color, draw.alpha};
        submit(PassKind::Collider, std::move(packet));
    }
    void SceneRenderClient::draw(const WireframeDraw &draw)
    {
        if (m_inShadow || !draw.mesh)
        {
            return;
        }
        Packet packet;
        packet.m_mesh = draw.mesh;
        packet.m_constants.m_color = {draw.color, draw.alpha};
        submit(PassKind::Wire, std::move(packet));
    }
    void SceneRenderClient::drawSky()
    {
        Packet packet;
        packet.m_shader = &m_skyShader;
        submit(PassKind::Sky, std::move(packet));
    }

    void SceneRenderClient::renderUi(Ui &ui)
    {
        if (!recordScene())
        {
            ui.discardFrame();
            return;
        }
        auto &commands = *m_frame.m_commands;
        rhi::ClearValue clear;
        clear.m_color = {0.08F, 0.08F, 0.08F, 1};
        clear.m_clearColorEnabled = clear.m_clearDepthEnabled = m_viewportSize.has_value();
        commands.transition(*m_frame.m_target->m_colors.front(),
                            m_viewportSize ? rhi::Access::Undefined : rhi::Access::ColorAttachment,
                            rhi::Access::ColorAttachment);
        commands.transition(*m_frame.m_target->m_depth,
                            m_viewportSize ? rhi::Access::Undefined : rhi::Access::DepthAttachment,
                            rhi::Access::DepthAttachment);
        commands.beginRendering(*m_frame.m_target, clear);
        ui.renderFrame();
        commands.endRendering();
        finishFrame();
    }
    bool SceneRenderClient::finishFrame()
    {
        if (!recordScene())
        {
            return false;
        }
        if (!m_submitted)
        {
            m_device->endFrame();
            m_submitted = true;
        }
        if (!m_capture.empty())
        {
            const auto path = std::exchange(m_capture, {});
            if (!capture(path))
            {
                throw std::runtime_error("Capture failed");
            }
        }
        return true;
    }
    void SceneRenderClient::present(Window &window)
    {
        if (!m_frameRequested || finishFrame())
        {
            m_device->present(window);
        }
        m_frameRequested = false;
    }
    bool SceneRenderClient::capture(const std::string &path)
    {
        const auto *color = m_frame.m_target->m_colors.front();
        const auto pixels = m_device->readTexture(*color);
        const auto parent = std::filesystem::path{path}.parent_path();
        if (!parent.empty())
        {
            std::filesystem::create_directories(parent);
        }
        return stbi_write_png(path.c_str(), static_cast<int>(color->m_width), static_cast<int>(color->m_height), 4,
                              pixels.data(), static_cast<int>(color->m_width) * 4) != 0;
    }
    bool SceneRenderClient::saveScreenshot(const std::string &path)
    {
        return finishFrame() && capture(path);
    }

    std::expected<std::unique_ptr<SceneRenderer>, AssetError> createSceneRenderer(RenderBackend backend)
    {
        if (backend != RenderBackend::OpenGL)
        {
            return std::unexpected(AssetError{AssetError::Kind::Unknown, "Vulkan requires a window"});
        }
        return std::unique_ptr<SceneRenderer>{std::make_unique<SceneRenderClient>(rhi::createGlDevice())};
    }
} // namespace engine
