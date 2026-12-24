#include "SceneRenderClient.hpp"
#include "engine/renderers/clients/ScenePresets.hpp"
#include "engine/renderers/clients/MeshVertexLayout.hpp"
#include <algorithm>
#include <stdexcept>

namespace engine
{
    void SceneRenderClient::prepareFrame(FrameStorage &storage)
    {
        using namespace rhi;
        if (!m_sampler)
        {
            m_sampler = m_device->createSampler();
        }
        if (!m_shadowSampler)
        {
            m_shadowSampler = m_device->createSampler(true);
        }
        if (!m_white)
        {
            const std::array<uint8_t, 4> white{255, 255, 255, 255};
            m_white = m_device->createTexture(1, 1, Format::Rgba8, white);
        }
        if (!storage.m_uniform)
        {
            storage.m_uniform = m_device->createBuffer(sizeof(SceneUniform), BufferUsage::Uniform);
        }
        if (m_hasShadow && !storage.m_shadow)
        {
            storage.m_shadow = m_device->createTexture(4096, 4096, Format::Depth32);
            storage.m_shadowTarget = m_device->createTarget({}, storage.m_shadow.get());
        }
        if (!m_hasShadow && !m_defaultDepth)
        {
            m_defaultDepth = m_device->createTexture(1, 1, Format::Depth32);
            m_defaultDepthTarget = m_device->createTarget({}, m_defaultDepth.get());
        }
        const auto *depth = m_hasShadow ? storage.m_shadow.get() : m_defaultDepth.get();
        glm::mat4 clip{1};
        clip[1][1] = m_device->flippedViewport() ? 1.0F : -1.0F;
        clip[2][2] = clip[3][2] = 0.5F;
        const auto vp = clip * m_environment.projection * m_environment.view;
        const SceneUniform uniform{vp,
                                   {m_environment.cameraPosition, 1},
                                   {m_environment.sunDirection, 0},
                                   {m_environment.sunColor, 0},
                                   {m_environment.ambient, 0},
                                   clip * m_light,
                                   {m_hasShadow ? 1.0F : 0.0F, 1.0F / 4096.0F, 0, 0},
                                   glm::inverse(vp)};
        m_device->write(*storage.m_uniform, std::as_bytes(std::span{&uniform, 1}));
        std::vector<glm::mat4> matrices{glm::mat4{1}};
        for (auto &packet : m_packets)
        {
            if (packet.m_technique != Technique::Sky && (!packet.m_mesh || packet.m_mesh.value > m_meshes.size() ||
                                                         !m_meshes[packet.m_mesh.value - 1].m_geometry))
            {
                throw std::invalid_argument("Invalid mesh handle");
            }
            packet.m_firstInstance = static_cast<uint32_t>(matrices.size());
            matrices.insert(matrices.end(), packet.m_instances.begin(), packet.m_instances.end());
            packet.m_constants.m_boneOffset = static_cast<uint32_t>(matrices.size());
            matrices.insert(matrices.end(), packet.m_bones.begin(), packet.m_bones.end());
        }
        const auto bytes = std::as_bytes(std::span{matrices});
        if (!storage.m_matrices || storage.m_matrices->m_size < bytes.size())
        {
            storage.m_matrices = m_device->createBuffer(bytes.size(), BufferUsage::Storage);
        }
        m_device->write(*storage.m_matrices, bytes);
        for (auto &packet : m_packets)
        {
            packet.m_bindings.m_buffers = {{0, storage.m_uniform.get()}, {3, storage.m_matrices.get()}};
            std::vector<const Texture *> textures;
            for (size_t i = 0; i < packet.m_textures.size(); ++i)
            {
                const auto handle = packet.m_textures[i].value;
                const bool required = i < packet.m_requiredTextures;
                if ((required && !handle) || handle > m_textures.size() || (handle && !m_textures[handle - 1]))
                {
                    throw std::invalid_argument("Invalid texture handle");
                }
                textures.push_back(handle ? m_textures[handle - 1].get() : m_white.get());
            }
            packet.m_bindings.m_textures = {{1, std::move(textures), m_sampler.get()}, {2, {depth}, m_shadowSampler.get()}};
        }
    }

    void SceneRenderClient::deformMeshes(FrameStorage &storage)
    {
        using namespace rhi;
        std::vector<const Packet *> dispatched;
        auto &commands = *m_frame.m_commands;
        for (auto &packet : m_packets)
        {
            if (packet.m_bones.empty())
            {
                continue;
            }
            // Shadow and color packets can reference the same mesh and pose.
            const auto previous = std::ranges::find_if(dispatched, [&](const Packet *candidate) {
                return candidate->m_mesh.value == packet.m_mesh.value && candidate->m_bones == packet.m_bones;
            });
            if (previous != dispatched.end())
            {
                packet.m_deformedVertices = (*previous)->m_deformedVertices;
                continue;
            }
            if (!m_skinningPipeline)
            {
                PipelineDesc desc;
                desc.m_computeShader = "skinning.comp";
                desc.m_bindings = {{0, BindingType::Storage}, {1, BindingType::Storage}, {2, BindingType::Storage}};
                desc.m_constantBytes = 2 * sizeof(uint32_t);
                m_skinningPipeline = m_device->createPipeline(desc);
            }
            const auto &mesh = m_meshes[packet.m_mesh.value - 1];
            const auto *source = mesh.m_geometry->m_vertexStorage;
            if (!source)
            {
                throw std::runtime_error("Skinned mesh exceeds the Vulkan storage buffer range");
            }
            const auto bytes = size_t{mesh.m_vertexCount} * sizeof(DeformedVertex);
            const auto slot = dispatched.size();
            if (slot == storage.m_deformedVertices.size())
            {
                storage.m_deformedVertices.emplace_back();
            }
            auto &output = storage.m_deformedVertices[slot];
            if (!output || output->m_size < bytes)
            {
                output = m_device->createBuffer(bytes, BufferUsage::StorageVertex);
            }
            packet.m_deformedVertices = output.get();
            const Bindings bindings{{{0, source}, {1, storage.m_matrices.get()}, {2, output.get()}}, {}};
            const std::array constants{mesh.m_vertexCount, packet.m_constants.m_boneOffset};
            constexpr uint32_t workgroupSize = 64;
            constexpr uint32_t maxGroupsX = 65535;
            const auto groups = (mesh.m_vertexCount - 1) / workgroupSize + 1;
            commands.dispatch(*m_skinningPipeline, bindings, std::as_bytes(std::span{constants}),
                              std::min(groups, maxGroupsX), (groups - 1) / maxGroupsX + 1);
            dispatched.push_back(&packet);
        }
        for (const auto *packet : dispatched)
        {
            commands.computeToVertex(*packet->m_deformedVertices);
        }
    }

    void SceneRenderClient::addScenePasses(rhi::RenderGraph &graph, const rhi::RenderTarget &target,
                                           FrameStorage &storage)
    {
        using namespace rhi;
        const auto *shadow = m_hasShadow ? storage.m_shadow.get() : m_defaultDepth.get();
        const auto *shadowTarget = m_hasShadow ? storage.m_shadowTarget.get() : m_defaultDepthTarget.get();
        const bool initializeDepth = m_hasShadow || !m_defaultDepthInitialized;
        graph.import(*shadow, initializeDepth ? Access::Undefined : Access::Sampled);
        graph.import(*target.m_colors.front(), Access::Undefined);
        graph.import(*target.m_depth, Access::Undefined);
        RasterPass shadows{
            m_hasShadow ? "Shadows" : "Default depth", shadowTarget, {{shadow, Access::DepthAttachment}}, {}};
        std::vector<RasterPass> passes;
        Technique previous = Technique::Opaque;
        for (const auto &packet : m_packets)
        {
            const Pipeline *pipeline = nullptr;
            const char *name = "Opaque";
            auto passTechnique = packet.m_technique;
            const auto *mesh = packet.m_technique == Technique::Sky ? nullptr : &m_meshes[packet.m_mesh.value - 1];
            const bool terrainPass = packet.m_technique == Technique::Terrain || packet.m_technique == Technique::TerrainShadow;
            if (mesh && packet.m_technique != Technique::Wire && mesh->m_terrain != terrainPass)
            {
                throw std::invalid_argument("Mesh vertex format does not match the draw");
            }
            switch (packet.m_technique)
            {
            case Technique::Shadow:
                pipeline = packet.m_bones.empty() ? &shadowPipeline() : &skinnedShadowPipeline();
                break;
            case Technique::TerrainShadow:
                pipeline = &terrainShadowPipeline();
                passTechnique = Technique::Shadow;
                break;
            case Technique::Sky:
                pipeline = &skyPipeline();
                name = "Sky";
                break;
            case Technique::Collider:
                pipeline = &colliderPipeline();
                name = "Colliders";
                break;
            case Technique::Wire:
                pipeline = mesh->m_terrain ? &terrainWirePipeline() : &wirePipeline();
                name = "Wireframe";
                break;
            case Technique::Opaque:
                pipeline = &opaquePipeline();
                break;
            case Technique::Terrain:
                pipeline = &terrainPipeline();
                passTechnique = Technique::Opaque;
                break;
            case Technique::Skinned:
                pipeline = &skinnedPipeline();
                passTechnique = Technique::Opaque;
                break;
            }
            DrawCommand draw;
            draw.m_pipeline = pipeline;
            draw.m_bindings = &packet.m_bindings;
            draw.m_vertices = packet.m_deformedVertices;
            if (!mesh)
            {
                draw.m_draw.m_count = 3;
            }
            else
            {
                draw.m_geometry =
                    packet.m_technique == Technique::Wire && mesh->m_lines ? mesh->m_lines.get() : mesh->m_geometry.get();
                draw.m_constants = std::as_bytes(std::span{&packet.m_constants, 1});
                draw.m_draw = {draw.m_geometry->m_indexCount,
                               packet.m_constants.m_instanced ? static_cast<uint32_t>(packet.m_instances.size()) : 1, 0, 0,
                               packet.m_constants.m_instanced ? packet.m_firstInstance : 0};
            }
            if (passTechnique == Technique::Shadow)
            {
                shadows.m_draws.push_back(draw);
                continue;
            }
            if (passes.empty() || passTechnique != previous)
            {
                RasterPass pass{name,
                                &target,
                                {{shadow, Access::Sampled},
                                 {target.m_colors.front(), Access::ColorAttachment},
                                 {target.m_depth, Access::DepthAttachment}},
                                {}};
                pass.m_clear.m_clearColorEnabled = pass.m_clear.m_clearDepthEnabled = passes.empty();
                passes.push_back(std::move(pass));
            }
            passes.back().m_draws.push_back(draw);
            previous = passTechnique;
        }
        if (passes.empty())
        {
            passes.push_back({"Clear scene",
                              &target,
                              {{shadow, Access::Sampled},
                               {target.m_colors.front(), Access::ColorAttachment},
                               {target.m_depth, Access::DepthAttachment}},
                              {}});
        }
        if (initializeDepth)
        {
            graph.add(std::move(shadows));
        }
        for (auto &pass : passes)
        {
            graph.add(std::move(pass));
        }
    }

    bool SceneRenderClient::recordScene()
    {
        if (m_recorded)
        {
            return true;
        }
        if (m_attempted)
        {
            return false;
        }
        m_attempted = true;
        m_frame = m_device->beginFrame();
        if (!m_frame.m_commands)
        {
            return false;
        }
        if (m_viewportSize && !m_viewTarget)
        {
            m_recorded = true;
            return true;
        }
        auto &storage = m_storage[m_frame.m_index];
        if (m_retireStorage)
        {
            m_retireStorage = false;
            if (storage.m_matrices)
            {
                storage.m_matrices.reset();
                ++m_retiredBuffers;
            }
        }
        prepareFrame(storage);
        const auto &target = m_viewTarget ? *m_viewTarget : *m_frame.m_target;
        rhi::RenderGraph graph;
        if (m_device->supportsCompute())
        {
            deformMeshes(storage);
        }
        addScenePasses(graph, target, storage);
        const auto *activeDepth = m_hasShadow ? storage.m_shadow.get() : m_defaultDepth.get();
        const rhi::Bindings sceneBindings{
            {{0, storage.m_uniform.get()}, {3, storage.m_matrices.get()}},
            {{1, {m_white.get(), m_white.get(), m_white.get(), m_white.get(), m_white.get()}, m_sampler.get()},
             {2, {activeDepth}, m_shadowSampler.get()}}};
        std::vector<DrawConstants> selectionConstants;
        const std::array<int32_t, 2> channels{1, 0};
        // Selection target creation precedes construction of its resource bindings.
        if (m_viewTarget && m_selectionRequested)
        {
            if (!m_pickTarget)
            {
                const auto w = static_cast<uint32_t>(m_viewportSize->x), h = static_cast<uint32_t>(m_viewportSize->y);
                m_pickColor = m_device->createTexture(w, h, rhi::Format::R32Uint);
                m_pickMask = m_device->createTexture(w, h, rhi::Format::Rgba32Float);
                m_pickDepth = m_device->createTexture(w, h, rhi::Format::Depth32);
                const std::array colors{m_pickColor.get(), m_pickMask.get()};
                m_pickTarget = m_device->createTarget(colors, m_pickDepth.get());
            }
            const rhi::Bindings highlightBindings{{}, {{0, {m_pickMask.get()}, m_sampler.get()}}};
            addSelectionPasses(graph, target, sceneBindings, selectionConstants, channels, highlightBindings);
            graph.execute(*m_frame.m_commands);
            m_pickReady = true;
        }
        else
        {
            graph.execute(*m_frame.m_commands);
        }
        if (m_viewTarget)
        {
            m_frame.m_commands->transition(*m_viewColor, rhi::Access::ColorAttachment, rhi::Access::Sampled);
        }
        if (!m_hasShadow)
        {
            m_defaultDepthInitialized = true;
        }
        m_recorded = true;
        return true;
    }
} // namespace engine
