#include "DemoSession.hpp"
#include "RenderAssets.hpp"
#include "components/AvatarComponents.hpp"
#include "systems/DebugSettings.hpp"
#include <engine/assets/Animator.hpp>
#include <engine/platform/Window.hpp>
#include <engine/physics/PlayerController.hpp>
#include <engine/renderers/Renderer.hpp>
#include <engine/scene/Components.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <array>
#include <span>
#include <vector>

namespace game {

void DemoSession::render()
{
    const DebugSettings& settings = registry.ctx().get<DebugSettings>();
    const RenderAssets& assets = registry.ctx().get<RenderAssets>();
    std::vector<engine::ColliderDraw> overlays;
    const auto drawInstanced = [this](engine::MeshHandle mesh,
        std::span<const glm::mat4> instances, const glm::vec3& color) {
        renderer.draw(engine::InstancedDraw{mesh, {instances.begin(), instances.end()}, color});
    };
    const auto drawDescriptions = [this, &drawInstanced] {
        const auto view = registry.view<const engine::MeshRenderer, const engine::WorldTransform, const engine::AssetRef<engine::ModelAsset>>();
        for (const auto [entity, mesh, world, model] : view.each()) {
            const std::array instances{world.matrix};
            drawInstanced(mesh.mesh, instances, mesh.color);
        }
    };
    const auto drawColliders = [&overlays](engine::MeshHandle mesh,
        std::span<const glm::mat4> instances, const glm::vec3& color, float alpha) {
        overlays.push_back(engine::ColliderDraw{mesh, {instances.begin(), instances.end()}, color, alpha});
    };
    const auto [framebufferWidth, framebufferHeight] = window.framebufferSize();
    renderer.resize(framebufferWidth, framebufferHeight);

    const engine::Environment environment{
        .view = camera.viewMatrix(),
        .projection = camera.projectionMatrix(
            static_cast<float>(framebufferWidth) / static_cast<float>(framebufferHeight)),
        .cameraPosition = camera.position(),
        .sunDirection = glm::normalize(glm::vec3{0.4F, -1.0F, 0.2F}),
    };
    const glm::mat4 lightView = glm::lookAt(
        camera.target - environment.sunDirection * 100.0F, camera.target, glm::vec3{0.0F, 1.0F, 0.0F});
    // Snap the projection to shadow texels to keep edges stable as the rig moves.
    glm::mat4 lightViewProjection
        = glm::ortho(-32.0F, 32.0F, -32.0F, 32.0F, 1.0F, 300.0F) * lightView;
    const glm::vec4 shadowOrigin = lightViewProjection * glm::vec4{0, 0, 0, 1};
    const glm::vec2 texelOrigin = glm::vec2{shadowOrigin} * 2048.0F;
    const glm::vec2 snap = (glm::round(texelOrigin) - texelOrigin) / 2048.0F;
    lightViewProjection[3][0] += snap.x;
    lightViewProjection[3][1] += snap.y;

    // Instances come from the scene: one entity per body carries the world
    // matrix syncPropTransforms() wrote this frame.
    const auto buildInstances = [this](engine::PhysicsBodyDesc::Shape shape) {
        std::vector<glm::mat4> matrices;
        const auto view = registry.view<const engine::RigidBody, const engine::WorldTransform>();
        for (const auto [entity, body, world] : view.each()) {
            if (body.shape == shape) {
                matrices.push_back(world.matrix);
            }
        }
        return matrices;
    };

    if (rendererReady) {
        const auto* animatorComponent = registry.try_get<engine::AnimatorC>(avatar);
        const auto* skinned = registry.try_get<engine::SkinnedMeshRenderer>(avatar);
        const auto* avatarWorld = registry.try_get<engine::WorldTransform>(avatar);
        const auto* terrainRenderer = registry.try_get<engine::TerrainRenderer>(terrainEntity);

        overlays.clear();
        // Both passes consume the exact same animation/IK/ragdoll palette.
        engine::SkinnedDraw avatarDraw{};
        if (skinned != nullptr && static_cast<bool>(skinned->mesh) && avatarWorld != nullptr) {
            avatarDraw.mesh = skinned->mesh;
            avatarDraw.model = avatarWorld->matrix;
            avatarDraw.textures = skinned->textures;
            if (animatorComponent != nullptr && animatorComponent->animator != nullptr) {
                const auto palette = animatorComponent->animator->bonePalette();
                avatarDraw.bones.assign(palette.begin(), palette.end());
            }
        }
        renderer.beginFrame(environment);
        renderer.beginShadowPass(lightViewProjection);
        if (avatarDraw.mesh) {
            renderer.draw(avatarDraw);
        }
        if (terrainRenderer != nullptr) {
            renderer.draw(engine::TerrainDraw{terrainRenderer->mesh, terrainRenderer->textures});
        }
        drawInstanced(
            assets.boxMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Box), {0.6F, 0.4F, 0.3F});
        drawInstanced(
            assets.sphereMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Sphere), {0.3F, 0.5F, 0.7F});
        drawInstanced(
            assets.cylinderMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Cylinder), {0.4F, 0.6F, 0.4F});
        drawDescriptions();
        renderer.endShadowPass();

        renderer.beginMainPass();
        renderer.drawSky();
        drawDescriptions();
        if (terrainRenderer != nullptr) {
            renderer.draw(engine::TerrainDraw{terrainRenderer->mesh, terrainRenderer->textures});
        }
        if (avatarDraw.mesh) {
            renderer.draw(avatarDraw);
        }
        // DEBUG (sinking probe): the capsule center (green) and its bottom --
        // the feet anchor the avatar parks on (red) -- as x-ray markers
        // (depth test off, main pass only), visible through the avatar AND
        // the terrain, so burial depth is directly readable. NOTE:
        // drawInstanced/drawColliders take the instance matrix as the FULL
        // world transform (the model UBO is uploaded as identity on that
        // path), so the matrix must be built in world units: reusing the
        // avatar matrix directly carries its S(scale) (~0.01 -- the DAE is
        // centimeter-scaled) and shrinks the 0.5-radius sphere template
        // into an invisible millimeter dot at the feet anchor.
        if (const auto* playerComponent = registry.try_get<engine::PlayerControllerC>(avatar);
            playerComponent != nullptr && playerComponent->controller != nullptr) {
            const engine::PlayerController& player = *playerComponent->controller;
            const glm::vec3 capsuleCenter = player.position();
            const glm::vec3 capsuleBottom
                = capsuleCenter - glm::vec3{0.0F, player.halfHeight(), 0.0F};
            const glm::mat4 centerMark
                = glm::scale(glm::translate(glm::mat4{1.0F}, capsuleCenter), glm::vec3{0.1F});
            const glm::mat4 bottomMark
                = glm::scale(glm::translate(glm::mat4{1.0F}, capsuleBottom), glm::vec3{0.1F});
            drawColliders(assets.sphereMesh, std::span{&centerMark, 1}, {0.2F, 0.9F, 0.3F}, 0.6F);
            drawColliders(assets.sphereMesh, std::span{&bottomMark, 1}, {1.0F, 0.25F, 0.15F}, 0.6F);

            // The capsule itself (blue x-ray): the cylinder part + two
            // hemisphere caps composed from the shared templates. The
            // cylinder template is radius 0.5 / FULL height 2.0, so
            // scale.y is half the wanted cylinder height; the sphere
            // template is radius 0.5, so the caps scale by 2*radius. Full
            // spheres parked at the cylinder part's ends cover exactly
            // the hemispheres (their inner halves hide inside the
            // cylinder volume), so the union is the exact capsule shape
            // footprint â€” the bottom pole lands on the red marker above.
            // Dimensions come from player.fit() (the collider's true
            // size), never the spawn constants.
            const engine::CapsuleFit& fit = player.fit();
            const glm::vec3 capOffset{0.0F, 0.5F * fit.height, 0.0F};
            const std::array<glm::mat4, 3> capsuleInstances = {
                glm::scale(glm::translate(glm::mat4{1.0F}, capsuleCenter),
                    glm::vec3{2.0F * fit.radius, 0.5F * fit.height, 2.0F * fit.radius}),
                glm::scale(glm::translate(glm::mat4{1.0F}, capsuleCenter + capOffset),
                    glm::vec3{2.0F * fit.radius}),
                glm::scale(glm::translate(glm::mat4{1.0F}, capsuleCenter - capOffset),
                    glm::vec3{2.0F * fit.radius}),
            };
            const glm::vec3 capsuleColor{0.25F, 0.55F, 1.0F};
            drawColliders(
                assets.cylinderMesh, std::span{&capsuleInstances[0], 1}, capsuleColor, 0.30F);
            drawColliders(
                assets.sphereMesh, std::span{&capsuleInstances[1], 2}, capsuleColor, 0.30F);
        }
        drawInstanced(
            assets.boxMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Box), {0.6F, 0.4F, 0.3F});
        drawInstanced(
            assets.sphereMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Sphere), {0.3F, 0.5F, 0.7F});
        drawInstanced(
            assets.cylinderMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Cylinder), {0.4F, 0.6F, 0.4F});
        // IK targets remain ordinary depth-tested main-pass geometry.
        if (const auto* arm = registry.try_get<AvatarArmReach>(avatar)) {
            arm->value.drawDebug(renderer, assets.sphereMesh);
        }
        renderer.endMainPass();
        renderer.beginOverlayPass();
        // Collider debug overlays (main pass only; the shadow pass skips
        // them internally): x-ray solids over the props and the terrain
        // heightfield wireframe.
        if (settings.showPropColliders) {
            const glm::vec3 colliderColor{0.1F, 1.0F, 0.2F};
            drawColliders(
                assets.boxMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Box), colliderColor, 0.30F);
            drawColliders(
                assets.sphereMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Sphere), colliderColor, 0.30F);
            drawColliders(
                assets.cylinderMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Cylinder), colliderColor,
                0.30F);
        }

        for (const auto& overlay : overlays) {
            renderer.draw(overlay);
        }
        if (settings.showTerrainCollider && terrainRenderer != nullptr) {
            renderer.draw(engine::WireframeDraw{terrainRenderer->mesh, {0.1F, 1.0F, 0.2F}, 0.35F});
        }
        renderer.endOverlayPass();
    }

}

} // namespace game
