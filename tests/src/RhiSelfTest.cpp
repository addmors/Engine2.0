#include "RhiSelfTest.hpp"
#include "../../engine/src/renderers/clients/SceneRenderClient.hpp"
#include <engine/assets/Image.hpp>
#include <engine/assets/Mesh.hpp>
#include <engine/core/Log.hpp>
#include <cstring>
#include <stdexcept>

namespace selftest {
namespace {
using namespace engine::rhi;
void require(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// No native API imports: scene and editor passes must work through the RHI.
class RecordingDevice final : public Device, public CommandList {
  public:
    void initialize() override {}
    void waitIdle() override {}
    Frame beginFrame() override {
        return {this, &m_surface, 0};
    }
    void endFrame() override {
        ++m_submissions;
    }
    void present(engine::Window &) override {}
    bool flippedViewport() const override {
        return false;
    }
    bool wireframeSupported() const override {
        return true;
    }
    Api api() const override {
        return Api::Vulkan;
    }
    Format surfaceFormat() const override {
        return Format::Rgba8;
    }
    std::unique_ptr<Buffer> createBuffer(size_t size, BufferUsage) override {
        auto out = std::make_unique<Buffer>();
        out->m_size = size;
        return out;
    }
    void write(Buffer &, std::span<const std::byte> data) override {
        m_uploads.emplace_back(data.begin(), data.end());
    }
    std::unique_ptr<Texture> createTexture(uint32_t width, uint32_t height, Format format,
                                           std::span<const uint8_t>) override {
        auto out = std::make_unique<Texture>();
        out->m_width = width;
        out->m_height = height;
        out->m_format = format;
        return out;
    }
    std::unique_ptr<Sampler> createSampler(bool) override {
        return std::make_unique<Sampler>();
    }
    std::unique_ptr<Geometry> createGeometry(std::span<const std::byte>, uint32_t, std::span<const VertexAttribute>,
                                             std::span<const uint32_t> indices) override {
        auto out = std::make_unique<Geometry>();
        out->m_indexCount = static_cast<uint32_t>(indices.size());
        return out;
    }
    std::unique_ptr<Pipeline> createPipeline(const PipelineDesc &) override {
        ++m_pipelineCount;
        return std::make_unique<Pipeline>();
    }
    std::unique_ptr<RenderTarget> createTarget(std::span<const Texture *const> colors, const Texture *depth) override {
        auto out = std::make_unique<RenderTarget>();
        out->m_colors.assign(colors.begin(), colors.end());
        out->m_depth = depth;
        const auto *size = depth ? depth : colors.front();
        out->m_width = size->m_width;
        out->m_height = size->m_height;
        return out;
    }
    std::vector<std::byte> readTexture(const Texture &texture) override {
        ++m_readbacks;
        std::vector<std::byte> out(static_cast<size_t>(texture.m_width) * texture.m_height * 4);
        const uint32_t id = 0xf1234567U;
        std::memcpy(out.data() + (size_t{24} * texture.m_width + 32) * 4, &id, 4);
        return out;
    }
    void transition(const Texture &, Access before, Access after) override {
        ++m_events;
        m_transitions.push_back({before, after});
    }
    void beginRendering(const RenderTarget &target, const ClearValue &) override {
        ++m_events;
        ++m_passes;
        if (!target.m_colors.empty() && target.m_colors.front()->m_format == Format::R32Uint) {
            ++m_integerPasses;
        }
    }
    void endRendering() override {
        ++m_events;
    }
    void bindPipeline(const Pipeline &) override {
        ++m_events;
    }
    void bindGeometry(const Geometry &) override {
        ++m_events;
    }
    void bindResources(const Bindings &) override {
        ++m_events;
    }
    void setConstants(std::span<const std::byte>) override {
        ++m_events;
    }
    void draw(const Draw &draw) override {
        ++m_events;
        ++m_procedural;
        m_lastDraw = draw;
    }
    void drawIndexed(const Draw &draw) override {
        ++m_events;
        ++m_indexed;
        m_lastDraw = draw;
    }
    std::vector<std::pair<Access, Access>> m_transitions;
    std::vector<std::vector<std::byte>> m_uploads;
    unsigned m_events = 0, m_passes = 0, m_integerPasses = 0, m_procedural = 0, m_indexed = 0, m_submissions = 0,
             m_readbacks = 0;
    unsigned m_pipelineCount = 0;
    Draw m_lastDraw;
    RenderTarget m_surface;
};

void testGraph() {
    RecordingDevice device;
    Texture a, b;
    a.m_width = b.m_width = a.m_height = b.m_height = 16;
    const std::array colorsA{&a}, colorsB{&b};
    const auto targetA = device.createTarget(colorsA, nullptr), targetB = device.createTarget(colorsB, nullptr);
    RenderGraph graph;
    graph.import(a, Access::Undefined);
    graph.import(b, Access::Sampled);
    bool duplicateImportRejected = false;
    try { graph.import(a, Access::Sampled); }
    catch (const std::invalid_argument&) { duplicateImportRejected = true; }
    require(duplicateImportRejected, "Duplicate import was not rejected immediately");
    graph.add({"write A", targetA.get(), {{&a, Access::ColorAttachment}}, {}});
    graph.add({"read A, write B", targetB.get(), {{&a, Access::Sampled}, {&b, Access::ColorAttachment}}, {}});
    RasterPass loaded{
        "read A again, load B", targetB.get(), {{&a, Access::Sampled}, {&b, Access::ColorAttachment}}, {}};
    loaded.m_clear.m_clearColorEnabled = false;
    graph.add(std::move(loaded));
    graph.execute(device);
    require(device.m_passes == 3 && device.m_transitions.size() == 4, "Incorrect render graph barriers");
    require(device.m_transitions.back() == std::pair{Access::ColorAttachment, Access::ColorAttachment},
            "Attachment write dependency was omitted");
    RenderGraph undeclared;
    undeclared.import(a, Access::Undefined);
    undeclared.add({"valid first pass", targetA.get(), {{&a, Access::ColorAttachment}}, {}});
    undeclared.add({"undeclared", targetB.get(), {{&b, Access::ColorAttachment}}, {}});
    const auto passesBefore = device.m_passes;
    bool undeclaredRejected = false;
    try { undeclared.execute(device); }
    catch (const std::out_of_range&) { undeclaredRejected = true; }
    require(undeclaredRejected && device.m_passes == passesBefore + 1,
        "Execution must stop at the invalid resource after completing preceding passes");
    Pipeline pipeline;
    Geometry geometry;
    engine::rhi::execute(device, {&pipeline, &geometry, nullptr, {}, {6, 2, 3, -2, 5}});
    require(device.m_lastDraw.m_first == 3 && device.m_lastDraw.m_vertexOffset == -2 &&
                device.m_lastDraw.m_firstInstance == 5 && device.m_lastDraw.m_instances == 2,
            "RHI draw offsets were lost");
    const auto events = device.m_events;
    engine::rhi::execute(device, {});
    require(device.m_events == events, "Empty draw emitted commands");
}

void testCommonRenderer() {
    auto device = std::make_unique<RecordingDevice>();
    auto *recording = device.get();
    engine::SceneRenderClient renderer{std::move(device)};
    require(renderer.init().has_value(), "CPU renderer initialization failed");
    require(recording->m_pipelineCount == 0, "Scene client eagerly created pipelines");
    renderer.setViewportSize(64, 48);
    engine::Mesh mesh;
    mesh.vertices.resize(3);
    mesh.indices = {0, 1, 2};
    mesh.vertices[0].boneIds[0] = 0;
    mesh.vertices[0].boneWeights[0] = 1;
    const auto geometry = renderer.uploadMesh(mesh);
    const engine::ImageData image{1, 1, 4, {255, 255, 255, 255}};
    const auto texture = renderer.createTexture(image, false);
    renderer.beginFrame({});
    renderer.beginMainPass();
    engine::SkinnedDraw draw{geometry, glm::mat4{1}, {texture, texture, texture}, {glm::mat4{1}}};
    draw.bones[0][3][0] = 7;
    renderer.draw(draw);
    draw.bones[0][3][0] = 55;
    renderer.endMainPass();
    renderer.drawSelection({geometry, glm::mat4{1}, 42, true});
    renderer.finishSelection();
    require(renderer.finishFrame(), "CPU renderer did not submit a frame");
    require(recording->m_submissions == 1 && recording->m_integerPasses == 1 && recording->m_procedural == 1 &&
                recording->m_indexed == 2,
            "Scene/picking/highlight did not use the generic RHI");
    require(recording->m_pipelineCount == 3, "Unrequested scene presets were created");
    bool snapshot = false;
    for (const auto &bytes : recording->m_uploads) {
        if (bytes.size() == 2 * sizeof(glm::mat4)) {
            float translation = 0;
            std::memcpy(&translation, bytes.data() + sizeof(glm::mat4) + 12 * sizeof(float), sizeof(float));
            snapshot |= translation == 7;
        }
    }
    require(snapshot, "SceneRenderer retained caller bone storage");
    require(renderer.readPickingId(32, 24) == 0xf1234567U && renderer.readPickingId(32, 24) == 0xf1234567U &&
                renderer.readPickingId(-1, 24) == 0 && recording->m_readbacks == 1,
            "Generic picking readback/cache failed");
}
} // namespace
bool runRhi() {
    try {
        testGraph();
        testCommonRenderer();
        engine::Log::info("RHI CPU selftests passed");
        return true;
    } catch (const std::exception &error) {
        engine::Log::error("RHI CPU selftest: {}", error.what());
        return false;
    }
}
} // namespace selftest
