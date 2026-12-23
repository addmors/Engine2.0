#ifndef GLEW_STATIC
#define GLEW_STATIC
#endif

#include <algorithm>
#include <stdexcept>
#include "engine/renderers/Renderer.hpp"
#include "engine/ui/Ui.hpp"
#include "engine/platform/Window.hpp"

#include "engine/renderers/gl/GlRenderer.hpp"

#include <array>
#include <format>
#include <utility>

#include <GL/glew.h>

#include "engine/core/Log.hpp"

#ifndef CANDY_SHADERS_DIR
#define CANDY_SHADERS_DIR "shaders/gl"
#endif

namespace engine {

namespace {

void GLAPIENTRY glDebugCallback(GLenum, GLenum, GLuint id, GLenum severity, GLsizei, const GLchar* message,
    const void*)
{
    if (id == 131185) {
        return; // buffer usage notifications
    }
    switch (severity) {
    case GL_DEBUG_SEVERITY_HIGH:
        Log::error("GL [{}] {}", id, message);
        break;
    case GL_DEBUG_SEVERITY_MEDIUM:
        Log::warn("GL [{}] {}", id, message);
        break;
    default:
        break;
    }
}

} // namespace

std::expected<void, AssetError> GlRenderer::init()
{
    glewExperimental = GL_TRUE;
    if (const GLenum err = glewInit(); err != GLEW_OK) {
        return std::unexpected(AssetError{AssetError::Kind::Unknown,
            std::format("glewInit failed: {}", reinterpret_cast<const char*>(glewGetErrorString(err)))});
    }
    glGetError(); // glewInit may leave a benign error flag

    glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    glDebugMessageCallback(glDebugCallback, nullptr);

    // Shared UBOs ------------------------------------------------------------
    // CameraBlock (binding 0) and LightBlock (binding 3) are separate buffers:
    // a shared buffer would need the light range at offset 144, which breaks
    // GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT (typically 256).
    glCreateBuffers(1, &m_cameraUbo);
    glNamedBufferData(m_cameraUbo, 144, nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, m_cameraUbo);

    glCreateBuffers(1, &m_lightUbo);
    glNamedBufferData(m_lightUbo, 48, nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 3, m_lightUbo);

    glCreateBuffers(1, &m_modelUbo);
    glNamedBufferData(m_modelUbo, 2 * sizeof(glm::mat4), nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 1, m_modelUbo);

    glCreateBuffers(1, &m_bonesUbo);
    glNamedBufferData(m_bonesUbo, m_maxBones * sizeof(glm::mat4), nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 2, m_bonesUbo);
    {
        std::vector<glm::mat4> identity(static_cast<size_t>(m_maxBones), glm::mat4{1.0F});
        glNamedBufferSubData(m_bonesUbo, 0, sizeof(glm::mat4) * m_maxBones, identity.data());
    }

    glCreateBuffers(1, &m_instancesUbo);
    glNamedBufferData(m_instancesUbo, m_maxInstances * sizeof(glm::mat4), nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 4, m_instancesUbo);
    {
        const glm::mat4 identity{1.0F};
        glNamedBufferSubData(m_instancesUbo, 0, sizeof(glm::mat4), &identity);
    }

    glCreateBuffers(1, &m_shadowUbo);
    glNamedBufferData(m_shadowUbo, sizeof(glm::mat4) + sizeof(glm::vec4), nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 5, m_shadowUbo);

    return initFramebuffersAndPrograms();
}

std::expected<void, AssetError> GlRenderer::initFramebuffersAndPrograms()
{
    // Shadow framebuffer -------------------------------------------------------
    glCreateFramebuffers(1, &m_shadowFbo);
    glCreateTextures(GL_TEXTURE_2D, 1, &m_shadowDepthTexture);
    glTextureStorage2D(m_shadowDepthTexture, 1, GL_DEPTH_COMPONENT32F, m_shadowMapSize, m_shadowMapSize);
    glTextureParameteri(m_shadowDepthTexture, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(m_shadowDepthTexture, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(m_shadowDepthTexture, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTextureParameteri(m_shadowDepthTexture, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glTextureParameteri(m_shadowDepthTexture, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTextureParameteri(m_shadowDepthTexture, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    constexpr float border[4] = {1.0F, 1.0F, 1.0F, 1.0F};
    glTextureParameterfv(m_shadowDepthTexture, GL_TEXTURE_BORDER_COLOR, border);
    glNamedFramebufferTexture(m_shadowFbo, GL_DEPTH_ATTACHMENT, m_shadowDepthTexture, 0);
    glNamedFramebufferDrawBuffer(m_shadowFbo, GL_NONE);
    glNamedFramebufferReadBuffer(m_shadowFbo, GL_NONE);

    glCreateVertexArrays(1, &m_emptyVao); // for the fullscreen sky triangle

    // Programs ------------------------------------------------------------------
    auto shadow = GlProgram::createFromFile(CANDY_SHADERS_DIR "/shadow.vert", CANDY_SHADERS_DIR "/shadow.frag");
    if (!shadow) {
        return std::unexpected(std::move(shadow).error());
    }
    auto terrain = GlProgram::createFromFile(CANDY_SHADERS_DIR "/terrain.vert", CANDY_SHADERS_DIR "/terrain.frag");
    if (!terrain) {
        return std::unexpected(std::move(terrain).error());
    }
    auto skinned = GlProgram::createFromFile(CANDY_SHADERS_DIR "/skinned.vert", CANDY_SHADERS_DIR "/skinned.frag");
    if (!skinned) {
        return std::unexpected(std::move(skinned).error());
    }
    auto simple = GlProgram::createFromFile(CANDY_SHADERS_DIR "/skinned.vert", CANDY_SHADERS_DIR "/simple.frag");
    if (!simple) {
        return std::unexpected(std::move(simple).error());
    }
    auto sky = GlProgram::createFromFile(CANDY_SHADERS_DIR "/sky.vert", CANDY_SHADERS_DIR "/sky.frag");
    if (!sky) {
        return std::unexpected(std::move(sky).error());
    }
    auto debugSolid = GlProgram::createFromFile(CANDY_SHADERS_DIR "/skinned.vert", CANDY_SHADERS_DIR "/debug.frag");
    if (!debugSolid) {
        return std::unexpected(std::move(debugSolid).error());
    }
    auto debugWire = GlProgram::createFromFile(CANDY_SHADERS_DIR "/terrain.vert", CANDY_SHADERS_DIR "/debug.frag");
    if (!debugWire) {
        return std::unexpected(std::move(debugWire).error());
    }
    m_programs.shadow = std::move(*shadow);
    m_programs.terrain = std::move(*terrain);
    m_programs.skinned = std::move(*skinned);
    m_programs.simple = std::move(*simple);
    m_programs.sky = std::move(*sky);
    m_programs.debugSolid = std::move(*debugSolid);
    m_programs.debugWire = std::move(*debugWire);

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);

    Log::info("OpenGL renderer initialized: {}", reinterpret_cast<const char*>(glGetString(GL_VERSION)));
    return {};
}

void GlRenderer::resize(int width, int height)
{
    m_width = width;
    m_height = height;
}

void GlRenderer::releaseMesh(uint32_t mesh)
{
    if (mesh && mesh <= m_meshes.size()) { m_meshes[mesh - 1] = GlMesh{}; }
}
void GlRenderer::releaseTexture(uint32_t texture)
{
    if (texture && texture <= m_textures.size()) { m_textures[texture - 1] = GlTexture{}; }
}
uint32_t GlRenderer::uploadMesh(const Mesh& mesh)
{
    m_meshes.emplace_back(GlMesh::create(mesh));
    return static_cast<uint32_t>(m_meshes.size());
}

uint32_t GlRenderer::createTextureFromFile(const std::string& path, bool srgb)
{
    auto texture = GlTexture::createFromFile(path, srgb);
    if (!texture) {
        Log::error("texture failed: {}", texture.error().message);
        return 0;
    }
    m_textures.emplace_back(std::move(*texture));
    return static_cast<uint32_t>(m_textures.size());
}

uint32_t GlRenderer::createTexture(const ImageData& image, bool srgb)
{
    auto texture = GlTexture::createFromImage(image, srgb);
    if (!texture) {
        Log::error("texture failed: {}", texture.error().message);
        return 0;
    }
    m_textures.emplace_back(std::move(*texture));
    return static_cast<uint32_t>(m_textures.size());
}

void GlRenderer::setBonePalette(std::span<const glm::mat4> palette)
{
    if (palette.empty() || palette.size() > static_cast<size_t>(m_maxBones)) {
        return;
    }
    glNamedBufferSubData(m_bonesUbo, 0, static_cast<GLsizeiptr>(palette.size() * sizeof(glm::mat4)),
        palette.data());
}

void GlRenderer::uploadEnvironment(const Environment& e)
{
    m_lastView = e.view;
    m_lastProjection = e.projection;

    const std::array<glm::mat4, 2> viewProjection = {e.view, e.projection};
    glNamedBufferSubData(m_cameraUbo, 0, 128, viewProjection.data());
    const glm::vec4 cameraPosition{e.cameraPosition, 1.0F};
    glNamedBufferSubData(m_cameraUbo, 128, 16, &cameraPosition);

    struct LightStd140 {
        glm::vec4 sunDirection;
        glm::vec4 sunColor;
        glm::vec4 ambient;
    };
    static_assert(sizeof(LightStd140) == 48);
    const LightStd140 light{glm::vec4{glm::normalize(e.sunDirection), 0.0F},
        glm::vec4{e.sunColor, 1.0F}, glm::vec4{e.ambient, 1.0F}};
    glNamedBufferSubData(m_lightUbo, 0, 48, &light);
}

void GlRenderer::uploadModelMatrix(const glm::mat4& model)
{
    const glm::mat4 normalMatrix = glm::transpose(glm::inverse(model));
    const std::array<glm::mat4, 2> both = {model, normalMatrix};
    glNamedBufferSubData(m_modelUbo, 0, sizeof(both), both.data());
}

void GlRenderer::resetInstanceZero()
{
    const glm::mat4 identity{1.0F};
    glNamedBufferSubData(m_instancesUbo, 0, sizeof(glm::mat4), &identity);
}

void GlRenderer::beginShadowPass(const glm::mat4& lightViewProjection)
{
    m_inShadowPass = true;
    resetInstanceZero();
    struct ShadowStd140 {
        glm::mat4 lightViewProjection;
        glm::vec4 params;
    };
    const ShadowStd140 shadow{lightViewProjection, glm::vec4{1.0F, 1.0F / static_cast<float>(m_shadowMapSize),
                                                             0.0F, 0.0F}};
    glNamedBufferSubData(m_shadowUbo, 0, sizeof(ShadowStd140), &shadow);

    m_programs.shadow.use();
    glBindFramebuffer(GL_FRAMEBUFFER, m_shadowFbo);
    glViewport(0, 0, m_shadowMapSize, m_shadowMapSize);
    glClear(GL_DEPTH_BUFFER_BIT);
    glDisable(GL_CULL_FACE); // Thin surfaces and the avatar cast from both sides.
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.75F, 1.0F);
}

void GlRenderer::endShadowPass()
{
    m_inShadowPass = false;
    glDisable(GL_POLYGON_OFFSET_FILL);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void GlRenderer::beginFrame(const Environment& environment)
{
    uploadEnvironment(environment);
    glViewport(0, 0, m_width, m_height);
    glClearColor(0.18F, 0.30F, 0.48F, 1.0F);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    bindCommonState();
}

void GlRenderer::finishFrame() {}

void GlRenderer::bindCommonState()
{
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
}

void GlRenderer::drawMesh(uint32_t mesh, const glm::mat4& model, const glm::vec3& color, PbrMaterial material)
{
    if (mesh == 0 || mesh > m_meshes.size() || !m_meshes[mesh - 1].valid()) {
        return;
    }
    uploadModelMatrix(model);

    if (m_inShadowPass) {
        m_programs.shadow.use();
        resetInstanceZero();
    } else {
        m_programs.simple.use();
        m_programs.simple.setFloat("uMetallic", material.metallic);
        m_programs.simple.setFloat("uRoughness", material.roughness);
        m_programs.simple.setVec3("uColor", color);
        resetInstanceZero();
    }
    m_meshes[mesh - 1].draw();
}

void GlRenderer::drawTerrain(uint32_t mesh, std::span<const uint32_t, 5> textures, PbrMaterial material)
{
    if (mesh == 0 || mesh > m_meshes.size() || !m_meshes[mesh - 1].valid()) {
        return;
    }
    uploadModelMatrix(glm::mat4{1.0F});
    resetInstanceZero();

    if (m_inShadowPass) {
        m_programs.shadow.use();
    } else {
        m_programs.terrain.use();
        m_programs.terrain.setFloat("uMetallic", material.metallic);
        m_programs.terrain.setFloat("uRoughness", material.roughness);
        for (size_t i = 0; i < textures.size(); ++i) {
            if (textures[i] != 0 && textures[i] <= m_textures.size()) {
                glBindTextureUnit(static_cast<GLuint>(i), m_textures[textures[i] - 1].handle());
            }
        }
        glBindTextureUnit(8, m_shadowDepthTexture);
    }
    m_meshes[mesh - 1].draw();
}

void GlRenderer::drawSkinned(uint32_t mesh, const glm::mat4& model, const uint32_t textures[3], PbrMaterial material)
{
    if (mesh == 0 || mesh > m_meshes.size() || !m_meshes[mesh - 1].valid()) {
        return;
    }
    uploadModelMatrix(model);
    resetInstanceZero(); // skinned.vert consumes instances[0]; non-instanced = identity

    if (m_inShadowPass) {
        m_programs.shadow.use();
    } else {
        m_programs.skinned.use();
        m_programs.skinned.setFloat("uMetallic", material.metallic);
        m_programs.skinned.setFloat("uRoughness", material.roughness);
        for (size_t i = 0; i < 3; ++i) {
            if (textures[i] != 0 && textures[i] <= m_textures.size()) {
                glBindTextureUnit(static_cast<GLuint>(i), m_textures[textures[i] - 1].handle());
            }
        }
        glBindTextureUnit(8, m_shadowDepthTexture);
    }
    m_meshes[mesh - 1].draw();
}

void GlRenderer::drawInstanced(uint32_t mesh, std::span<const glm::mat4> instances, const glm::vec3& color, PbrMaterial material)
{
    if (mesh == 0 || mesh > m_meshes.size() || !m_meshes[mesh - 1].valid() || instances.empty()) {
        return;
    }
    uploadModelMatrix(glm::mat4{1.0F});

    if (m_inShadowPass) {
        m_programs.shadow.use();
    } else {
        m_programs.simple.use();
        m_programs.simple.setFloat("uMetallic", material.metallic);
        m_programs.simple.setFloat("uRoughness", material.roughness);
        m_programs.simple.setVec3("uColor", color);
        glBindTextureUnit(8, m_shadowDepthTexture);
    }

    // The instance UBO holds maxInstances matrices. Larger batches are split
    // into chunks instead of being silently clipped â€” the prop pile grows
    // without bound as the player keeps spawning.
    constexpr size_t chunk = static_cast<size_t>(m_maxInstances);
    for (size_t offset = 0; offset < instances.size(); offset += chunk) {
        const size_t count = std::min(chunk, instances.size() - offset);
        glNamedBufferSubData(m_instancesUbo, 0, static_cast<GLsizeiptr>(count * sizeof(glm::mat4)),
            instances.data() + offset);
        m_meshes[mesh - 1].drawInstanced(static_cast<unsigned int>(count));
    }
}

// Debug overlays: x-ray collider solids over the lit scene. Same instancing
// path as drawInstanced, but unlit, alpha-blended and depth-test OFF â€” the
// overlay must stay visible exactly where it differs from the visuals.
void GlRenderer::drawColliders(uint32_t mesh, std::span<const glm::mat4> instances,
    const glm::vec3& color, float alpha)
{
    if (mesh == 0 || mesh > m_meshes.size() || !m_meshes[mesh - 1].valid() || instances.empty() || m_inShadowPass) {
        return;
    }
    uploadModelMatrix(glm::mat4{1.0F});

    m_programs.debugSolid.use();
    m_programs.debugSolid.setVec3("uColor", color);
    m_programs.debugSolid.setFloat("uAlpha", alpha);

    glDisable(GL_DEPTH_TEST); // x-ray: visible through the visuals
    glEnable(GL_BLEND);
    // Compose coverage separately so an opaque scene stays opaque in a UI texture.
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    constexpr size_t chunk = static_cast<size_t>(m_maxInstances);
    for (size_t offset = 0; offset < instances.size(); offset += chunk) {
        const size_t count = std::min(chunk, instances.size() - offset);
        glNamedBufferSubData(m_instancesUbo, 0, static_cast<GLsizeiptr>(count * sizeof(glm::mat4)),
            instances.data() + offset);
        m_meshes[mesh - 1].drawInstanced(static_cast<unsigned int>(count));
    }
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}

// Debug overlay: the heightfield collider as a wireframe over the lit
// terrain â€” the direct view of the mesh-vs-collider agreement.
void GlRenderer::drawTerrainWireframe(uint32_t mesh, const glm::vec3& color, float alpha)
{
    if (mesh == 0 || mesh > m_meshes.size() || !m_meshes[mesh - 1].valid() || m_inShadowPass) {
        return;
    }
    // Wireframe packets must not inherit a preceding draw's transforms.
    uploadModelMatrix(glm::mat4{1.0F});
    resetInstanceZero();
    m_programs.debugWire.use();
    m_programs.debugWire.setVec3("uColor", color);
    m_programs.debugWire.setFloat("uAlpha", alpha);

    glDepthMask(GL_FALSE); // lines only, scene underneath stays untouched
    glEnable(GL_BLEND);
    // Compose coverage separately so an opaque scene stays opaque in a UI texture.
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    m_meshes[mesh - 1].draw();
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
}

void GlRenderer::drawSky()
{
    m_programs.sky.use();
    m_programs.sky.setMat4("uInverseViewProjection", glm::inverse(m_lastProjection * m_lastView));

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glBindVertexArray(m_emptyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
}

} // namespace engine

namespace engine {

GlRenderer::~GlRenderer()
{
    const std::array<unsigned int, 6> buffers{
        m_cameraUbo, m_lightUbo, m_modelUbo, m_bonesUbo, m_instancesUbo, m_shadowUbo};
    for (const auto buffer : buffers) {
        if (buffer != 0) {
            glDeleteBuffers(1, &buffer);
        }
    }
    if (m_shadowFbo != 0) {
        glDeleteFramebuffers(1, &m_shadowFbo);
    }
    if (m_shadowDepthTexture != 0) {
        glDeleteTextures(1, &m_shadowDepthTexture);
    }
    if (m_emptyVao != 0) {
        glDeleteVertexArrays(1, &m_emptyVao);
    }
}

namespace {

// OpenGL consumes CPU packets synchronously; no references escape draw().
class GlBackend final : public Renderer {
public:
    std::expected<void, AssetError> init() override { return m_gl.init(); }
    ~GlBackend() override { releaseViewport(); if (m_compositeVao) { glDeleteVertexArrays(1, &m_compositeVao); } }
    void resize(int width, int height) override {
        m_windowWidth = width; m_windowHeight = height;
        if (!m_editor) { m_gl.resize(width, height); }
    }
    void setViewportSize(int width, int height) override {
        m_editor = true;
        width = std::max(0, width); height = std::max(0, height);
        if (width == m_targetWidth && height == m_targetHeight) { return; }
        releaseViewport();
        m_targetWidth = width; m_targetHeight = height;
        if (!width || !height) { return; }
        glCreateFramebuffers(1, &m_viewportFbo);
        glCreateTextures(GL_TEXTURE_2D, 1, &m_viewportColor);
        glTextureStorage2D(m_viewportColor, 1, GL_RGBA8, width, height);
        glTextureParameteri(m_viewportColor, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTextureParameteri(m_viewportColor, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTextureParameteri(m_viewportColor, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTextureParameteri(m_viewportColor, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glCreateRenderbuffers(1, &m_viewportDepth);
        glNamedRenderbufferStorage(m_viewportDepth, GL_DEPTH_COMPONENT24, width, height);
        glNamedFramebufferTexture(m_viewportFbo, GL_COLOR_ATTACHMENT0, m_viewportColor, 0);
        glNamedFramebufferRenderbuffer(m_viewportFbo, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_viewportDepth);
        if (glCheckNamedFramebufferStatus(m_viewportFbo, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            releaseViewport(); throw std::runtime_error("Editor viewport framebuffer is incomplete");
        }
    }
    uint32_t readPickingId(int x, int y) override {
        if (!m_pickValid || x < 0 || y < 0 || x >= m_targetWidth || y >= m_targetHeight) { return 0; }
        GLint previous; glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, m_pickFbo);
        uint32_t id = 0;
        glReadPixels(x, m_targetHeight - 1 - y, 1, 1, GL_RED_INTEGER, GL_UNSIGNED_INT, &id);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previous));
        return id;
    }
    void drawSelection(const SelectionDraw& packet) override { m_selection.push_back(packet); }
    void finishSelection() override {
        if (!m_viewportFbo) { return; }
        if (!m_editorPick.handle()) {
            auto pick = GlProgram::createFromFile(CANDY_SHADERS_DIR "/editor.vert", CANDY_SHADERS_DIR "/editor_pick.frag");
            auto outline = GlProgram::createFromFile(CANDY_SHADERS_DIR "/editor_composite.vert", CANDY_SHADERS_DIR "/editor_outline.frag");
            if (!pick || !outline) { throw std::runtime_error("Editor selection shader compilation failed"); }
            m_editorPick = std::move(*pick); m_editorOutline = std::move(*outline);
        }
        if (!m_pickFbo) {
            glCreateFramebuffers(1, &m_pickFbo);
            glCreateTextures(GL_TEXTURE_2D, 1, &m_pickColor);
            glTextureStorage2D(m_pickColor, 1, GL_R32UI, m_targetWidth, m_targetHeight);
            glCreateTextures(GL_TEXTURE_2D, 1, &m_pickMask);
            glTextureStorage2D(m_pickMask, 1, GL_RGBA32F, m_targetWidth, m_targetHeight);
            glTextureParameteri(m_pickMask, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTextureParameteri(m_pickMask, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glNamedFramebufferTexture(m_pickFbo, GL_COLOR_ATTACHMENT1, m_pickMask, 0);
            const std::array<GLenum, 2> attachments{GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
            glNamedFramebufferDrawBuffers(m_pickFbo, 2, attachments.data());
            glCreateRenderbuffers(1, &m_pickDepth);
            glNamedRenderbufferStorage(m_pickDepth, GL_DEPTH_COMPONENT24, m_targetWidth, m_targetHeight);
            glNamedFramebufferTexture(m_pickFbo, GL_COLOR_ATTACHMENT0, m_pickColor, 0);
            glNamedFramebufferRenderbuffer(m_pickFbo, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_pickDepth);
            if (glCheckNamedFramebufferStatus(m_pickFbo, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { throw std::runtime_error("Picking framebuffer incomplete"); }
        }
        // Main-pass state is restored before any caller draws overlays.
        const GLboolean blendEnabled = glIsEnabled(GL_BLEND);
        const GLboolean depthEnabled = glIsEnabled(GL_DEPTH_TEST);
        GLboolean depthWrite; glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrite);
        const GLboolean cullEnabled = glIsEnabled(GL_CULL_FACE);
        GLint depthFunction, program, vao, blendSrcRgb, blendDstRgb, blendSrcAlpha, blendDstAlpha, blendEquationRgb, blendEquationAlpha;
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
        glGetIntegerv(GL_BLEND_SRC_RGB, &blendSrcRgb); glGetIntegerv(GL_BLEND_DST_RGB, &blendDstRgb);
        glGetIntegerv(GL_BLEND_SRC_ALPHA, &blendSrcAlpha); glGetIntegerv(GL_BLEND_DST_ALPHA, &blendDstAlpha);
        glGetIntegerv(GL_BLEND_EQUATION_RGB, &blendEquationRgb); glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &blendEquationAlpha);
        glGetIntegerv(GL_DEPTH_FUNC, &depthFunction);
        glGetIntegerv(GL_CURRENT_PROGRAM, &program);
        glBindFramebuffer(GL_FRAMEBUFFER, m_pickFbo);
        glViewport(0, 0, m_targetWidth, m_targetHeight);
        glDisable(GL_BLEND); glEnable(GL_DEPTH_TEST); glDepthMask(GL_TRUE); glDepthFunc(GL_LESS);
        const std::array<GLuint, 4> zero{}; const GLfloat one = 1;
        glClearBufferuiv(GL_COLOR, 0, zero.data()); glClearBufferfv(GL_DEPTH, 0, &one);
        const std::array<GLfloat, 4> emptyMask{}; glClearBufferfv(GL_COLOR, 1, emptyMask.data());
        m_editorPick.use(); m_editorPick.setMat4("vp", m_environment.projection * m_environment.view);
        bool composite = false;
        for (const auto& packet : m_selection) {
            m_editorPick.setMat4("model", packet.model);
            m_editorPick.setVec3("flags", {packet.selected ? 1.0F : 0.0F, packet.hovered ? 1.0F : 0.0F, 0});
            composite |= packet.selected || packet.hovered;
            glUniform1ui(m_editorPick.uniformLocation("objectId"), packet.objectId);
            m_gl.drawEditorMesh(packet.mesh.value);
        }
        m_pickValid = true;
        glBindFramebuffer(GL_FRAMEBUFFER, m_viewportFbo);
        if (composite) {
            if (!m_compositeVao) { glCreateVertexArrays(1, &m_compositeVao); }
            glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_FALSE); glDisable(GL_CULL_FACE);
            glEnable(GL_BLEND); glBlendEquation(GL_FUNC_ADD);
            glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            m_editorOutline.use(); m_editorOutline.setInt("maskTexture", 0);
            glBindTextureUnit(0, m_pickMask);
            glBindVertexArray(m_compositeVao);
            // Composite hover first, then selection, using independent mask channels.
            for (const int channel : {1, 0}) {
                const bool active = std::any_of(m_selection.begin(), m_selection.end(), [channel](const SelectionDraw& item) {
                    return channel == 0 ? item.selected : item.hovered && !item.selected;
                });
                if (!active) { continue; }
                m_editorOutline.setInt("selectionChannel", channel);
                glDrawArrays(GL_TRIANGLES, 0, 3);
            }
        }
        glDepthMask(depthWrite); glDepthFunc(static_cast<GLenum>(depthFunction));
        if (blendEnabled) { glEnable(GL_BLEND); } else { glDisable(GL_BLEND); }
        if (depthEnabled) { glEnable(GL_DEPTH_TEST); } else { glDisable(GL_DEPTH_TEST); }
        if (cullEnabled) { glEnable(GL_CULL_FACE); } else { glDisable(GL_CULL_FACE); }
        glBlendEquationSeparate(static_cast<GLenum>(blendEquationRgb), static_cast<GLenum>(blendEquationAlpha));
        glBlendFuncSeparate(static_cast<GLenum>(blendSrcRgb), static_cast<GLenum>(blendDstRgb), static_cast<GLenum>(blendSrcAlpha), static_cast<GLenum>(blendDstAlpha));
        glBindVertexArray(static_cast<GLuint>(vao));
        glUseProgram(static_cast<GLuint>(program));
    }
    uintptr_t viewportTexture() const override { return m_viewportColor; }
    bool viewportFlipped() const override { return true; }
    MeshHandle uploadMesh(const Mesh& mesh) override { return {m_gl.uploadMesh(mesh)}; }
    void releaseMesh(MeshHandle mesh) override { m_gl.releaseMesh(mesh.value); }
    void releaseTexture(TextureHandle texture) override { m_gl.releaseTexture(texture.value); }
    TextureHandle createTextureFromFile(const std::string& path, bool srgb) override
    {
        return {m_gl.createTextureFromFile(path, srgb)};
    }
    TextureHandle createTexture(const ImageData& image, bool srgb) override
    {
        return {m_gl.createTexture(image, srgb)};
    }
    void beginFrame(const Environment& environment) override { m_environment = environment; m_selection.clear(); m_pickValid = false; }
    void beginShadowPass(const glm::mat4& lightViewProjection) override
    {
        m_gl.beginShadowPass(lightViewProjection);
    }
    void endShadowPass() override { m_gl.endShadowPass(); }
    void beginMainPass() override
    {
        if (m_editor) {
            glBindFramebuffer(GL_FRAMEBUFFER, m_viewportFbo);
            m_gl.resize(m_targetWidth, m_targetHeight);
        }
        m_gl.beginFrame(GlRenderer::Environment{
            .view = m_environment.view,
            .projection = m_environment.projection,
            .cameraPosition = m_environment.cameraPosition,
            .sunDirection = m_environment.sunDirection,
            .sunColor = m_environment.sunColor,
            .ambient = m_environment.ambient});
    }
    void endMainPass() override { m_gl.finishFrame(); }
    void beginOverlayPass() override {}
    void endOverlayPass() override {}
    void renderUi(Ui& ui) override {
        if (m_editor) {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glViewport(0, 0, m_windowWidth, m_windowHeight);
            glClearColor(0.08F, 0.08F, 0.08F, 1.0F);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        }
        ui.renderFrame();
    }
    void present(Window& window) override { window.swapBuffers(); }
    bool saveScreenshot(const std::string& path) override { return saveGlScreenshot(path); }

    void draw(const MeshDraw& packet) override
    {
        m_gl.drawMesh(packet.mesh.value, packet.model, packet.color, packet.material);
    }
    void draw(const TerrainDraw& packet) override
    {
        std::array<uint32_t, 5> textures{};
        for (size_t i = 0; i < textures.size(); ++i) {
            textures[i] = packet.textures[i].value;
        }
        m_gl.drawTerrain(packet.mesh.value, textures, packet.material);
    }
    void draw(const SkinnedDraw& packet) override
    {
        std::array<glm::mat4, 128> bones;
        if (packet.bones.size() > bones.size()) {
            throw std::invalid_argument("Skinned draw exceeds 128 bones");
        }
        bones.fill(glm::mat4{1.0F});
        std::copy(packet.bones.begin(), packet.bones.end(), bones.begin());
        m_gl.setBonePalette(bones);
        std::array<uint32_t, 3> textures{};
        for (size_t i = 0; i < textures.size(); ++i) {
            textures[i] = packet.textures[i].value;
        }
        m_gl.drawSkinned(packet.mesh.value, packet.model, textures.data(), packet.material);
    }
    void draw(const InstancedDraw& packet) override
    {
        m_gl.drawInstanced(packet.mesh.value, packet.instances, packet.color, packet.material);
    }
    void draw(const ColliderDraw& packet) override
    {
        m_gl.drawColliders(packet.mesh.value, packet.instances, packet.color, packet.alpha);
    }
    void draw(const WireframeDraw& packet) override
    {
        m_gl.drawTerrainWireframe(packet.mesh.value, packet.color, packet.alpha);
    }
    void drawSky() override { m_gl.drawSky(); }

private:
    void releaseViewport() {
        m_pickValid = false;
        if (m_pickFbo) { glDeleteFramebuffers(1, &m_pickFbo); }
        if (m_pickColor) { glDeleteTextures(1, &m_pickColor); }
        if (m_pickDepth) { glDeleteRenderbuffers(1, &m_pickDepth); }
        if (m_pickMask) { glDeleteTextures(1, &m_pickMask); }
        m_pickFbo = m_pickColor = m_pickDepth = m_pickMask = 0;
        if (m_viewportFbo) { glDeleteFramebuffers(1, &m_viewportFbo); }
        if (m_viewportDepth) { glDeleteRenderbuffers(1, &m_viewportDepth); }
        if (m_viewportColor) { glDeleteTextures(1, &m_viewportColor); }
        m_viewportFbo = m_viewportDepth = m_viewportColor = 0;
    }
    bool m_editor = false;
    int m_windowWidth = 0, m_windowHeight = 0;
    int m_targetWidth = 0, m_targetHeight = 0;
    unsigned m_viewportFbo = 0, m_viewportColor = 0, m_viewportDepth = 0;
    unsigned m_pickFbo = 0, m_pickColor = 0, m_pickDepth = 0, m_pickMask = 0, m_compositeVao = 0;
    bool m_pickValid = false;
    GlProgram m_editorPick, m_editorOutline;
    std::vector<SelectionDraw> m_selection;
    GlRenderer m_gl;
    Environment m_environment;
};

} // namespace

std::expected<std::unique_ptr<Renderer>, AssetError> createRenderer(RenderBackend backend)
{
    switch (backend) {
    case RenderBackend::OpenGL:
        return std::unique_ptr<Renderer>{std::make_unique<GlBackend>()};
    case RenderBackend::Vulkan:
        return std::unexpected(AssetError{AssetError::Kind::Unsupported,
            "Vulkan requires a bound window; use createVulkanRenderer(window)"});
    }
    return std::unexpected(AssetError{AssetError::Kind::Unsupported, "Unknown renderer backend"});
}

} // namespace engine
