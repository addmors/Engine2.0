#pragma once
#include <entt/entt.hpp>
#include <span>
#include "engine/scene/Descriptions.hpp"

#include <expected>
#include <cstdint>
#include <memory>
#include <string>

#include "engine/assets/AssetError.hpp"
#include "engine/renderers/RenderTypes.hpp"
#include "engine/renderers/Renderer.hpp"

namespace engine {

struct ImageData;
struct Mesh;
class Ui;
class Window;

// Call order: beginFrame, shadow, main, overlays, UI, present.
// A backend must consume or copy needed CPU data before each call returns.
// Keeping GPU resources alive until GPU completion is the backend's responsibility.
class SceneRenderer {
  public:
    virtual ~SceneRenderer() = default;
    virtual Renderer &device() const = 0;

    [[nodiscard]] virtual std::expected<void, AssetError> init() = 0;
    virtual void resize(int width, int height) = 0;
    // Editor only: call between frames. Zero dimensions suspend scene rendering.
    // The texture is a transient ImGui ID, valid until the next size change.
    virtual void setViewportSize(int width, int height) = 0;
    [[nodiscard]] virtual uintptr_t viewportTexture() const = 0;
    [[nodiscard]] virtual bool viewportFlipped() const {
        return false;
    }
    // Between frames, reads the last completed viewport; top-left physical pixels.
    // Returns zero for background, invalid coordinates, or a resized viewport.
    [[nodiscard]] virtual uint32_t readPickingId(int x, int y) = 0;
    // Editor only, after endMainPass: submit geometry, then finish ID/mask rendering
    // and screen-space highlights. Omitting this pair adds no selection passes.
    virtual void drawSelection(const SelectionDraw &draw) = 0;
    virtual void finishSelection() = 0;
    [[nodiscard]] virtual MeshHandle uploadMesh(const Mesh &mesh) = 0;
    [[nodiscard]] virtual MeshHandle uploadTerrainMesh(const Mesh &mesh) { return uploadMesh(mesh); }
    [[nodiscard]] virtual TextureHandle createTextureFromFile(const std::string &path, bool srgb = false) = 0;

    // RGBA8 pixels may be decoded on workers; upload on the render thread.
    // The backend consumes/copies the image before returning.
    [[nodiscard]] virtual TextureHandle createTexture(const ImageData &image, bool srgb = false) = 0;

    // Render thread, between frames (after present). Idempotent; IDs never reused.
    // Backend keeps storage alive through submitted work (GL deletion / Vulkan wait).
    virtual void releaseMesh(MeshHandle mesh) = 0;
    virtual void releaseTexture(TextureHandle texture) = 0;

    // Begins CPU/GPU frame ownership; does not clear the main target yet.
    // Pass pairs are sequential and cannot overlap. Shadow may be omitted.
    virtual void beginFrame(const Environment &environment) = 0;
    virtual void beginShadowPass(const glm::mat4 &lightViewProjection) = 0;
    virtual void endShadowPass() = 0;
    // Selects and clears the main target using the saved environment.
    virtual void beginMainPass() = 0;
    virtual void endMainPass() = 0;
    // Overlays load the existing main target without clearing it.
    virtual void beginOverlayPass() = 0;
    virtual void endOverlayPass() = 0;
    // Call after endOverlayPass; UI draw data is consumed before returning.
    virtual void renderUi(Ui &ui) = 0;
    virtual void present(Window &window) = 0;
    // Readback is valid after main/overlays/UI and before present; synchronous result.
    [[nodiscard]] virtual bool saveScreenshot(const std::string &path) = 0;

    virtual void draw(const MeshDraw &draw) = 0;
    virtual void draw(const TerrainDraw &draw) = 0;
    virtual void draw(const SkinnedDraw &draw) = 0;
    virtual void draw(const InstancedDraw &draw) = 0;
    virtual void draw(const ColliderDraw &draw) = 0;
    virtual void draw(const WireframeDraw &draw) = 0;
    virtual void drawSky() = 0;
};

[[nodiscard]] std::expected<std::unique_ptr<SceneRenderer>, AssetError> createSceneRenderer(RenderBackend backend);


// With no explicit ID, the first matching camera in EntityId order is used.
bool applySceneCamera(Environment &environment, const entt::registry &registry,
                      float aspect, EntityId camera = {});
void applySceneLighting(Environment &environment, const entt::registry &registry);
glm::mat4 sceneLightView(glm::vec3 direction, glm::vec3 target);

// Resolves resource references for the current pass.
// Resource ownership stays in AssetStore; scene entities own instance state.
void drawSceneResources(SceneRenderer &renderer, const entt::registry &registry, glm::vec3 cameraPosition);
// Returns the ID table matching this viewport image (entry zero is background).
std::vector<EntityId> drawSceneSelection(SceneRenderer &renderer, const entt::registry &registry, EntityId selected);
std::vector<EntityId> drawSceneSelection(SceneRenderer &renderer, const entt::registry &registry,
                                         std::span<const EntityId> selected, EntityId hovered = {},
                                         glm::vec3 cameraPosition = {});
} // namespace engine
