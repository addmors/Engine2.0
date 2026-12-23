#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "engine/assets/AssetError.hpp"
#include "engine/renderers/gl/GlMesh.hpp"
#include "engine/renderers/gl/GlShader.hpp"
#include "engine/renderers/gl/GlTexture.hpp"

namespace engine {

// The OpenGL 4.6 reference renderer (M2). Owns programs, UBOs, the shadow
// framebuffer and GPU meshes; the scene drives it through draw* calls.
class GlRenderer final {
public:
    struct Environment {
        glm::mat4 view{1.0F};
        glm::mat4 projection{1.0F};
        glm::vec3 cameraPosition{0.0F};
        glm::vec3 sunDirection{0.4F, -1.0F, 0.2F}; // pointing FROM the sun
        // Sun radiance compensates for the energy-conserving PBR diffuse BRDF.
        glm::vec3 sunColor{3.5F, 3.43F, 3.22F};
        glm::vec3 ambient{0.40F, 0.42F, 0.48F};
    };

    GlRenderer() = default;
    ~GlRenderer();

    GlRenderer(const GlRenderer&) = delete;
    GlRenderer& operator=(const GlRenderer&) = delete;

    // Loads GLEW, enables debug output, creates shared UBOs + shadow FBO.
    [[nodiscard]] std::expected<void, AssetError> init();

    void resize(int width, int height);

    // Resource handles (0 = invalid).
    [[nodiscard]] uint32_t uploadMesh(const Mesh& mesh);
    [[nodiscard]] uint32_t createTextureFromFile(const std::string& path, bool srgb = false);

    [[nodiscard]] uint32_t createTexture(const ImageData& image, bool srgb = false);
    void releaseMesh(uint32_t mesh);
    void releaseTexture(uint32_t texture);

    void setBonePalette(std::span<const glm::mat4> palette);

    // Pass control ----------------------------------------------------------
    void beginShadowPass(const glm::mat4& lightViewProjection);
    void endShadowPass();
    void beginFrame(const Environment& environment);
    void finishFrame(); // just restores viewport; ImGui renders afterwards

    // Draws (automatically dispatched to the active pass) --------------------
    void drawMesh(uint32_t mesh, const glm::mat4& model, const glm::vec3& color = {0.45F, 0.47F, 0.52F}, PbrMaterial material = {}); // untextured, lit
    void drawTerrain(uint32_t mesh, std::span<const uint32_t, 5> textures, PbrMaterial material = {});
    void drawSkinned(uint32_t mesh, const glm::mat4& model, const uint32_t textures[3], PbrMaterial material = {});
    void drawInstanced(uint32_t mesh, std::span<const glm::mat4> instances, const glm::vec3& color, PbrMaterial material = {});
    void drawEditorMesh(uint32_t mesh) { if (mesh && mesh <= m_meshes.size()) { m_meshes[mesh - 1].draw(); } }
    void drawSky(); // procedural, call after beginFrame clears

    // Debug overlays (main pass only, no-ops in the shadow pass): unlit,
    // alpha-blended, depth test OFF so they x-ray through the very visuals
    // they are compared against. drawColliders instances the shared shape
    // templates exactly like drawInstanced; drawTerrainWireframe draws the
    // heightfield mesh in line mode over the lit terrain.
    void drawColliders(uint32_t mesh, std::span<const glm::mat4> instances,
        const glm::vec3& color, float alpha);
    void drawTerrainWireframe(uint32_t mesh, const glm::vec3& color, float alpha);

private:
    friend bool saveGlScreenshot(const std::string& path); // reads the framebuffer
    struct Programs {
        GlProgram shadow;
        GlProgram terrain;
        GlProgram skinned;
        GlProgram simple;
        GlProgram sky;
        GlProgram debugSolid; // skinned.vert + debug.frag: instanced x-ray colliders
        GlProgram debugWire;  // terrain.vert + debug.frag: terrain collider wireframe
    };

    static constexpr int m_shadowMapSize = 4096;
    static constexpr int m_maxBones = 128;
    static constexpr int m_maxInstances = 256;

    [[nodiscard]] std::expected<void, AssetError> initFramebuffersAndPrograms();
    void uploadModelMatrix(const glm::mat4& model);
    void resetInstanceZero();

    void uploadEnvironment(const Environment& environment);
    void bindCommonState();

    Programs m_programs;
    std::vector<GlMesh> m_meshes;   // handles are index+1
    std::vector<GlTexture> m_textures; // handles are index+1

    unsigned int m_cameraUbo = 0; // binding 0 (view/proj/camPos)
    unsigned int m_lightUbo = 0;  // binding 3 (sun/ambient) — separate buffer:
                                  // glBindBufferRange offsets must respect
                                  // GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT (256 on NV).
    unsigned int m_modelUbo = 0;  // binding 1
    unsigned int m_bonesUbo = 0;  // binding 2
    unsigned int m_instancesUbo = 0; // binding 4
    unsigned int m_shadowUbo = 0; // binding 5

    unsigned int m_shadowFbo = 0;
    unsigned int m_shadowDepthTexture = 0;
    bool m_inShadowPass = false;

    unsigned int m_emptyVao = 0; // for the fullscreen sky triangle

    int m_width = 0;
    int m_height = 0;

    glm::mat4 m_lastView{1.0F};
    glm::mat4 m_lastProjection{1.0F};
};

// Reads back the default framebuffer and writes a PNG (selftest validation).
bool saveGlScreenshot(const std::string& path);

} // namespace engine
