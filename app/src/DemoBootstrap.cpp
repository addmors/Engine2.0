#include "DemoSession.hpp"
#include "RenderAssets.hpp"
#include "components/AvatarComponents.hpp"
#include "systems/AvatarSystem.hpp"
#include "systems/DebugSettings.hpp"
#include <engine/assets/Animator.hpp>
#include <engine/assets/Image.hpp>
#include <engine/assets/Model.hpp>
#include <engine/core/Input.hpp>
#include <engine/core/Log.hpp>
#include <engine/platform/Window.hpp>
#include <engine/physics/PlayerController.hpp>
#include <engine/renderers/Renderer.hpp>
#include <engine/scene/Aabb.hpp>
#include <engine/scene/Components.hpp>
#include <engine/scene/Primitives.hpp>
#include <engine/scene/Terrain.hpp>
#include <engine/scene/TerrainMesh.hpp>
#include <array>
#include <chrono>
#include <expected>
#include <filesystem>
#include <future>
#include <memory>
#include <stdexcept>
#include <utility>

namespace game {

void DemoSession::bootstrap()
{
    const auto startupBegin = std::chrono::steady_clock::now();
    auto stageBegin = startupBegin;
    const auto startupStage = [&stageBegin](const char* name) {
        const auto now = std::chrono::steady_clock::now();
        engine::Log::info("Startup {}: {:.1f} ms", name,
            std::chrono::duration<double, std::milli>(now - stageBegin).count());
        stageBegin = now;
    };
    // Scene-wide toggles the panels edit and the systems read.
    registry.ctx().emplace<DebugSettings>();
    // Filled by the bootstrap below; a default entry keeps the loop running
    // even when the renderer fails to initialize (handles stay 0 = invalid).
    registry.ctx().emplace<RenderAssets>();
    game::installAvatarHooks(scene);

    {
        const std::filesystem::path assetsDir{CANDY_ASSETS_DIR};
        const auto decodeTexture = [](const std::filesystem::path& path) {
            return std::async(std::launch::async, [path] {
                return engine::loadImage(path.string(), 4);
            });
        };
        const auto uploadImage = [this](const auto& image, bool srgb) {
            if (!image) {
                throw std::runtime_error(image.error().message);
            }
            return renderer.createTexture(*image, srgb);
        };
        const auto texture = [this](const char* path) {
            const bool projectAssets = project.assetRoot == std::filesystem::path{CANDY_ASSETS_DIR};
            auto& resources = projectAssets ? assetRegistry : adapterRegistry;
            auto& store = projectAssets ? assetStore : adapterStore;
            const auto id = resources.import(path, engine::AssetType::Texture, true);
            const auto ref = store.texture(id);
            if (!ref.get()) { throw std::runtime_error(ref.error()); }
            return ref.get()->gpu;
        };
        const std::array terrainTextures{
            texture("terrain/blendMap.png"), texture("terrain/grass.png"),
            texture("terrain/rTexture.png"), texture("terrain/gTexture.png"),
            texture("terrain/bTexture.png"),
        };
        engine::Log::info("Scene '{}' loaded: {} entities from {}", document.name,
            document.entities.size(), project.startupScene.string());
        for (const auto& entity : document.entities) {
            const auto position = std::get<glm::vec3>(engine::property(entity.components.at("Transform"), "position"));
            engine::Log::info("Authored entity {} position [{}, {}, {}]", entity.id.value.string(), position.x, position.y, position.z);
        }
        // Assimp uses an independent importer per read. Keep all renderer and
        // registry operations on the main thread while the rig loads.
        auto dragonLoad = std::async(std::launch::async, [assetsDir, decodeTexture] {
            const auto begin = std::chrono::steady_clock::now();
            auto dragon = engine::Model::loadFromFile(
                (assetsDir / "objects/dragon/ganfaul_m_aure.dae").generic_string());
            std::array<std::expected<engine::ImageData, engine::AssetError>, 3> images;
            if (dragon) {
                for (const char* clip : {"Idle.dae", "Walking.dae", "Walking Backwards.dae"}) {
                    if (auto result = dragon->loadAnimations((assetsDir / "objects/dragon" / clip).generic_string());
                        !result) {
                        engine::Log::error("Animation load failed: {}", result.error().message);
                    }
                }
            }
            engine::Log::info("Startup rig import (worker): {:.1f} ms",
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
            if (dragon) {
                const auto& material = dragon->materials().front();
                const std::filesystem::path modelDir{dragon->sourceDirectory()};
                std::array pending{
                    decodeTexture(modelDir / material.diffuse),
                    decodeTexture(modelDir / material.normal),
                    decodeTexture(modelDir / material.specular),
                };
                for (size_t index = 0; index < images.size(); ++index) {
                    images[index] = pending[index].get();
                }
            }
            return std::pair{std::move(dragon), std::move(images)};
        });

        {
            rendererReady = true;
            const auto [framebufferWidth, framebufferHeight] = window.framebufferSize();
            renderer.resize(framebufferWidth, framebufferHeight);

            // Procedural level: rolling hills (mound to climb NE, bowl SW,
            // flat spawn apron). Exact heights like the old plain+ramp â€” no
            // heightmap quantization, so heightAt(), the rendered mesh and
            // the physics collider agree to the last bit and grounding /
            // foot IK stay verifiable on slopes.
            const engine::Terrain terrain = engine::Terrain::makeHills();
            startupStage("terrain heights");
            const auto terrainMesh = engine::generateTerrainMesh(terrain);
            startupStage("terrain mesh");
            terrainEntity = scene.createEntity("terrain");
            registry.emplace<engine::TerrainRenderer>(terrainEntity,
                engine::TerrainRenderer{
                    renderer.uploadMesh(terrainMesh),
                    {
                        terrainTextures[0],
                        terrainTextures[1],
                        terrainTextures[2],
                        terrainTextures[3],
                        terrainTextures[4],
                    },
                });

            startupStage("terrain GPU upload and textures");
            physics = &scene.ensurePhysics();
            physics->addStaticTerrain(terrain);
            startupStage("physics and terrain collider");

            const glm::vec3 spawn{0.0F, terrain.heightAt(0.0F, 0.0F) + 2.0F, 0.0F};
            camera.target = spawn; // capsule center â‰ˆ chest height of the avatar
            camera.distance = 7.0F;

            // Fallback capsule (0.4 radius + 1.0 cylinder = 1.8 m tall), used
            // only when the model fails to load; otherwise rebuilt from the
            // model (capsuleFitFromRig â€” skeleton radius, silhouette height,
            // arms excluded).
            engine::CapsuleFit playerCapsule{0.4F, 1.0F};
            AvatarFit avatarFit;

            avatar = scene.createEntity("avatar");
            registry.emplace<engine::WorldTransform>(avatar);
            registry.emplace<engine::PlayerTag>(avatar);
            registry.emplace<LocomotionInput>(avatar);

            auto loadedRig = dragonLoad.get();
            if (auto& dragon = loadedRig.first; dragon) {
                startupStage("rig wait");
                const engine::Aabb dragonAabb = engine::generateAabb(*dragon);
                // Fit the avatar to the player capsule: exactly 1.8 tall (the
                // capsule's total height). The FEET anchor is resolved every
                // frame from the current clip's animated lowest point (see
                // AvatarSystem) so the planted foot stays exactly on the
                // capsule bottom â€” no hover while idle, no sinking into the
                // floor mid-stride.
                avatarFit.scale = 1.8F / glm::max(2.0F * dragonAabb.halfExtents.y, 1e-3F);
                avatarFit.center = dragonAabb.center;
                avatarFit.bindBottomY = dragonAabb.center.y - dragonAabb.halfExtents.y;

                // Capsule from the SKELETON (Head/Hips/Foot bones in bind
                // pose â€” height and body radius, arms excluded), scaled to
                // world units. spawn stays the feet point (PlayerController).
                playerCapsule = engine::capsuleFitFromRig(*dragon, avatarFit.scale, 0.4F);

                const std::array<engine::TextureHandle, 3> dragonTextures{
                    uploadImage(loadedRig.second[0], true),
                    uploadImage(loadedRig.second[1], false),
                    uploadImage(loadedRig.second[2], false),
                };
                const engine::MeshHandle dragonMesh = renderer.uploadMesh(dragon->meshes().front());

                // The Model is shared, not owned by the entity: Animator holds
                // a const Model& and both must keep stable addresses while the
                // pools move components around.
                auto model = std::make_shared<engine::Model>(std::move(*dragon));
                registry.emplace<engine::ModelHandle>(avatar, engine::ModelHandle{model});
                registry.emplace<engine::AnimatorC>(
                    avatar, engine::AnimatorC{std::make_unique<engine::Animator>(*model)});
                registry.emplace<engine::SkinnedMeshRenderer>(
                    avatar, engine::SkinnedMeshRenderer{dragonMesh, dragonTextures});

                engine::Animator& animator = *registry.get<engine::AnimatorC>(avatar).animator;
                animator.play(1); // clip 0 is the DAE's built-in stub

                // Animation switching is signal-driven: the loop pumps these
                // handlers (input.dispatchActions()) right after pollEvents(),
                // so a key edge cross-fades within the same frame, before
                // update() samples the pose. Locomotion hold flags live in the
                // LocomotionInput component (last pressed key wins; releasing
                // one of two held keys falls back to the other, releasing both
                // lands on idle); 1/2/3 switch clips manually.
                input.addActionOnPress(GLFW_KEY_W, [this] {
                    if (auto* locomotion = registry.try_get<LocomotionInput>(avatar)) {
                        locomotion->walkHeld = true;
                    }
                    resolveLocomotionClip();
                });
                input.addActionOnRelease(GLFW_KEY_W, [this] {
                    if (auto* locomotion = registry.try_get<LocomotionInput>(avatar)) {
                        locomotion->walkHeld = false;
                    }
                    resolveLocomotionClip();
                });
                input.addActionOnPress(GLFW_KEY_S, [this] {
                    if (auto* locomotion = registry.try_get<LocomotionInput>(avatar)) {
                        locomotion->backHeld = true;
                    }
                    resolveLocomotionClip();
                });
                input.addActionOnRelease(GLFW_KEY_S, [this] {
                    if (auto* locomotion = registry.try_get<LocomotionInput>(avatar)) {
                        locomotion->backHeld = false;
                    }
                    resolveLocomotionClip();
                });
                input.addActionOnPress(GLFW_KEY_1, [this] { crossFadeAvatarTo(1); }); // Idle
                input.addActionOnPress(GLFW_KEY_2, [this] { crossFadeAvatarTo(2); }); // Walking
                input.addActionOnPress(GLFW_KEY_3, [this] { crossFadeAvatarTo(3); }); // Back-pedal

                // IK chains: shoulder -> elbow -> wrist of the right arm, and
                // both legs down to the ankles (the same bone names the
                // ragdoll's part table uses). Attached once, updated per frame,
                // reset when the ragdoll takes over.
                auto& armComponent = registry.emplace<AvatarArmReach>(avatar);
                armComponent.value.attach(animator);
                auto& feetComponent = registry.emplace<AvatarFootGrounding>(avatar);
                feetComponent.value.attach(animator, *model, avatarFit.scale, avatarFit.bindBottomY);

                startupStage("avatar GPU upload and IK setup");

                // Measure the animated lowest point of every clip (CPU
                // skinning, same palette math as the GPU) for per-clip foot
                // anchoring.
                avatarFit.clipFeetY.reserve(animator.clipCount());
                for (size_t clip = 0; clip < animator.clipCount(); ++clip) {
                    avatarFit.clipFeetY.push_back(animator.clipLowestPoint(clip));
                }
                startupStage("animation foot anchors");
                engine::Log::info("avatar foot anchor: bind bottom {:.3f}, idle {:.3f}, walk {:.3f}, back {:.3f}",
                    avatarFit.bindBottomY,
                    avatarFit.clipFeetY.size() > 1 ? avatarFit.clipFeetY[1] : avatarFit.bindBottomY,
                    avatarFit.clipFeetY.size() > 2 ? avatarFit.clipFeetY[2] : avatarFit.bindBottomY,
                    avatarFit.clipFeetY.size() > 3 ? avatarFit.clipFeetY[3] : avatarFit.bindBottomY);
            } else {
                engine::Log::error("dragon failed: {}", dragon.error().message);
            }

            registry.emplace<AvatarFit>(avatar, avatarFit);

            // The capsule follows the avatar's skeleton, so the model has to
            // load (or the fallback fit apply) before the player is created.
            registry.emplace<engine::PlayerControllerC>(avatar,
                engine::PlayerControllerC{std::make_unique<engine::PlayerController>(
                    *physics, spawn, playerCapsule)});

            const engine::MeshHandle boxMesh = renderer.uploadMesh(engine::makeBoxMesh({0.5F, 0.5F, 0.5F}));
            const engine::MeshHandle sphereMesh = renderer.uploadMesh(engine::makeSphereMesh(0.5F));
            const engine::MeshHandle cylinderMesh = renderer.uploadMesh(engine::makeCylinderMesh(0.5F, 1.0F));

            // Scene-wide handles the systems read (prop spawn, debug overlays).
            registry.ctx().get<game::RenderAssets>()
                = game::RenderAssets{boxMesh, sphereMesh, cylinderMesh};
        }
    }

    engine::Log::info("Startup scene ready: {:.1f} ms",
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - startupBegin).count());
}

} // namespace game
