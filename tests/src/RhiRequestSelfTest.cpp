#include "RhiSelfTest.hpp"
#include <engine/renderers/Renderer.hpp>
#include <engine/renderers/rhi/RenderGraph.hpp>
#include <engine/platform/Window.hpp>
#include <engine/core/Log.hpp>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace selftest {
bool runRhiRequests(engine::Renderer &renderer, engine::Window &window) {
    using namespace engine::rhi;
    try {
        // This client uses no scene adapter, presets, native handles or feature IDs.
        auto texture = renderer.createTexture(32, 32, Format::Rgba8);
        const std::array<const Texture *, 1> colors{texture.get()};
        auto target = renderer.createTarget(colors, nullptr);
        auto depth = renderer.createTexture(4, 4, Format::Depth32);
        auto depthTarget = renderer.createTarget({}, depth.get());
        auto integers = renderer.createTexture(4, 4, Format::R32Uint);
        const std::array<const Texture *, 1> integerColors{integers.get()};
        auto integerTarget = renderer.createTarget(integerColors, nullptr);
        PipelineDesc desc;
        desc.m_vertexShader = "test_raster.vert";
        desc.m_fragmentShader = "test_raster.frag";
        desc.m_depthAttachment = desc.m_depthTest = desc.m_depthWrite = desc.m_cullBack = false;
        desc.m_constantBytes = 4 * sizeof(float);
        auto first = renderer.createPipeline(desc);
        desc.m_blend = true;
        auto second = renderer.createPipeline(desc);
        const std::array<float, 4> red{1, 0, 0, 1}, blue{0, 0, 1, 0.5F};
        const auto frame = renderer.beginFrame();
        if (!frame.m_commands) {
            throw std::runtime_error("No RHI frame for request test");
        }
        RenderGraph graph;
        graph.import(*texture, Access::Undefined);
        graph.add({"client request A",
                   target.get(),
                   {{texture.get(), Access::ColorAttachment}},
                   {{first.get(), nullptr, nullptr, std::as_bytes(std::span{red}), {3}}}});
        RasterPass overlay{"client request B",
                           target.get(),
                           {{texture.get(), Access::ColorAttachment}},
                           {{second.get(), nullptr, nullptr, std::as_bytes(std::span{blue}), {3}}}};
        overlay.m_clear.m_clearColorEnabled = false;
        graph.add(std::move(overlay));
        graph.import(*depth, Access::Undefined);
        RasterPass depthClear{"client depth clear", depthTarget.get(), {{depth.get(), Access::DepthAttachment}}, {}};
        depthClear.m_clear.m_depth = 0.25F;
        graph.add(std::move(depthClear));
        graph.import(*integers, Access::Undefined);
        RasterPass integerClear{
            "client integer clear", integerTarget.get(), {{integers.get(), Access::ColorAttachment}}, {}};
        integerClear.m_clear.m_integerColor[0] = 0xf1234567U;
        graph.add(std::move(integerClear));
        graph.execute(*frame.m_commands);
        renderer.endFrame();
        const auto pixels = renderer.readTexture(*texture);
        const auto depthPixels = renderer.readTexture(*depth);
        const auto integerPixels = renderer.readTexture(*integers);
        renderer.present(window);
        renderer.waitIdle();
        for (size_t i = 0; i < integerPixels.size(); i += sizeof(uint32_t)) {
            uint32_t value = 0;
            std::memcpy(&value, integerPixels.data() + i, sizeof(value));
            if (value != 0xf1234567U) {
                throw std::runtime_error("Generic integer clear/readback failed");
            }
        }
        for (size_t i = 0; i < depthPixels.size(); i += sizeof(float)) {
            float value = 0;
            std::memcpy(&value, depthPixels.data() + i, sizeof(float));
            if (std::abs(value - 0.25F) > 0.00001F) {
                throw std::runtime_error("Generic depth readback failed");
            }
        }
        for (size_t i = 0; i < pixels.size(); i += 4) {
            if (std::abs(std::to_integer<int>(pixels[i]) - 128) > 1 || pixels[i + 1] != std::byte{0} ||
                std::abs(std::to_integer<int>(pixels[i + 2]) - 128) > 1 || pixels[i + 3] != std::byte{255}) {
                throw std::runtime_error("Generic pipeline requests produced incorrect pixels");
            }
        }
        engine::Log::info(
            "RHI client requests passed: dynamic pipelines, constants, attachment load, blending, readback");
        return true;
    } catch (const std::exception &error) {
        engine::Log::error("RHI client requests: {}", error.what());
        return false;
    }
}
bool runRhiGpu(bool gl) {
    engine::WindowDesc desc;
    desc.width = desc.height = 64;
    desc.title = "RHI client requests";
    desc.api = gl ? engine::WindowApi::OpenGL : engine::WindowApi::Vulkan;
    engine::Window window{desc};
    auto renderer = engine::createRenderer(gl ? engine::rhi::Api::OpenGL : engine::rhi::Api::Vulkan, window);
    renderer->initialize();
    return runRhiRequests(*renderer, window);
}
} // namespace selftest
