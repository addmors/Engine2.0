#include "TerrainSelfTest.hpp"
#include "EditorSelfTest.hpp"
#include "engine/renderers/Components.hpp"
#include "engine/physics/Components.hpp"
#include "engine/animation/Components.hpp"
#include "engine/assets/Components.hpp"
// SelfTest.cpp -- the --selftest suites, extracted from main.cpp verbatim:
// assets (M1a), animation (M1b), the IK solver + its physics sensor, foot
// grounding, physics simulation, the player grounding probe, scene graph /
// frustum culling, the ragdoll and the full GL renderer (screenshots land
// under artifacts/vulkan-baseline/). Every test returns false on failure so runHeadless()/
// runRenderer() exit code 1.
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <limits>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include <engine/animation/IkSolver.hpp>
#include <engine/animation/Animator.hpp>
#include <engine/assets/Model.hpp>
#include <engine/core/Input.hpp>
#include <engine/core/Log.hpp>
#include <engine/core/Time.hpp>
#include <engine/platform/Window.hpp>
#include <engine/physics/PhysicsWorld.hpp>
#include <Jolt/Physics/Body/BodyLock.h>
#include <engine/physics/PlayerController.hpp>
#include <engine/physics/Ragdoll.hpp>
#include <engine/renderers/SceneRenderer.hpp>
#include <engine/renderers/Camera.hpp>
#include <engine/geometry/Aabb.hpp> // generateAabb
#include <engine/math/Frustum.hpp>
#include <engine/geometry/Primitives.hpp>
#include <engine/scene/Scene.hpp>
#include <engine/scene/systems/TransformSystem.hpp>
#include <engine/assets/Terrain.hpp>

#include "components/AvatarComponents.hpp"
#include <engine/animation/FootGrounding.hpp>
#include "SelfTest.hpp"
#include "AssetSelfTest.hpp"
#include "DescriptionSelfTest.hpp"
#include "SceneSelfTest.hpp"
#include "RendererContractTest.hpp"
#include "ShapeVisuals.hpp"
#include "systems/AvatarSystem.hpp"
#include "systems/DebugSettings.hpp"

#include "RhiSelfTest.hpp"

namespace selftest {
namespace { std::string renderArtifactDirectory = "artifacts/vulkan-baseline"; }

bool testAssets();
bool testAnimation();
bool testIk();
bool testFootIk();
bool testPhysics();
bool testPlayer();
bool testSceneGraph();
bool testAvatarEcs();
bool testRagdoll();

// Headless suites: everything but the GL renderer. True = all passed.
bool runHeadless()
{
    return runRhi() && runEditorSettings() && runTerrainAssets() && runScenes() && runDescriptions() && runAssetStore() && testAssets() && testAnimation() && testIk() && testFootIk() && testPhysics()
        && testPlayer() && testSceneGraph() && testAvatarEcs() && testRagdoll();
}
// M1a asset-layer check: parse the models from the 2017 project and log stats.
// Returns false on failure so the selftest exits with code 1.
bool testAssets()
{
    namespace fs = std::filesystem;
    const fs::path assetsDir{CANDY_ASSETS_DIR};

    bool ok = true;

    auto dragon = engine::Model::loadFromFile((assetsDir / "objects/dragon/ganfaul_m_aure.dae").generic_string());
    if (!dragon) {
        engine::Log::error("dragon load failed: {}", dragon.error().message);
        ok = false;
    } else {
        auto& model = *dragon;
        for (const char* clip : {"Idle.dae", "Walking.dae", "Walking Backwards.dae"}) {
            if (auto r = model.loadAnimations((assetsDir / "objects/dragon" / clip).generic_string()); !r) {
                engine::Log::error("{} failed: {}", clip, r.error().message);
                ok = false;
            }
        }
        for (const auto& a : model.animations()) {
            engine::Log::info("anim '{}': {:.1f} ticks, {:.1f} tps, {} channels",
                a.name, a.duration, a.ticksPerSecond, a.channels.size());
        }
    }

    auto tree = engine::Model::loadFromFile((assetsDir / "objects/tree/conifer_macedonian_pine.fbx").generic_string());
    if (!tree) {
        engine::Log::error("tree load failed: {}", tree.error().message);
        ok = false;
    } else {
        const auto& firstMesh = tree->meshes().front();
        engine::Log::info("tree mesh '{}': {} vertices, {} indices, aabb x[{:.2f}..{:.2f}] y[{:.2f}..{:.2f}] z[{:.2f}..{:.2f}]",
            firstMesh.name, firstMesh.vertices.size(), firstMesh.indices.size(),
            firstMesh.aabb.min.x, firstMesh.aabb.max.x,
            firstMesh.aabb.min.y, firstMesh.aabb.max.y,
            firstMesh.aabb.min.z, firstMesh.aabb.max.z);
    }

    return ok;
}

// M1b checks: animation evaluation and physics simulation.
// Each returns false on failure so the selftest exits with 1.
bool testAnimation()
{
    namespace fs = std::filesystem;
    const fs::path assetsDir{CANDY_ASSETS_DIR};

    auto dragon = engine::Model::loadFromFile((assetsDir / "objects/dragon/ganfaul_m_aure.dae").generic_string());
    if (!dragon) {
        engine::Log::error("testAnimation: dragon load failed: {}", dragon.error().message);
        return false;
    }
    for (const char* clip : {"Idle.dae", "Walking.dae", "Walking Backwards.dae"}) {
        if (auto r = dragon->loadAnimations((assetsDir / "objects/dragon" / clip).generic_string()); !r) {
            engine::Log::error("testAnimation: {} failed: {}", clip, r.error().message);
            return false;
        }
    }

    engine::Animator animator{*dragon};
    if (animator.clipCount() != 4) {
        engine::Log::error("testAnimation: expected 4 clips, got {}", animator.clipCount());
        return false;
    }

    // Compare parallel Y-only sampling with serial full-vector skinning
    // through the live playback path. Also verify sampling leaves it intact.
    engine::Animator serial{*dragon};
    animator.play(2);
    animator.update(0.125F);
    const auto savedPalette = std::vector<glm::mat4>{animator.bonePalette().begin(), animator.bonePalette().end()};
    for (size_t clip = 0; clip < animator.clipCount(); ++clip) {
        constexpr int samples = 24;
        const auto& animation = dragon->animations()[clip];
        const float seconds = animation.duration
            / (animation.ticksPerSecond > 0.0F ? animation.ticksPerSecond : 25.0F);
        float expected = std::numeric_limits<float>::max();
        for (int sample = 0; sample < samples; ++sample) {
            serial.play(clip);
            serial.update(seconds * static_cast<float>(sample) / static_cast<float>(samples));
            for (const auto& mesh : dragon->meshes()) {
                for (const auto& vertex : mesh.vertices) {
                    if (vertex.boneWeights[0] == 0.0F && vertex.boneWeights[1] == 0.0F
                        && vertex.boneWeights[2] == 0.0F && vertex.boneWeights[3] == 0.0F) {
                        expected = std::min(expected, vertex.position.y);
                        continue;
                    }
                    glm::vec4 skinned{0.0F};
                    for (int weight = 0; weight < 4; ++weight) {
                        if (vertex.boneIds[weight] >= 0 && vertex.boneWeights[weight] > 0.0F) {
                            skinned += vertex.boneWeights[weight]
                                * (serial.bonePalette()[static_cast<size_t>(vertex.boneIds[weight])]
                                    * glm::vec4{vertex.position, 1.0F});
                        }
                    }
                    expected = std::min(expected, skinned.y);
                }
            }
        }
        const float actual = animator.clipLowestPoint(clip, samples);
        if (!std::isfinite(actual) || std::abs(expected - actual) > 1e-4F) {
            engine::Log::error("testAnimation: clip {} lowest point: reference {}, parallel {}", clip, expected, actual);
            return false;
        }
    }
    if (animator.currentClip() != 2 || animator.currentTime() != 0.125F
        || !std::equal(savedPalette.begin(), savedPalette.end(), animator.bonePalette().begin())
        || animator.clipLowestPoint(animator.clipCount()) != 0.0F
        || animator.clipLowestPoint(0, 0) != 0.0F) {
        engine::Log::error("testAnimation: lowest point sampling changed live playback or invalid input handling");
        return false;
    }

    const int boneCount = dragon->boneCount();
    const auto countAnimated = [&animator]() {
        int nonIdentity = 0;
        for (const auto& m : animator.bonePalette()) {
            if (glm::length(glm::vec3{m[3]}) > 1e-3F || glm::abs(m[0].x - 1.0F) > 1e-4F) {
                ++nonIdentity;
            }
        }
        return nonIdentity;
    };

    animator.play(1); // Idle
    for (int i = 0; i < 30; ++i) {
        animator.update(1.0F / 60.0F);
    }
    const int animatedIdle = countAnimated();

    animator.crossFadeTo(2); // Walking
    for (int i = 0; i < 30; ++i) {
        animator.update(1.0F / 60.0F);
    }
    const int animatedWalk = countAnimated();

    // Skeleton-based capsule fit (height = Head.y - Foot.y, radius = half the
    // hips->foot leg length) must produce a sane capsule from THIS rig — it
    // feeds the game's player collider. The model's units are large (bind
    // height ~170), so also verify the world-scale fit (~1.8 m total) that
    // the game derives alongside its mesh-AABB scale.
    const engine::CapsuleFit rigFit = engine::capsuleFitFromRig(*dragon, 1.0F, 0.4F);
    const float rigTotal = rigFit.height + 2.0F * rigFit.radius;
    const engine::CapsuleFit worldFit = engine::capsuleFitFromRig(*dragon, 1.8F / rigTotal, 0.4F);
    const float worldTotal = worldFit.height + 2.0F * worldFit.radius;
    engine::Log::info("testAnimation: rig capsule fit: radius {:.3f}, cylinder {:.3f} (total {:.3f}); world fit: radius {:.3f}, cylinder {:.3f} (total {:.3f})",
        rigFit.radius, rigFit.height, rigTotal, worldFit.radius, worldFit.height, worldTotal);

    engine::Log::info("testAnimation: {} bones, animated in idle {} / walk {}",
        boneCount, animatedIdle, animatedWalk);
    return animator.bonePalette().size() == static_cast<size_t>(boneCount) && animatedIdle >= boneCount / 2
        && animatedWalk >= boneCount / 2 && rigFit.radius > 0.02F && rigFit.radius <= 0.4F + 1e-3F
        && rigFit.height > 4.0F * rigFit.radius && worldTotal > 1.6F && worldTotal < 2.0F
        && worldFit.radius > 0.1F;
}

// IK reach: the analytic two-bone solver (landing the wrist ON reachable
// targets, staying rigid under unreachable ones, weight 0 = strict no-op) and
// the physics sensor's collision clamping (prop box, dynamic body
// identification, terrain heightfield, already-inside fallback). Pure CPU.
bool testIk()
{
    namespace fs = std::filesystem;
    const fs::path assetsDir{CANDY_ASSETS_DIR};

    auto dragon = engine::Model::loadFromFile((assetsDir / "objects/dragon/ganfaul_m_aure.dae").generic_string());
    if (!dragon) {
        engine::Log::error("testIk: dragon load failed: {}", dragon.error().message);
        return false;
    }
    if (auto r = dragon->loadAnimations((assetsDir / "objects/dragon/Walking.dae").generic_string()); !r) {
        engine::Log::error("testIk: Walking.dae failed: {}", r.error().message);
        return false;
    }

    engine::Animator animator{*dragon};
    animator.play(1); // Walking — visibly bent arms give the solver real pole data
    for (int i = 0; i < 30; ++i) {
        animator.update(1.0F / 60.0F);
    }

    engine::TwoBoneIk ik;
    if (!ik.attach(animator, "RightArm", "RightForeArm", "RightHand")) {
        engine::Log::error("testIk: arm chain bones not found");
        return false;
    }

    // Game-like avatar transform (translation + rigid): all targets derive
    // from the pose through the same node -> world conversion, so the units
    // cancel out of the assertions.
    const glm::mat4 modelToWorld = glm::translate(glm::mat4{1.0F}, glm::vec3{2.0F, 0.5F, -3.0F});
    const glm::mat4& g2w = modelToWorld;
    const auto worldOf = [&](int node) {
        return glm::vec3{g2w * animator.nodeGlobalTransform(node)[3]};
    };

    const glm::vec3 shoulder = worldOf(ik.chain().root);
    const glm::vec3 elbow = worldOf(ik.chain().mid);
    const glm::vec3 wrist = worldOf(ik.chain().end);
    const float upper = glm::length(elbow - shoulder);
    const float fore = glm::length(wrist - elbow);
    const float span = upper + fore;
    const float tol = 0.02F * span;

    const auto trsEqual = [](const engine::Animator::Trs& a, const engine::Animator::Trs& b) {
        constexpr float eps = 1e-5F;
        return glm::all(glm::lessThanEqual(glm::abs(a.translation - b.translation), glm::vec3{eps}))
            && glm::abs(glm::dot(a.rotation, b.rotation)) > 1.0F - eps
            && glm::all(glm::lessThanEqual(glm::abs(a.scaling - b.scaling), glm::vec3{eps}));
    };

    // 1) Reachable target: wrist lands ON it, both segments stay rigid.
    {
        const glm::vec3 target = shoulder + glm::normalize(glm::vec3{0.3F, -0.4F, 0.8F}) * (0.75F * span);
        std::vector<engine::Animator::Trs> pose = animator.snapshotPose();
        const int leftArm = animator.nodeIndexForBone("LeftArm");
        const engine::Animator::Trs untouched = pose[static_cast<size_t>(leftArm)];
        ik.solve(animator, modelToWorld, target, 1.0F, pose);
        animator.commitPose(pose);

        const glm::vec3 wristNow = worldOf(ik.chain().end);
        const glm::vec3 elbowNow = worldOf(ik.chain().mid);
        const float miss = glm::length(wristNow - target);
        const float upperNow = glm::length(elbowNow - shoulder);
        const float foreNow = glm::length(wristNow - elbowNow);
        engine::Log::info("testIk: reachable miss {:.5f} (tol {:.5f}), segments {:.4f}/{:.4f} -> {:.4f}/{:.4f}",
            miss, tol, upper, fore, upperNow, foreNow);
        if (miss > tol || glm::abs(upperNow - upper) > tol || glm::abs(foreNow - fore) > tol
            || !trsEqual(pose[static_cast<size_t>(leftArm)], untouched)) {
            engine::Log::error("testIk: reachable solve failed");
            return false;
        }
    }

    // 2) Unreachable target: full extension pointing at it, never stretched.
    {
        const glm::vec3 dir = glm::normalize(glm::vec3{0.5F, 0.6F, -0.4F});
        const glm::vec3 target = shoulder + dir * (10.0F * span);
        std::vector<engine::Animator::Trs> pose = animator.snapshotPose();
        ik.solve(animator, modelToWorld, target, 1.0F, pose);
        animator.commitPose(pose);

        const glm::vec3 wristNow = worldOf(ik.chain().end);
        const float reach = glm::length(wristNow - shoulder);
        const float aim = glm::dot(glm::normalize(wristNow - shoulder), dir);
        engine::Log::info("testIk: unreachable reach {:.4f} of span {:.4f}, aim {:.5f}", reach, span, aim);
        if (glm::abs(reach - span) > tol || aim < 0.999F) {
            engine::Log::error("testIk: unreachable solve failed");
            return false;
        }
    }

    // 3) Weight 0 is a strict no-op (the fade-in starts from the clip pose).
    {
        std::vector<engine::Animator::Trs> pose = animator.snapshotPose();
        const auto copy = pose;
        ik.solve(animator, modelToWorld, shoulder, 0.0F, pose);
        for (size_t node = 0; node < pose.size(); ++node) {
            if (!trsEqual(pose[node], copy[node])) {
                engine::Log::error("testIk: weight-0 solve modified node {}", node);
                return false;
            }
        }
    }

    // 4) Physics sensor: a prop box blocks the reach at its surface (+ hand
    // radius); dynamic hits identify their body for the impulse path; the
    // terrain clamps analytically; an already-inside target holds at `from`.
    {
        engine::PhysicsWorld physics;
        const engine::Terrain terrain = engine::Terrain::makePlainWithRamp(); // flat y = 0 plain
        physics.addStaticTerrain(terrain);
        physics.spawnBody({engine::PhysicsBodyDesc::Shape::Box, {0.0F, 1.0F, 0.0F}, {0.5F, 0.5F, 0.5F}, 0.0F});

        const auto front
            = physics.clampSphereTarget(glm::vec3{0.0F, 1.0F, 3.0F}, glm::vec3{0.0F, 1.0F, 0.0F}, 0.05F);
        const auto side
            = physics.clampSphereTarget(glm::vec3{3.0F, 1.0F, 0.0F}, glm::vec3{0.0F, 1.0F, 0.0F}, 0.05F);
        engine::Log::info("testIk: box clamp front z {:.3f} (want 0.550), side x {:.3f}, body {}",
            front.position.z, side.position.x, front.body.GetIndexAndSequenceNumber());
        if (!front.clamped || glm::abs(front.position.z - 0.55F) > 0.01F || !front.body.IsInvalid()
            || !side.clamped || glm::abs(side.position.x - 0.55F) > 0.01F) {
            engine::Log::error("testIk: static box clamp failed");
            return false;
        }

        physics.spawnBody({engine::PhysicsBodyDesc::Shape::Box, {10.0F, 1.0F, 10.0F}, {0.5F, 0.5F, 0.5F}, 1.0F});
        const auto punch = physics.clampSphereTarget(
            glm::vec3{10.0F, 1.0F, 13.0F}, glm::vec3{10.0F, 1.0F, 10.0F}, 0.05F);
        if (punch.body.IsInvalid() || physics.world()->GetBodyInterface().GetMotionType(punch.body) != JPH::EMotionType::Dynamic) {
            engine::Log::error("testIk: dynamic clamp did not identify its body");
            return false;
        }

        const auto ground = physics.clampSphereTarget(
            glm::vec3{5.0F, 3.0F, 5.0F}, glm::vec3{5.0F, -5.0F, 5.0F}, 0.05F);
        // Radius-aware rest on the surface: the sweep contacts at center =
        // radius above ground (0.05), the analytic clamp at skin (0.01) +
        // radius (0.06). The old skin-only analytic lift (0.02) buried the
        // hand ball radius - skin into the terrain and must fail this bound.
        engine::Log::info("testIk: terrain clamp y {:.3f} (want 0.045..0.075)", ground.position.y);
        if (!ground.clamped || ground.position.y < 0.045F || ground.position.y > 0.075F) {
            engine::Log::error("testIk: terrain clamp failed (y {:.3f})", ground.position.y);
            return false;
        }

        const auto inside = physics.clampSphereTarget(
            glm::vec3{0.0F, 1.0F, 0.0F}, glm::vec3{0.0F, 1.0F, 0.1F}, 0.05F);
        if (!inside.clamped || glm::length(inside.position - glm::vec3{0.0F, 1.0F, 0.0F}) > 0.01F) {
            engine::Log::error("testIk: inside-target fallback failed");
            return false;
        }
    }

    engine::Log::info("testIk passed");
    return true;
}

// Foot grounding: the legs' share of the IK pass (see FootGrounding). A
// reference animator runs the same Walking clip with no pass, so every frame
// compares the grounded ankles against the walk cycle's own answer. Per-foot
// contract, on every frame of both scenarios:
//   - two-way within the band: an unplanted (airborne) foot is never pressed
//     down (dy >= -10 mm); a planted foot rides the sensor's answer (lift in
//     [-0.20, +0.35] m — no snapping to the target), no XZ drift (<= 5 mm);
//   - planted feet keep the sensor's skin clearance above the LOCAL terrain
//     height (heightAt), which is the whole point on a slope.
// Scenario 1 is the flat plain (near a no-op — the band only trims the
// stride's near-ground ankles); scenario 2 straddles the mound flank's
// gradient, so the capsule anchor buries the up-slope foot and the pass MUST
// engage.
bool testFootIk()
{
    namespace fs = std::filesystem;
    const fs::path assetsDir{CANDY_ASSETS_DIR};

    auto dragon = engine::Model::loadFromFile((assetsDir / "objects/dragon/ganfaul_m_aure.dae").generic_string());
    if (!dragon) {
        engine::Log::error("testFootIk: dragon load failed: {}", dragon.error().message);
        return false;
    }
    if (auto r = dragon->loadAnimations((assetsDir / "objects/dragon/Walking.dae").generic_string()); !r) {
        engine::Log::error("testFootIk: Walking.dae failed: {}", r.error().message);
        return false;
    }

    if (auto r = dragon->loadAnimations((assetsDir / "objects/dragon/Idle.dae").generic_string()); !r) {
        return false;
    }

    // Same fit as the game loop: 1.8 m tall, XZ-centered, walking sole anchored.
    const engine::Aabb bind = engine::generateAabb(*dragon);
    const float scale = 1.8F / glm::max(2.0F * bind.halfExtents.y, 1e-3F);
    const float bindBottom = bind.center.y - bind.halfExtents.y;

    engine::Animator animator{*dragon};  // grounded by the foot pass
    engine::Animator reference{*dragon}; // the clips alone — the yardstick
    animator.play(1);
    reference.play(1);
    for (int i = 0; i < 30; ++i) { // into the stride
        animator.update(1.0F / 60.0F);
        reference.update(1.0F / 60.0F);
    }

    engine::FootGrounding feet;
    engine::TwoBoneIk leftChain, rightChain;
    if (!feet.attach(animator, *dragon, scale, bindBottom)
        || !leftChain.attach(animator, "LeftUpLeg", "LeftLeg", "LeftFoot")
        || !rightChain.attach(animator, "RightUpLeg", "RightLeg", "RightFoot")) {
        engine::Log::error("testFootIk: leg chains did not resolve");
        return false;
    }

    const auto ankleOf = [](const engine::Animator& of, const glm::mat4& m2w,
                            const engine::TwoBoneIk& chain) {
        return glm::vec3{m2w * of.nodeGlobalTransform(chain.chain().end)[3]};
    };

    const float anchorY = animator.clipLowestPoint(1); // the game loop's walking anchor
    const glm::mat4 fit = glm::scale(glm::mat4{1.0F}, glm::vec3{scale})
        * glm::translate(glm::mat4{1.0F}, glm::vec3{-bind.center.x, -anchorY, -bind.center.z});

    // Skinned sample points (the clipLowestPoint palette math verbatim, every
    // 13th vertex): the pass must never move the GEOMETRY beyond its lift
    // budget and must never push it through the terrain — ankles, node scales
    // and the palette can each look sane while the skinned vertices stretch
    // away or sink into the hill.
    struct BoneRef {
        int boneId;
        int node;
        const glm::mat4* offset;
    };
    std::vector<BoneRef> boneRefs;
    for (const auto& [name, info] : dragon->bones()) {
        const int node = animator.nodeIndexForBone(name);
        if (node >= 0) {
            boneRefs.push_back({info.id, node, &info.offsetMatrix});
        }
    }
    const auto skinnedPoints = [&](const engine::Animator& of) {
        std::vector<glm::mat4> globals(static_cast<size_t>(of.nodeCount()), glm::mat4{1.0F});
        std::vector<glm::mat4> palette(static_cast<size_t>(dragon->boneCount()), glm::mat4{1.0F});
        const auto pose = of.snapshotPose();
        for (int i = 0; i < of.nodeCount(); ++i) {
            const int parent = of.nodeParentIndex(i);
            const glm::mat4 parentGlobal
                = parent >= 0 ? globals[static_cast<size_t>(parent)] : glm::mat4{1.0F};
            const auto& trs = pose[static_cast<size_t>(i)];
            glm::mat4 local = glm::translate(glm::mat4{1.0F}, trs.translation);
            local *= glm::mat4_cast(trs.rotation);
            local = glm::scale(local, trs.scaling);
            globals[static_cast<size_t>(i)] = parentGlobal * local;
        }
        for (const auto& ref : boneRefs) {
            palette[static_cast<size_t>(ref.boneId)]
                = globals[static_cast<size_t>(ref.node)] * *ref.offset;
        }
        std::vector<glm::vec3> points;
        for (const auto& mesh : dragon->meshes()) {
            for (size_t v = 0; v < mesh.vertices.size(); v += 13) {
                const auto& vertex = mesh.vertices[v];
                if (vertex.boneWeights[0] == 0.0F && vertex.boneWeights[1] == 0.0F
                    && vertex.boneWeights[2] == 0.0F && vertex.boneWeights[3] == 0.0F) {
                    points.push_back(vertex.position); // unskinned: bind pose
                    continue;
                }
                glm::vec4 skinned{0.0F};
                for (int w = 0; w < 4; ++w) {
                    if (vertex.boneIds[w] >= 0 && vertex.boneWeights[w] > 0.0F) {
                        skinned += vertex.boneWeights[w]
                            * (palette[static_cast<size_t>(vertex.boneIds[w])]
                                * glm::vec4{vertex.position, 1.0F});
                    }
                }
                points.push_back(glm::vec3{skinned});
            }
        }
        return points;
    };

    int plantFrames = 0;
    float maxLift = 0.0F;
    float maxSink = 0.0F;
    float maxHop = 0.0F;
    glm::vec3 worstSinkReport{0.0F};
    const auto runStride = [&](engine::PhysicsWorld& world, const engine::Terrain& terrain,
                             const glm::vec3& feetPos, float yawDeg, int frames,
                             const glm::vec3& velocity = glm::vec3{0.0F},
                             float sinkBound = 0.05F, int warmUp = 0,
                             float turnSpeed = 0.0F, bool walking = true) {
        plantFrames = 0;
        maxLift = 0.0F;
        maxSink = 0.0F;
        maxHop = 0.0F;
        worstSinkReport = glm::vec3{0.0F};
        feet.tuning().guardReleases = 0;
        glm::vec3 gotPrev[2] = {glm::vec3{0.0F}, glm::vec3{0.0F}};
        glm::vec3 refPrev[2] = {glm::vec3{0.0F}, glm::vec3{0.0F}};
        const glm::mat4 clipFit = walking ? fit
            : glm::scale(glm::mat4{1.0F}, glm::vec3{scale})
                * glm::translate(glm::mat4{1.0F}, glm::vec3{-bind.center.x,
                    -animator.clipLowestPoint(animator.currentClip()), -bind.center.z});
        const float anchorClearance = walking ? 0.0F
            : feetPos.y - terrain.heightAt(feetPos.x, feetPos.z);
        for (int i = 0; i < frames; ++i) {
            // The anchor advances with `velocity` (m/s, scaled by the test's
            // fixed 1/60 dt) and follows the terrain (the in-place scenarios
            // pass a zero velocity and re-sample the same height every frame —
            // semantics unchanged).
            const float advanceX = velocity.x * static_cast<float>(i + 1) / 60.0F;
            const float advanceZ = velocity.z * static_cast<float>(i + 1) / 60.0F;
            const glm::vec3 pos{feetPos.x + advanceX,
                terrain.heightAt(feetPos.x + advanceX, feetPos.z + advanceZ) + anchorClearance,
                feetPos.z + advanceZ};
            const glm::mat4 m2w = glm::translate(glm::mat4{1.0F}, pos)
                * glm::rotate(glm::mat4{1.0F}, glm::radians(yawDeg + turnSpeed * static_cast<float>(i) / 60.0F),
                    glm::vec3{0.0F, 1.0F, 0.0F}) * clipFit;
            animator.update(1.0F / 60.0F);
            reference.update(1.0F / 60.0F);
            const glm::vec3 ref[2] = {ankleOf(reference, m2w, leftChain),
                ankleOf(reference, m2w, rightChain)};
            feet.update(animator, m2w, &world, 1.0F / 60.0F, walking);
            const glm::vec3 got[2] = {ankleOf(animator, m2w, leftChain),
                ankleOf(animator, m2w, rightChain)};
            const bool planted[2] = {feet.tuning().leftPlanted, feet.tuning().rightPlanted};
            for (int foot = 0; foot < 2; ++foot) {
                const float lift = got[foot].y - ref[foot].y;
                maxLift = glm::max(maxLift, lift);
                plantFrames += planted[foot] ? 1 : 0;
                // The contact pivot intentionally shifts the ankle up-slope
                // (up to ~soleOffset*sin(maxRoll) ≈ 2 cm) and dips its height
                // a few mm — the bounds keep runaway targets caught while
                // allowing that.
                const float xzShift = glm::length(
                    glm::vec2{got[foot].x - ref[foot].x, got[foot].z - ref[foot].z});
                const float weight = foot == 0 ? feet.tuning().leftWeight
                                               : feet.tuning().rightWeight;
                // "Never press an AIRBORNE foot down" applies to a FULLY free
                // foot (weight 0): dy >= -10 mm. A foot in a RELEASE fade
                // (unplanted, weight fading out) is easing the rate-limited
                // target home from its plant depth — the same per-frame delta
                // bound as a plant's approach, with an absolute floor at the
                // band's depth: it may sit up to plantBand below the clip's
                // ankle while fading, never deeper. A CLAMPED (ground-touching)
                // foot follows dipping terrain down — the walk-forward
                // scenario crosses ripples where ground+clearance sits below
                // the clip's hover height, and pressing to the surface is the
                // pass's job (the per-frame delta is what the hop contract
                // bounds). The upper bound: the rate limiter already bounds
                // the per-frame approach, so 0.55 only catches runaway
                // targets — a legitimate DESCENT ride (a stance foot on
                // ground rising behind the anchor: the plateau edge, then
                // every stance frame of a 29 deg descent) lifts the ankle
                // until rideCap releases it (~0.30 + one frame's approach).
                const bool fading = !planted[foot] && weight > 0.01F;
                // The fading bound: a ride RELEASE hands the foot back to
                // the clip through the solve's weight blend, which carries
                // the end along an ARC — its deviation scales with the
                // correction's magnitude (observed 0.104 at a 0.30 m ride,
                // ~0.6x the correction; rideCap 0.30 bounds it ~0.18 worst
                // case). It is a smooth knee-bend, not a teleport; 0.05
                // there would fail every legitimate release. Planted and
                // free feet keep the tight 0.05 (their corrections are
                // small).
                const float xzLimit = fading ? 0.15F : 0.05F;
                const bool bounded = planted[foot]
                    ? (lift >= -0.20F && lift <= 0.55F && xzShift <= xzLimit)
                    : (fading
                          ? (lift >= -0.12F && lift <= 0.55F && xzShift <= xzLimit)
                          : (lift >= -0.01F && lift <= 0.35F && xzShift <= xzLimit));
                const bool soleAbove = !planted[foot]
                    || got[foot].y >= terrain.heightAt(got[foot].x, got[foot].z) + 0.02F;
                // warmUp: the spawn pose is the clip's authored phase-0 pose
                // dropped onto the terrain as-is — on a slope its toe pokes
                // before the pass's first update has even run (scenario 4
                // starts mid-ramp). Contracts are steady-state; skip the
                // spawn frames (the metrics still accumulate for logging).
                if ((i >= warmUp) && (!bounded || !soleAbove)) {
                    engine::Log::error(
                        "testFootIk: ankle contract violated (frame {}, foot {}, lift {:.3f}, xz {:.3f}) got ({:.2f}, {:.2f}, {:.2f}) ref ({:.2f}, {:.2f}, {:.2f}) planted {} w {:.2f}",
                        i, foot, lift, xzShift, got[foot].x, got[foot].y,
                        got[foot].z, ref[foot].x, ref[foot].y, ref[foot].z,
                        planted[foot], weight);
                    return false;
                }

                // Hop contract: on top of the clip's own ankle motion the pass
                // may add at most liftRate*dt per frame (the rate-limited
                // target) plus a slop for the roll's ~2 cm up-slope shift — a
                // one-frame foot teleport at the stride's far point (sensor
                // spikes on rising ground) is exactly the in-game hop.
                if (i > 0 && i >= warmUp) {
                    const float hop = glm::length(
                        (got[foot] - gotPrev[foot]) - (ref[foot] - refPrev[foot]));
                    maxHop = glm::max(maxHop, hop);
                    // The fading release hands the foot back through the
                    // solve's weight-blend arc: its per-frame motion scales
                    // with the correction (rideCap-bounded ~0.09/frame) — a
                    // real pop teleports the whole correction in one frame.
                    const float hopSlop = fading ? 0.10F : 0.03F;
                    if (hop > feet.tuning().liftRate / 60.0F + hopSlop) {
                        engine::Log::error(
                            "testFootIk: ankle hop contract violated (frame {}, foot {}, hop {:.3f} m)",
                            i, foot, hop);
                        return false;
                    }
                }
                gotPrev[foot] = got[foot];
                refPrev[foot] = ref[foot];
            }

            // Scale-preservation regression: the roll rewrites the foot
            // node's local BASIS, and a scale mistake there (quat_cast on the
            // rig-scaled globals, the mid inverse applied twice) leaves the
            // ankle ORIGIN exactly where the position contract above wants it
            // while baking a ~25x factor into the foot's local scaling — the
            // skinned feet render landscape-sized. The pass must leave the
            // chain nodes' scale identical to the clip's.
            const auto groundedPose = animator.snapshotPose();
            const auto referencePose = reference.snapshotPose();
            for (const int node : {leftChain.chain().end, rightChain.chain().end}) {
                const glm::vec3 drift = groundedPose[static_cast<size_t>(node)].scaling
                    - referencePose[static_cast<size_t>(node)].scaling;
                if (glm::length(drift) > 1e-4F) {
                    const glm::vec3 grounded = groundedPose[static_cast<size_t>(node)].scaling;
                    const glm::vec3 clip = referencePose[static_cast<size_t>(node)].scaling;
                    engine::Log::error(
                        "testFootIk: foot node {} local scale drifted: grounded ({:.4f}, {:.4f}, {:.4f}) vs clip ({:.4f}, {:.4f}, {:.4f}), |drift| {:.6f}",
                        node, grounded.x, grounded.y, grounded.z, clip.x, clip.y, clip.z,
                        glm::length(drift));
                    return false;
                }
            }

            // Skinned-geometry net (every 4th frame), two layers:
            // 1) poisoning: a grounded-vs-clip per-point drift beyond ~35
            //    model units (~30 cm) — the landscape-sized class of bug,
            //    which ankle positions and node scales both miss (legit rolls
            //    and the lift budget stay far under it);
            // 2) terrain: no sampled vertex may sink below the terrain surface
            //    under it (0.05 m slop) — the "feet poking through the ground"
            //    contract the pass exists to uphold.
            if (i % 4 == 0 && i >= warmUp) {
                const auto refPoints = skinnedPoints(reference);
                const auto gotPoints = skinnedPoints(animator);
                float worstDrift = 0.0F;
                float worstSink = 0.0F;
                float refSink = 0.0F;
                glm::vec3 worstSinkPoint{0.0F};
                for (size_t v = 0; v < gotPoints.size() && v < refPoints.size(); ++v) {
                    const glm::vec3 drift = glm::abs(gotPoints[v] - refPoints[v]);
                    worstDrift = glm::max(worstDrift, glm::max(drift.x, glm::max(drift.y, drift.z)));
                    const glm::vec3 world{m2w * glm::vec4{gotPoints[v], 1.0F}};
                    const float sink = terrain.heightAt(world.x, world.z) - world.y;
                    // The clip's OWN sink this frame: on a descent the
                    // level-authored clip sinks its stance feet into the
                    // slope (a level anchor + a long stride at 8 m/s) — the
                    // pass can lift a planted foot but cannot unbury the
                    // leg. The sink contract is RELATIVE: the pass must not
                    // sink worse than the clip itself (plus 5 cm of slop for
                    // the roll's lever), floored at the absolute sinkBound.
                    const glm::vec3 refWorld{m2w * glm::vec4{refPoints[v], 1.0F}};
                    refSink = glm::max(refSink,
                        terrain.heightAt(refWorld.x, refWorld.z) - refWorld.y);
                    if (sink > worstSink) {
                        worstSink = sink;
                        worstSinkPoint = world;
                    }
                    if (sink > maxSink) {
                        maxSink = sink;
                        worstSinkReport = world;
                    }
                }
                // The drift budget scales with the frame's legitimate ankle
                // lift: riding a slope behind the anchor (the descent's
                // plateau edge) lifts a trailing foot 0.2-0.3 m, and the
                // leg's knee/shin points legitimately displace ~1.5x the
                // ankle lift with it. The 35-unit floor still catches the
                // landscape-sized poisoning class whenever the lift is small;
                // a real poisoning bug moves points by whole meters.
                const float driftBudget = 35.0F
                    + 150.0F * glm::max(got[0].y - ref[0].y, got[1].y - ref[1].y);
                const float sinkLimit = glm::max(sinkBound, refSink + 0.05F);
                if (worstDrift > driftBudget || worstSink > sinkLimit) {
                    engine::Log::error(
                        "testFootIk: skinned geometry net (frame {}: drift {:.3f} units, sink {:.3f} m at ({:.2f}, {:.2f}, {:.2f})) L: planted {} w {:.2f} got ({:.2f}, {:.2f}, {:.2f}) ref ({:.2f}, {:.2f}, {:.2f}) lift {:+.3f} | R: planted {} w {:.2f} got ({:.2f}, {:.2f}, {:.2f}) ref ({:.2f}, {:.2f}, {:.2f}) lift {:+.3f}",
                        i, worstDrift, worstSink, worstSinkPoint.x, worstSinkPoint.y,
                        worstSinkPoint.z,
                        planted[0], feet.tuning().leftWeight, got[0].x, got[0].y, got[0].z,
                        ref[0].x, ref[0].y, ref[0].z, got[0].y - ref[0].y,
                        planted[1], feet.tuning().rightWeight, got[1].x, got[1].y, got[1].z,
                        ref[1].x, ref[1].y, ref[1].z, got[1].y - ref[1].y);
                    return false;
                }
            }
        }
        return true;
    };

    // 1) Flat plain: near a no-op — the walk cycle owns the pose; the band
    //    trims the clip's planted/near-ground ankles to the sensor skin.
    {
        const engine::Terrain terrain = engine::Terrain::makePlainWithRamp();
        engine::PhysicsWorld world;
        world.addStaticTerrain(terrain);
        if (!runStride(world, terrain, {0.0F, 0.0F, 30.0F}, 0.0F, 120)) {
            return false;
        }
        engine::Log::info(
            "testFootIk: plain — {} plant frames, max lift {:.3f} m, max hop {:.3f} m, max sink {:.3f} m at ({:.1f}, {:.1f}, {:.1f})",
            plantFrames, maxLift, maxHop, maxSink, worstSinkReport.x, worstSinkReport.y,
            worstSinkReport.z);
    }

    // 2) Mound flank NE of spawn (r ~ 27 from the mound center, ~16 deg of
    //    grade), feet straddling the gradient: the anchor buries the
    //    up-slope foot — the pass must engage and plant it.
    {
        const engine::Terrain terrain = engine::Terrain::makeHills();
        engine::PhysicsWorld world;
        world.addStaticTerrain(terrain);
        const glm::vec3 feetPos{87.0F, terrain.heightAt(87.0F, -70.0F), -70.0F};
        // Scenario isolation: the feet object carries the previous scenario's
        // planted state (weight, rate-limited target) across worlds — a fresh
        // anchor at a different height would drag the stale target through
        // the reach guard for the whole fade before the first plant re-arms.
        // In-game the same path is the ragdoll restore; here it is teleport
        // hygiene.
        feet.resetForRagdoll();
        // sinkBound 0.08: the planted foot now also rides the band DOWN (the
        // two-way plant), and the clip's own toe lever pokes the 16 deg
        // flank by sin(16 deg)*0.22 ≈ 0.061 — the same allowance class as the
        // steep face's 0.12 at 29 deg (scenario 4 below).
        if (!runStride(world, terrain, feetPos, 0.0F, 120, glm::vec3{0.0F}, 0.08F)) {
            return false;
        }
        engine::Log::info(
            "testFootIk: mound flank — {} plant frames, max lift {:.3f} m, max hop {:.3f} m, max sink {:.3f} m at ({:.1f}, {:.1f}, {:.1f})",
            plantFrames, maxLift, maxHop, maxSink, worstSinkReport.x, worstSinkReport.y,
            worstSinkReport.z);
        if (plantFrames == 0) {
            engine::Log::error("testFootIk: no plant engaged on the slope — burial unfixed");
            return false;
        }
    }

    // 3) Walk forward across the mound flank (the in-game complaint: the legs
    //    hop at the stride's far point when crossing rising ground). The
    //    anchor advances at the GAME's walk speed — walkSpeed = 8 m/s
    //    (PlayerController) — through the flank's gradient and ripple
    //    crests while the walk cycle plays; at this speed the ground under
    //    the sliding stance XZ can outrun liftRate, the leg stretches and
    //    TwoBoneIk's reach clamp snaps the foot up with the body — the hop
    //    the reach guard in FootGrounding::updateFoot exists to prevent.
    //    The hop contract inside runStride bounds any one-frame foot
    //    teleport (sensor spikes AND the reach snap) per frame.
    {
        const engine::Terrain terrain = engine::Terrain::makeHills();
        engine::PhysicsWorld world;
        world.addStaticTerrain(terrain);
        const glm::vec3 feetPos{22.0F, terrain.heightAt(22.0F, -70.0F), -70.0F};
        feet.resetForRagdoll(); // scenario isolation (see scenario 2)
        // sinkBound 0.10: the same toe-lever allowance as scenario 2, deeper
        // on the move — the band's press reaches ~0.10 at the flank's widest
        // straddle and the clip's own push-off toe curls below the sole plane
        // (sin(16 deg)*0.22 ≈ 0.061 on top).
        if (!runStride(world, terrain, feetPos, 0.0F, 240, {8.0F, 0.0F, 0.0F}, 0.10F)) {
            return false;
        }
        engine::Log::info(
            "testFootIk: walk forward (mound flank) — {} plant frames, max lift {:.3f} m, max hop {:.3f} m, max sink {:.3f} m, {} guard releases at ({:.1f}, {:.1f}, {:.1f})",
            plantFrames, maxLift, maxHop, maxSink, feet.tuning().guardReleases,
            worstSinkReport.x, worstSinkReport.y, worstSinkReport.z);
        if (plantFrames == 0) {
            engine::Log::error("testFootIk: no plant engaged during the walk — grounding off");
            return false;
        }
    }

    // 4) Uniform steep face at the game's walk speed — the lost-contact and
    //    reach guards' scenario. makeHills caps near ~30 deg; this ramp sits
    //    at 29.1 deg (plateau 25 over 45 m), so the ground under the sliding
    //    stance XZ rises 7.4 cm/frame — just OVER liftRate's 6.7: the rate
    //    limiter lags ~0.7 cm/frame, the lagging target sinks under the
    //    surface after ~3 frames, and without the lost-contact release the
    //    solve would PRESS the foot into the hillside (or, later, the
    //    reach-clamped wrist would snap up with the body — the reported
    //    hop). The walk STARTS mid-ramp: the game's terrain is C-infinity
    //    (pure sines + gaussians — no kinks), and a kink crossing would poke
    //    the clip's own 0.22 m toe lever ~10 cm INTO the face — a synthetic
    //    artifact outside the pass's jurisdiction (the pass is a no-op
    //    there: both feet unplanted, got == ref). On the uniform face the
    //    planted sole rides the roll and the release keeps every contract
    //    at the STANDARD bounds — with one documented allowance: the raw
    //    CLIP's own swing-phase toe pokes a 29 deg face by
    //    sin(29 deg)*0.22 ≈ 0.107 m while the foot is airborne (w -> 0
    //    through the release fade), and the one-way doctrine forbids
    //    pulling an airborne foot down to fix it. sinkBound is therefore
    //    0.12 HERE (the clip's own poke + slop); the mound scenarios prove
    //    the planted-side flushness at the standard 0.05, and the HOP
    //    contract — what this fix is about — stays strict everywhere.
    {
        const engine::Terrain terrain = engine::Terrain::makePlainWithRamp(256, 512.0F, 25.0F, -60.0F, -105.0F);
        engine::PhysicsWorld world;
        world.addStaticTerrain(terrain);
        const glm::vec3 feetPos{0.0F, terrain.heightAt(0.0F, -75.0F), -75.0F};
        feet.resetForRagdoll(); // scenario isolation (see scenario 2)
        if (!runStride(world, terrain, feetPos, 90.0F, 240, {0.0F, 0.0F, -8.0F}, 0.12F, 30)) {
            return false;
        }
        engine::Log::info(
            "testFootIk: steep face (29 deg, 8 m/s) — {} plant frames, max lift {:.3f} m, max hop {:.3f} m, max sink {:.3f} m, {} guard releases at ({:.1f}, {:.1f}, {:.1f})",
            plantFrames, maxLift, maxHop, maxSink, feet.tuning().guardReleases,
            worstSinkReport.x, worstSinkReport.y, worstSinkReport.z);
        if (feet.tuning().guardReleases == 0) {
            engine::Log::error("testFootIk: lost-contact release never fired on the 29 deg face — scenario not exercising the hop fix");
            return false;
        }
        if (plantFrames == 0) {
            engine::Log::error("testFootIk: no plant engaged on the steep face — grounding off");
            return false;
        }
    }

    // 5) The SAME uniform face, DOWNHILL at the game's walk speed — the
    //    descent-stomp scenario. On a descent the press band's target swaps
    //    sides: the LEADING (down-slope) foot is the one within the band, and
    //    mid-stride the clip is actively SWINGING that foot — without the
    //    descent press gate the press fights the swing and the foot stamps
    //    and jerks (the in-game complaint, walk animation only: idle has no
    //    swing). The walk starts on the plateau and crosses the edge at
    //    ~frame 38, so the descent fills the rest of the run. sinkBound is
    //    the same 0.12 as the ascent (the clip's own 29 deg toe poke while
    //    airborne — the one-way doctrine forbids fixing an airborne foot).
    {
        const engine::Terrain terrain = engine::Terrain::makePlainWithRamp(256, 512.0F, 25.0F, -60.0F, -105.0F);
        engine::PhysicsWorld world;
        world.addStaticTerrain(terrain);
        const glm::vec3 feetPos{0.0F, terrain.heightAt(0.0F, -110.0F), -110.0F};
        feet.resetForRagdoll(); // scenario isolation (see scenario 2)
        if (!runStride(world, terrain, feetPos, 270.0F, 240, {0.0F, 0.0F, 8.0F}, 0.12F, 30)) {
            return false;
        }
        engine::Log::info(
            "testFootIk: descent (29 deg, 8 m/s) — {} plant frames, max lift {:.3f} m, max hop {:.3f} m, max sink {:.3f} m, {} guard releases at ({:.1f}, {:.1f}, {:.1f})",
            plantFrames, maxLift, maxHop, maxSink, feet.tuning().guardReleases,
            worstSinkReport.x, worstSinkReport.y, worstSinkReport.z);
        if (plantFrames == 0) {
            engine::Log::error("testFootIk: no plant engaged on the descent — grounding off");
            return false;
        }
    }

    // Stop after the descent, then rotate the idle avatar through two turns.
    // No reset: a gait release must not disable grounding until the next walk.
    {
        const engine::Terrain terrain = engine::Terrain::makeHills();
        engine::PhysicsWorld world;
        world.addStaticTerrain(terrain);
        animator.play(2);
        reference.play(2);
        engine::PlayerController idlePlayer(world,
            {87.0F, terrain.heightAt(87.0F, -70.0F), -70.0F},
            engine::capsuleFitFromRig(*dragon, scale, 0.4F));
        engine::Input idleInput;
        for (int i = 0; i < 120; ++i) {
            idlePlayer.update(idleInput, 1.0F / 120.0F, {0.0F, 0.0F, -1.0F}, {1.0F, 0.0F, 0.0F});
            world.step(1.0F / 120.0F);
        }
        const glm::vec3 idleFeet = idlePlayer.position() - glm::vec3{0.0F, idlePlayer.halfHeight(), 0.0F};
        if (!runStride(world, terrain, idleFeet, 0.0F, 480,
                glm::vec3{0.0F}, 0.08F, 30, 90.0F, false)) {
            return false;
        }
        engine::Log::info("testFootIk: idle turns, {} plant frames, max hop {:.3f}, sink {:.3f}",
            plantFrames, maxHop, maxSink);
        if (plantFrames < 240) {
            engine::Log::error("testFootIk: idle turning lost ground support");
            return false;
        }
    }

    engine::Log::info("testFootIk passed");
    return true;
}

namespace {

// Surface height of the RENDERED terrain mesh at (x, z): replicates the quad
// triangulation of generateTerrainMesh (quads cut along the b-c anti-diagonal
// to match the terrain mesh triangle layout) so the
// collider-vs-mesh regression below compares like with like. Keep in sync
// with geometry/Primitives.cpp.
[[nodiscard]] float meshSurfaceHeight(const engine::Terrain& terrain, float x, float z)
{
    const size_t res = terrain.resolution();
    const float half = terrain.worldSize() * 0.5F;
    const float step = terrain.worldSize() / static_cast<float>(res - 1);
    const float gx = glm::clamp((x + half) / step, 0.0F, static_cast<float>(res - 1) - 1e-4F);
    const float gz = glm::clamp((z + half) / step, 0.0F, static_cast<float>(res - 1) - 1e-4F);
    const size_t ix = std::min(static_cast<size_t>(gx), res - 2);
    const size_t iz = std::min(static_cast<size_t>(gz), res - 2);
    const float fx = gx - static_cast<float>(ix);
    const float fz = gz - static_cast<float>(iz);

    const auto grid = terrain.heights2d();
    const float ha = grid[ix, iz];         // (x,   z)
    const float hb = grid[ix + 1, iz];     // (x+1, z)
    const float hc = grid[ix, iz + 1];     // (x,   z+1)
    const float hd = grid[ix + 1, iz + 1]; // (x+1, z+1)

    // Triangles (a,c,b) + (b,c,d): the b-c anti-diagonal, exactly like the
    // heightfield collision triangles.
    if (fx + fz <= 1.0F) {
        return ha + (hb - ha) * fx + (hc - ha) * fz; // plane of (a, c, b)
    }
    return hd + (hb - hd) * (1.0F - fz) + (hc - hd) * (1.0F - fx); // plane of (b, c, d)
}

} // namespace

bool testPhysics()
{
    // Procedural plain + ramp: exact heights (no heightmap quantization), so
    // "resting" means ON the ground at heightAt().
    const engine::Terrain terrain = engine::Terrain::makePlainWithRamp();

    const auto grid = terrain.heights2d();
    engine::Log::info("testPhysics: terrain {}x{}, world size {}, heights [{:.2f}, {:.2f}], heights2d[128,128] = {:.2f}",
        terrain.resolution(), terrain.resolution(), terrain.worldSize(), terrain.minHeight(),
        terrain.maxHeight(), grid[128, 128]);

    engine::PhysicsWorld world;
    world.addStaticTerrain(terrain);

    world.spawnBody({engine::PhysicsBodyDesc::Shape::Box, {0.0F, 20.0F, 0.0F}, {1.0F, 1.0F, 1.0F}, 1.0F});
    world.spawnBody({engine::PhysicsBodyDesc::Shape::Box, {6.0F, 26.0F, 0.0F}, {1.0F, 1.0F, 1.0F}, 1.0F});
    world.spawnBody({engine::PhysicsBodyDesc::Shape::Box, {12.0F, 32.0F, 0.0F}, {1.0F, 1.0F, 1.0F}, 1.0F});
    world.spawnBody({engine::PhysicsBodyDesc::Shape::Sphere, {-6.0F, 32.0F, 0.0F}, {1.0F, 0.0F, 0.0F}, 1.0F});

    for (int i = 0; i < 480; ++i) {
        world.step(1.0F / 120.0F); // 4 seconds: enough for everything to land
    }

    // The snapshot must report the collider's TRUE size — the renderer scales
    // its unit-template meshes by these extents, and the box visual used to be
    // exactly half its collider (box shapes take half-extents, so a {1,1,1}
    // spawn is a 2x2x2 collider). Sizes round-trip through the collider
    // collision margin (half - margin + margin in float), so compare with a
    // small tolerance instead of exact equality.
    const auto nearEq = [](float a, float b) { return (a < b ? b - a : a - b) <= 1e-4F; };
    const auto all = world.snapshots();
    bool extentsOk = all.size() == 4;
    for (size_t i = 0; extentsOk && i < 3; ++i) {
        extentsOk = all[i].shape == engine::PhysicsBodyDesc::Shape::Box
            && nearEq(all[i].extents.x, 1.0F) && nearEq(all[i].extents.y, 1.0F)
            && nearEq(all[i].extents.z, 1.0F);
    }
    if (extentsOk) {
        extentsOk = all[3].shape == engine::PhysicsBodyDesc::Shape::Sphere
            && nearEq(all[3].extents.x, 1.0F) && all[3].extents.y == 0.0F;
    }
    engine::Log::info("testPhysics: snapshot extents {} (3x box half-extents 1, sphere radius 1)",
        extentsOk ? "match colliders" : "MISMATCH");

    bool ok = extentsOk;
    for (const auto& snapshot : world.snapshots()) {
        const float ground = terrain.heightAt(snapshot.position.x, snapshot.position.z);
        // Bodies may stack on each other, so only check they did not fall through.
        const bool resting = snapshot.position.y > ground - 2.0F && snapshot.position.y < ground + 20.0F;
        engine::Log::info("testPhysics: body at ({:.2f}, {:.2f}, {:.2f}), ground {:.2f} [{}]",
            snapshot.position.x, snapshot.position.y, snapshot.position.z, ground, resting ? "resting" : "FAIL");
        ok = ok && resting;
    }

    // SHAPE FIDELITY: the x-ray overlay and the prop visuals are built from the
    // SAME snapshot chain, so the overlay cannot expose a snapshot-vs-collider
    // lie — a broken size renders green and glued no matter what. That is the
    // machine check for "cylinder looks wrong / sphere can't be verified":
    // drop one of each prop shape with the in-game spawn constants (Game.cpp)
    // and probe the LIVE collider with sweeps, comparing its contact surface
    // against what the snapshot — and therefore the rendered instance — claims.
    {
        const JPH::BodyID flatBox = world.spawnBody({engine::PhysicsBodyDesc::Shape::Box, {-30.0F, 9.0F, 40.0F}, {0.5F, 0.5F, 0.5F}, 1.0F});
        const JPH::BodyID flatSphere = world.spawnBody({engine::PhysicsBodyDesc::Shape::Sphere, {-36.0F, 9.0F, 40.0F}, {0.5F, 0.0F, 0.0F}, 1.0F});
        const JPH::BodyID flatCylinder = world.spawnBody({engine::PhysicsBodyDesc::Shape::Cylinder, {-42.0F, 9.0F, 40.0F}, {0.5F, 1.0F, 0.0F}, 1.0F});
        // ... and a box + cylinder ON THE RAMP (z = -120, ~10 deg, mid-band
        // far from its kinks): the rotation-sensitive placement the flat
        // drops cannot cover.
        constexpr float rampZ = -120.0F;
        const JPH::BodyID rampBox = world.spawnBody({engine::PhysicsBodyDesc::Shape::Box,
            {-30.0F, terrain.heightAt(-30.0F, rampZ) + 5.0F, rampZ}, {0.5F, 0.5F, 0.5F}, 1.0F});
        const JPH::BodyID rampCylinder = world.spawnBody({engine::PhysicsBodyDesc::Shape::Cylinder,
            {-42.0F, terrain.heightAt(-42.0F, rampZ) + 5.0F, rampZ}, {0.5F, 1.0F, 0.0F}, 1.0F});
        for (int i = 0; i < 300; ++i) {
            world.step(1.0F / 120.0F); // 2.5 s: gentle 5 m drops settle upright
        }

        struct Claim {
            engine::PhysicsBodyDesc::Shape shape;
            const char* name;
            float vertical; // claimed half-extent the visual template is scaled by
            float radial;
        };
        static constexpr Claim claims[] = {
            {engine::PhysicsBodyDesc::Shape::Box, "box", 0.5F, 0.5F},
            {engine::PhysicsBodyDesc::Shape::Sphere, "sphere", 0.5F, 0.5F},
            {engine::PhysicsBodyDesc::Shape::Cylinder, "cylinder", 1.0F, 0.5F},
        };
        const auto settled = world.snapshots();
        bool shapeOk = settled.size() == 9; // bodies 0-3 are the original drop set
        for (size_t i = 0; shapeOk && i < 3; ++i) {
            const auto& snapshot = settled[4 + i];
            const Claim& claim = claims[i];
            shapeOk = snapshot.shape == claim.shape;
            // True vertical half-extent: sweep a tiny probe down onto the body
            // and read the live collider's top; the resting bottom is its
            // mirror (2*center - top). The snapshot extents are exactly what
            // shapeInstanceScale scales the visual by, so collider == snapshot
            // == visual in both axes, and bottom-on-ground pins the contact to
            // the surface the terrain mesh renders.
            const auto top = world.clampSphereTarget(
                {snapshot.position.x, snapshot.position.y + 5.0F, snapshot.position.z},
                snapshot.position, 0.02F);
            const auto side = world.clampSphereTarget(
                {snapshot.position.x - 5.0F, snapshot.position.y, snapshot.position.z},
                snapshot.position, 0.02F);
            const float colliderHalfHeight = top.hitPoint.y - snapshot.position.y;
            const float colliderRadius = snapshot.position.x - side.hitPoint.x;
            const float ground = terrain.heightAt(snapshot.position.x, snapshot.position.z);
            const float bottomToGround = 2.0F * snapshot.position.y - top.hitPoint.y - ground;
            engine::Log::info(
                "testPhysics: shape {}: collider half-height {:.3f} (claimed {:.3f}), radius {:.3f} (claimed {:.3f}), bottom-ground {:+.3f}",
                claim.name, colliderHalfHeight, claim.vertical, colliderRadius, claim.radial, bottomToGround);
            shapeOk = shapeOk && top.clamped && !top.body.IsInvalid() && side.clamped && !side.body.IsInvalid()
                && glm::abs(colliderHalfHeight - claim.vertical) < 0.02F
                && glm::abs(colliderRadius - claim.radial) < 0.02F
                && glm::abs(bottomToGround) < 0.05F;
        }

        // QUATERNION ROUND-TRIP: the snapshot rotation must BE the live
        // body's rotation. Jolt quaternion's ctor/accessors are (x, y, z, w)
        // while glm::quat's four-scalar ctor is (w, x, y, z) — one slip
        // scrambles it into an unrelated orientation that flat drops cannot
        // expose (identity scrambles into a 180-degree Z turn and every prop
        // shape is symmetric under it; on a slope the visual is garbage).
        const auto rotationMatches = [&world](const glm::quat& snapshotRotation, const JPH::BodyID body) {
            const JPH::Quat live = world.world()->GetBodyInterface().GetRotation(body);
            return glm::abs(glm::dot(snapshotRotation, glm::quat{live.GetW(), live.GetX(), live.GetY(), live.GetZ()})) > 0.999F;
        };
        const std::array<JPH::BodyID, 5> fidelityBodies
            = {flatBox, flatSphere, flatCylinder, rampBox, rampCylinder};
        for (size_t i = 0; i < fidelityBodies.size(); ++i) {
            if (!rotationMatches(settled[4 + i].rotation, fidelityBodies[i])) {
                engine::Log::error(
                    "testPhysics: shape fidelity: snapshot rotation of body {} does not match the live collider", 4 + i);
                shapeOk = false;
            }
        }

        // VISUAL SILHOUETTE ON THE SLOPE ("cube on the hillside"): rebuild the
        // instance matrices exactly like the renderer (translate * rotation *
        // shapeInstanceScale) and check the ORIENTED silhouette against the
        // terrain: the lowest point must touch the surface (resting) and no
        // point may sink below it beyond contact slop. Extents + center alone
        // cannot catch a wrong rotation.
        constexpr float kTwoPi = 6.28318530718F;
        const auto lowestVisualGap = [&terrain](const engine::PhysicsWorld::BodySnapshot& s) {
            const glm::mat4 instance = glm::translate(glm::mat4{1.0F}, s.position)
                * glm::mat4_cast(s.rotation)
                * game::shapeInstanceScale(s.shape, s.extents);
            float lowest = 1e9F;
            if (s.shape == engine::PhysicsBodyDesc::Shape::Box) {
                for (int c = 0; c < 8; ++c) { // template cube corners (±0.5)
                    const glm::vec4 corner = instance * glm::vec4{
                        (c & 1) != 0 ? 0.5F : -0.5F, (c & 2) != 0 ? 0.5F : -0.5F,
                        (c & 4) != 0 ? 0.5F : -0.5F, 1.0F};
                    lowest = glm::min(lowest, corner.y - terrain.heightAt(corner.x, corner.z));
                }
            } else if (s.shape == engine::PhysicsBodyDesc::Shape::Cylinder) {
                for (int i = 0; i < 16; ++i) { // template rim: radius 0.5, caps at +/-0.5
                    const float a = kTwoPi * static_cast<float>(i) / 16.0F;
                    for (const float capY : {-0.5F, 0.5F}) {
                        const glm::vec4 rim = instance
                            * glm::vec4{0.5F * glm::cos(a), capY, 0.5F * glm::sin(a), 1.0F};
                        lowest = glm::min(lowest, rim.y - terrain.heightAt(rim.x, rim.z));
                    }
                }
            } else {
                const glm::vec4 bottom = instance * glm::vec4{0.0F, -0.5F, 0.0F, 1.0F};
                lowest = bottom.y - terrain.heightAt(bottom.x, bottom.z);
            }
            return lowest;
        };
        {
            const float boxGap = lowestVisualGap(settled[7]);
            const float cylinderGap = lowestVisualGap(settled[8]);
            engine::Log::info(
                "testPhysics: slope rest (ramp z=-120): box lowest-corner gap {:+.3f}, cylinder lowest-rim gap {:+.3f}",
                boxGap, cylinderGap);
            // Touching within contact slop, never sunk into the surface.
            shapeOk = shapeOk && boxGap > -0.05F && boxGap < 0.06F
                && cylinderGap > -0.05F && cylinderGap < 0.06F;
        }
        engine::Log::info("testPhysics: shape fidelity {}", shapeOk ? "colliders match visuals" : "MISMATCH");
        ok = ok && shapeOk;
    }

    engine::Log::info("testPhysics: simulation finished, destroying world...");

    // HILLS REGRESSION: the collider surface must sit ON the rendered mesh.
    // The mesh and the physics heightfield used to cut each quad along
    // DIFFERENT diagonals — numerically invisible on the flat plain (both
    // cuts degenerate to the same plane) and on the axis-aligned ramp, but on
    // hills props rested on planes slightly BELOW the rendered surface.
    {
        const engine::Terrain hills = engine::Terrain::makeHills(192, 192.0F);
        engine::PhysicsWorld hillWorld;
        hillWorld.addStaticTerrain(hills);

        // SURFACE CONTRACT, probed directly (no dynamic bodies in the world
        // yet, so every sweep can only hit the heightfield): sweep a tiny
        // sphere straight down on a 23x23 grid over the hills and compare the
        // live physics heightfield's surface with the rendered mesh's surface
        // (meshSurfaceHeight replicates the mesh's b-c quad diagonal). Asserts
        // the agreement in BOTH directions — a collider below the mesh sinks
        // props into the ground, a collider above it makes them hover.
        float worstGap = 0.0F;
        glm::vec2 worstGapAt{};
        for (int gx = -11; gx <= 11; ++gx) {
            for (int gz = -11; gz <= 11; ++gz) {
                const float px = static_cast<float>(gx) * 8.0F + 1.3F;
                const float pz = static_cast<float>(gz) * 8.0F - 2.9F;
                const auto down = hillWorld.clampSphereTarget(
                    {px, 60.0F, pz}, {px, -60.0F, pz}, 0.02F);
                const float gap = down.hitPoint.y - meshSurfaceHeight(hills, px, pz);
                if (glm::abs(gap) > glm::abs(worstGap)) {
                    worstGap = gap;
                    worstGapAt = {px, pz};
                }
            }
        }
        engine::Log::info("testPhysics: hills surface contract, 23x23 sweeps, worst |heightfield-mesh| {:+.4f} m at ({:.1f}, {:.1f})",
            worstGap, worstGapAt.x, worstGapAt.y);
        ok = ok && glm::abs(worstGap) < 0.02F;

        // PROP REST: drop a grid of boxes over the hillside; after settling,
        // none may rest BELOW the rendered surface beyond contact-margin
        // depth. Floating ABOVE it is allowed (boxes legitimately stack on
        // each other after sliding); it is logged for inspection.
        int spawned = 0;
        for (int gx = -6; gx <= 6; ++gx) {
            for (int gz = -6; gz <= 6; ++gz) {
                // Off-grid offsets so boxes land across triangle interiors,
                // not on the shared edges of both triangulations.
                const float x = static_cast<float>(gx) * 12.0F + 3.7F;
                const float z = static_cast<float>(gz) * 12.0F - 5.3F;
                hillWorld.spawnBody({engine::PhysicsBodyDesc::Shape::Box,
                    {x, hills.heightAt(x, z) + 6.0F, z}, {0.5F, 0.5F, 0.5F}, 1.0F});
                ++spawned;
            }
        }
        for (int i = 0; i < 300; ++i) {
            hillWorld.step(1.0F / 60.0F); // 5 s: everything settles
        }

        // Corner-level rest: rebuild each box's instance matrix like the
        // renderer and check the ORIENTED silhouette against the mesh. The
        // old center-only check (p.y - 0.5) is blind to rotation: a scrambled
        // snapshot quaternion kept every center perfect while the rendered
        // boxes were tilted through the hillside.
        float worstSink = 0.0F;  // corner BELOW the rendered surface
        float worstFloat = 0.0F; // lowest corner ABOVE the rendered surface (stacking)
        for (const auto& snapshot : hillWorld.snapshots()) {
            const glm::mat4 instance = glm::translate(glm::mat4{1.0F}, snapshot.position)
                * glm::mat4_cast(snapshot.rotation)
                * game::shapeInstanceScale(engine::PhysicsBodyDesc::Shape::Box, snapshot.extents);
            float lowest = 1e9F;
            for (int c = 0; c < 8; ++c) {
                const glm::vec4 corner = instance * glm::vec4{
                    (c & 1) != 0 ? 0.5F : -0.5F, (c & 2) != 0 ? 0.5F : -0.5F,
                    (c & 4) != 0 ? 0.5F : -0.5F, 1.0F};
                worstSink = glm::max(worstSink,
                    meshSurfaceHeight(hills, corner.x, corner.z) - corner.y);
                lowest = glm::min(lowest, corner.y - meshSurfaceHeight(hills, corner.x, corner.z));
            }
            worstFloat = glm::max(worstFloat, lowest);
        }
        engine::Log::info("testPhysics: hills rest, {} boxes settled (corner-level), worst sink {:.3f} m, worst float {:.3f} m",
            spawned, worstSink, worstFloat);
        ok = ok && worstSink < 0.05F;
    }

    return ok;
}

// M1b checks: player controller and frustum culling.
//
// testPlayer doubles as the GROUNDING PROBE: on the procedural plain+ramp
// terrain the ground under any point is known exactly (heightAt), so the
// capsule bottom must hug it at every checkpoint — standing AND walking, on
// the flat plain and on the ramp. This is the regression net for
// "feet always on the ground" (no levitation, no sinking into the floor).
bool testPlayer()
{
    engine::Log::info("testPlayer: begin (grounding probe on plain+ramp terrain)");

    const engine::Terrain terrain = engine::Terrain::makePlainWithRamp();
    engine::Log::info("testPlayer: terrain {}x{}, world {}, heights [{:.2f}, {:.2f}]",
        terrain.resolution(), terrain.resolution(), terrain.worldSize(),
        terrain.minHeight(), terrain.maxHeight());

    engine::PhysicsWorld world;
    world.addStaticTerrain(terrain);

    const glm::vec3 spawn{0.0F, terrain.heightAt(0.0F, 0.0F) + 2.0F, 0.0F};
    // Synthetic humanoid capsule (0.4 radius + 1.0 cylinder = 1.8 m tall) —
    // the shape capsuleFitFromRig derives from the avatar (skeleton radius,
    // silhouette height). spawn is the FEET point (see PlayerController).
    const engine::CapsuleFit fit{0.4F, 1.0F};
    engine::PlayerController player(world, spawn, fit);
    const glm::vec3 capsuleUp = player.rotation() * glm::vec3{0.0F, 1.0F, 0.0F};
    engine::Log::info("testPlayer: capsule axis ({:.3f}, {:.3f}, {:.3f})", capsuleUp.x, capsuleUp.y, capsuleUp.z);
    engine::Log::info("testPlayer: controller spawned at ({:.2f}, {:.2f}, {:.2f})", spawn.x, spawn.y, spawn.z);

    engine::Input input;
    const glm::vec3 forward{0.0F, 0.0F, -1.0F};
    const glm::vec3 right{1.0F, 0.0F, 0.0F};

    bool ok = capsuleUp.y > 0.999F
        && glm::abs(player.position().y - player.halfHeight() - spawn.y) < 0.001F;
    float worstGap = 0.0F;
    const auto run = [&](int steps) {
        for (int i = 0; i < steps; ++i) {
            player.update(input, 1.0F / 120.0F, forward, right);
            world.step(1.0F / 120.0F);
        }
    };
    const auto checkpoint = [&](const char* label, float tolerance) {
        const glm::vec3 p = player.position();
        const float bottom = p.y - player.halfHeight();
        const float ground = terrain.heightAt(p.x, p.z);
        const float gap = bottom - ground;
        worstGap = glm::max(worstGap, glm::abs(gap));
        const bool pass = glm::abs(gap) < tolerance;
        ok = ok && pass;
        engine::Log::info("testPlayer: {}: at ({:.2f}, {:.2f}, {:.2f}) bottom {:.3f} ground {:.3f} gap {:+.3f} [{}]",
            label, p.x, p.y, p.z, bottom, ground, gap, pass ? "grounded" : "FAIL");
    };

    // 1) Drop in and settle on the flat plain (idle).
    run(120);
    checkpoint("idle on plain", 0.05F);

    // 2) Walk along the plain — the reported "sinks into the floor" case.
    input.onKey(GLFW_KEY_W, 1);
    run(240); // 2 s ≈ 16 units, still on the plain
    checkpoint("walk on plain", 0.05F);

    // 3) Keep walking up the ramp onto higher ground.
    run(960); // 8 s ≈ 64 units more → ~20 units up the ramp
    checkpoint("walk up ramp", 0.35F); // support point sits beside the center on a slope

    // 4) Release the key and settle standing on the ramp.
    input.onKey(GLFW_KEY_W, 0);
    run(120);
    checkpoint("idle on ramp", 0.35F);

    // 5) Capsule Y-continuity over the hills — the reported "legs hop" trail.
    // The dragon's model transform follows this position every frame, so a
    // per-step Y jump here is a full-body teleport no foot IK can hide (the
    // walk cycle keeps playing underneath while the body teleports — the
    // legs visually buck). The ground itself climbs at most
    // walkSpeed·dt·tan(slope) ≈ 4 cm per 1/120 step on this terrain
    // (slopes under ~30 deg); a controller step-up/snap event is 0.1-0.35 m.
    engine::Log::info("testPlayer: hills continuity walk");
    {
        const engine::Terrain hills = engine::Terrain::makeHills();
        engine::PhysicsWorld hillWorld;
        hillWorld.addStaticTerrain(hills);

        // The foot-ik walk scenario's exact path: across the mound flank.
        const glm::vec3 hillSpawn{22.0F, hills.heightAt(22.0F, -70.0F) + 2.0F, -70.0F};
        engine::PlayerController hillPlayer(hillWorld, hillSpawn, fit);
        engine::Input hillInput;
        hillInput.onKey(GLFW_KEY_W, 1);
        const glm::vec3 hillForward{1.0F, 0.0F, 0.0F};
        const glm::vec3 hillRight{glm::cross(hillForward, glm::vec3{0.0F, 1.0F, 0.0F})};

        float maxYJump = 0.0F;
        glm::vec3 jumpAt{0.0F};
        glm::vec3 prev = hillPlayer.position();
        // Settle the spawn first: the controller is spawned 2 m up and its
        // touchdown (the flaky stepDown sweep's last fall step — one 0.35 m
        // frame, measured at frame 22) is a LANDING, not a walk-continuity
        // violation — the walk that follows this loop steps cleanly. The
        // measured loop below starts once the capsule rests on the ground.
        for (int i = 0; i < 90; ++i) {
            hillPlayer.update(hillInput, 1.0F / 120.0F, hillForward, hillRight);
            hillWorld.step(1.0F / 120.0F);
        }
        prev = hillPlayer.position();
        for (int i = 0; i < 480; ++i) { // 4 s at walk speed → across the flank
            hillPlayer.update(hillInput, 1.0F / 120.0F, hillForward, hillRight);
            hillWorld.step(1.0F / 120.0F);
            const glm::vec3 p = hillPlayer.position();
            const float yJump = glm::abs(p.y - prev.y);
            if (yJump > maxYJump) {
                maxYJump = yJump;
                jumpAt = p;
            }
            prev = p;
        }
        engine::Log::info("testPlayer: hills walk — max per-step capsule Y jump {:.3f} m at ({:.1f}, {:.1f}, {:.1f})",
            maxYJump, jumpAt.x, jumpAt.y, jumpAt.z);
        if (maxYJump >= 0.09F) {
            engine::Log::error("testPlayer: capsule Y teleports on rising terrain — the body hop behind the leg hop");
            ok = false;
        }
    }

    // Dynamic props must support the feet just like static platforms. Check
    // both a normal landing and recovery from an overlapping landing step.
    for (const float mass : {0.0F, 1.0F}) {
        engine::PhysicsWorld boxWorld;
        boxWorld.addStaticTerrain(terrain);
        const float ground = terrain.heightAt(0.0F, 0.0F);
        JPH::BodyID box = boxWorld.spawnBody({engine::PhysicsBodyDesc::Shape::Box,
            {0.0F, ground + 0.5F, 0.0F}, {1.0F, 0.5F, 1.0F}, mass});
        engine::PlayerController boxPlayer(boxWorld, {0.0F, ground + 3.0F, 0.0F}, fit);
        engine::Input boxInput;
        const auto settle = [&](bool checkEveryStep) {
            for (int i = 0; i < 240; ++i) {
                boxPlayer.update(boxInput, 1.0F / 120.0F, forward, right);
                boxWorld.step(1.0F / 120.0F);
                if (checkEveryStep) {
                    const float top = boxWorld.world()->GetBodyInterface().GetPosition(box).GetY() + 0.5F;
                    ok = ok && boxPlayer.position().y - boxPlayer.halfHeight() >= top - 0.05F;
                }
            }
            const float top = boxWorld.world()->GetBodyInterface().GetPosition(box).GetY() + 0.5F;
            const float gap = boxPlayer.position().y - boxPlayer.halfHeight() - top;
            engine::Log::info("testPlayer: box mass {:.1f}, feet gap {:+.3f}", mass, gap);
            ok = ok && glm::abs(gap) < 0.05F;
        };
        settle(true);
        const float beforeJump = boxPlayer.position().y;
        boxInput.beginFrame();
        boxInput.onKey(GLFW_KEY_SPACE, 1);
        boxPlayer.update(boxInput, 1.0F / 120.0F, forward, right);
        boxWorld.step(1.0F / 120.0F);
        boxInput.beginFrame();
        boxInput.onKey(GLFW_KEY_SPACE, 0);
        for (int i = 0; i < 12; ++i) {
            boxPlayer.update(boxInput, 1.0F / 120.0F, forward, right);
            boxWorld.step(1.0F / 120.0F);
        }
        ok = ok && boxPlayer.position().y > beforeJump + 0.2F;
        settle(true);
        glm::vec3 buried = boxPlayer.position();
        buried.y = boxWorld.world()->GetBodyInterface().GetPosition(box).GetY() + boxPlayer.halfHeight();
        boxPlayer.teleport(buried);
        settle(false);
    }

    // Falling below an overhead platform must not snap the character onto it.
    {
        engine::PhysicsWorld overheadWorld;
        overheadWorld.addStaticTerrain(terrain);
        const float ground = terrain.heightAt(0.0F, 0.0F);
        JPH::BodyID platform = overheadWorld.spawnBody({engine::PhysicsBodyDesc::Shape::Box,
            {0.0F, ground + 4.5F, 0.0F}, {2.0F, 0.5F, 2.0F}, 0.0F});
        engine::PlayerController falling(overheadWorld, {0.0F, ground + 1.5F, 0.0F}, fit);
        engine::Input fallingInput;
        float maxFeet = ground;
        for (int i = 0; i < 240; ++i) {
            falling.update(fallingInput, 1.0F / 120.0F, forward, right);
            overheadWorld.step(1.0F / 120.0F);
            maxFeet = glm::max(maxFeet, falling.position().y - falling.halfHeight());
        }
        const float gap = falling.position().y - falling.halfHeight() - ground;
        ok = ok && !platform.IsInvalid() && maxFeet <= ground + 1.55F && glm::abs(gap) < 0.05F;
        engine::Log::info("testPlayer: below overhead platform, max feet {:.3f}, ground gap {:.3f}",
            maxFeet - ground, gap);
    }

    engine::Log::info("testPlayer: walked {:.2f} units, worst |gap| {:.3f}",
        glm::length(player.position() - spawn), worstGap);
    return ok;
}

bool testSceneGraph()
{
    namespace fs = std::filesystem;
    const fs::path assetsDir{CANDY_ASSETS_DIR};

    auto dragon = engine::Model::loadFromFile((assetsDir / "objects/dragon/ganfaul_m_aure.dae").generic_string());
    if (!dragon) {
        engine::Log::error("testSceneGraph: dragon load failed: {}", dragon.error().message);
        return false;
    }

    engine::Scene scene;
    entt::registry& registry = scene.registry();

    const entt::entity root = scene.createEntity("root");
    registry.emplace<engine::Transform>(root);
    registry.emplace<engine::WorldTransform>(root);

    const entt::entity character = scene.createEntity("character");
    registry.emplace<engine::Transform>(character);
    registry.emplace<engine::WorldTransform>(character);
    const engine::Aabb aabb = engine::generateAabb(*dragon);
    registry.emplace<engine::BoundingSphere>(
        character, engine::BoundingSphere{aabb.center, glm::length(aabb.halfExtents)});

    auto& transform = registry.get<engine::Transform>(character);
    transform.setPosition({0.0F, 0.0F, 0.0F});
    transform.setScale({0.1F, 0.1F, 0.1F});
    engine::attachToParent(registry, character, root);
    engine::updateWorldTransforms(registry);

    // Hierarchy check: the child's world matrix must be the parent's world
    // matrix composed with the child's local one.
    registry.get<engine::Transform>(root).setPosition({1.0F, 2.0F, 3.0F});
    registry.get<engine::Transform>(root).setScale({2.0F, 2.0F, 2.0F});
    transform.setPosition({0.0F, 0.0F, 0.0F});
    engine::updateWorldTransforms(registry);
    const glm::vec4 childOrigin{
        registry.get<engine::WorldTransform>(character).matrix * glm::vec4{0.0F, 0.0F, 0.0F, 1.0F}};
    const bool hierarchyOk = glm::distance(glm::vec3{childOrigin}, glm::vec3{1.0F, 2.0F, 3.0F}) < 1e-4F;

    const glm::mat4 view
        = glm::lookAt(glm::vec3{0.0F, 0.0F, 5.0F}, glm::vec3{0.0F}, glm::vec3{0.0F, 1.0F, 0.0F});
    const glm::mat4 projection = glm::perspective(glm::radians(60.0F), 16.0F / 9.0F, 0.1F, 100.0F);
    const engine::Frustum frustum = engine::Frustum::fromViewProjection(projection * view);

    const engine::BoundingSphere& bounds = registry.get<engine::BoundingSphere>(character);
    bool visibleInFront = engine::isSphereOnFrustum(frustum, bounds.center, bounds.radius,
        registry.get<engine::WorldTransform>(character).matrix);

    transform.setPosition({0.0F, 0.0F, 50.0F}); // behind the camera
    engine::updateWorldTransforms(registry);
    const bool visibleBehind = engine::isSphereOnFrustum(frustum, bounds.center, bounds.radius,
        registry.get<engine::WorldTransform>(character).matrix);

    // Destroying a parent must not leave the child pointing at a dead entity.
    scene.destroyEntity(root);
    const bool unlinkedOk = !registry.valid(root) && registry.valid(character);

    engine::Log::info("testSceneGraph: visible={} culledBehind={} hierarchy={} unlinked={}",
        visibleInFront, !visibleBehind, hierarchyOk, unlinkedOk);
    return visibleInFront && !visibleBehind && hierarchyOk && unlinkedOk;
}

// ECS integration: the ragdoll is a COMPONENT. Emplacing it must seed the doll
// and park the character controller; removing it must tear the doll down and
// hand the capsule back — no caller doing half of it by hand.
bool testAvatarEcs()
{
    namespace fs = std::filesystem;
    const fs::path assetsDir{CANDY_ASSETS_DIR};

    auto loaded = engine::Model::loadFromFile((assetsDir / "objects/dragon/ganfaul_m_aure.dae").generic_string());
    if (!loaded) {
        engine::Log::error("testAvatarEcs: dragon load failed: {}", loaded.error().message);
        return false;
    }
    loaded->loadAnimations((assetsDir / "objects/dragon/Idle.dae").generic_string());

    engine::Scene scene;
    entt::registry& registry = scene.registry();
    registry.ctx().emplace<game::DebugSettings>();
    game::installAvatarHooks(scene);
    (void)scene.ensurePhysics();

    auto model = std::make_shared<engine::Model>(std::move(*loaded));
    const entt::entity avatar = scene.createEntity("avatar");
    registry.emplace<engine::WorldTransform>(avatar);
    registry.emplace<engine::ModelHandle>(avatar, engine::ModelHandle{model});
    registry.emplace<engine::AnimatorC>(avatar, engine::AnimatorC{std::make_unique<engine::Animator>(*model)});
    registry.emplace<game::AvatarFit>(avatar);
    registry.emplace<engine::PlayerControllerC>(avatar,
        engine::PlayerControllerC{std::make_unique<engine::PlayerController>(
            *scene.physics(), glm::vec3{0.0F, 5.0F, 0.0F}, engine::CapsuleFit{0.4F, 1.0F})});
    registry.emplace<game::AvatarArmReach>(avatar);
    registry.emplace<game::AvatarFootGrounding>(avatar);
    registry.emplace<game::LocomotionInput>(avatar);

    engine::Animator& animator = *registry.get<engine::AnimatorC>(avatar).animator;
    animator.play(1);
    animator.update(1.0F / 60.0F); // the ragdoll seeds from a sampled pose
    game::updateAvatarWorldTransform(scene, avatar, 0.0F);

    engine::PlayerController& player = *registry.get<engine::PlayerControllerC>(avatar).controller;
    const bool startedEnabled = player.enabled();

    // Activate: the construct hook does the seeding and the parking.
    (void)registry.emplace<engine::RagdollC>(avatar);
    const auto* ragdoll = registry.try_get<engine::RagdollC>(avatar);
    const bool activated = ragdoll != nullptr && ragdoll->ragdoll != nullptr
        && registry.all_of<game::RagdollFrozenTransform>(avatar) && !player.enabled();

    // Let the doll simulate for a moment, then restore the clips.
    for (int step = 0; step < 20; ++step) {
        registry.get<engine::RagdollC>(avatar).ragdoll->update();
        scene.physics()->step(1.0F / 60.0F);
    }
    registry.remove<engine::RagdollC>(avatar);
    const bool restored = !registry.all_of<engine::RagdollC>(avatar) && player.enabled();

    engine::Log::info("testAvatarEcs: startedEnabled={} activated={} restored={}",
        startedEnabled, activated, restored);
    return startedEnabled && activated && restored;
}


// it fall for 2 s of simulation and verify the bodies actually drop onto the
// static props (a box platform + a cylinder pillar under the drop; a fast
// spawned box then falls onto the pile — no tunneling through the thin
// limbs) while the palette round-trip (bodies -> node TRS -> skinning
// matrices) keeps producing finite transforms. Runs twice — classic (linked
// pairs filtered) and with self-collision — logging joint stretch / body
// speed so the experiment is quantitative. Only non-finite blowups (or a
// failed classic fall) fail the test. Headless: no GL needed.
bool testRagdoll()
{
    namespace fs = std::filesystem;
    const fs::path assetsDir{CANDY_ASSETS_DIR};

    auto dragon = engine::Model::loadFromFile((assetsDir / "objects/dragon/ganfaul_m_aure.dae").generic_string());
    if (!dragon) {
        engine::Log::error("testRagdoll: dragon failed: {}", dragon.error().message);
        return false;
    }
    if (auto loaded = dragon->loadAnimations((assetsDir / "objects/dragon/Idle.dae").generic_string()); !loaded) {
        engine::Log::error("testRagdoll: Idle failed: {}", loaded.error().message);
        return false;
    }
    if (auto loaded = dragon->loadAnimations((assetsDir / "objects/dragon/Walking.dae").generic_string()); !loaded) {
        engine::Log::error("testRagdoll: Walking failed: {}", loaded.error().message);
        return false;
    }

    // Same 1.8 m avatar fit as the game loop, spawned mid-air over the plain.
    const engine::Aabb dragonAabb = engine::generateAabb(*dragon);
    const float dragonScale = 1.8F / glm::max(2.0F * dragonAabb.halfExtents.y, 1e-3F);
    const glm::mat4 modelToWorld = glm::translate(glm::mat4{1.0F}, glm::vec3{0.0F, 2.5F, 0.0F})
        * glm::scale(glm::mat4{1.0F}, glm::vec3{dragonScale});

    engine::PhysicsWorld physics;
    const engine::Terrain terrain = engine::Terrain::makePlainWithRamp();
    physics.addStaticTerrain(terrain);

    // Static props under the drop: a box platform and a cylinder pillar, both
    // 1.0 m tall (the avatar seeds with its feet at ~2.5 m, so no seed
    // interpenetration). The corpse must land ON them, not slip inside.
    physics.spawnBody({engine::PhysicsBodyDesc::Shape::Box, {0.0F, 0.5F, 0.0F}, {1.5F, 0.5F, 1.5F}, 0.0F});
    physics.spawnBody({engine::PhysicsBodyDesc::Shape::Cylinder, {0.0F, 0.5F, 0.0F}, {0.75F, 0.5F, 0.0F}, 0.0F});

    // Collision filters must distinguish dolls while excluding linked parts.
    // Read the live bodies after constructor-local settings have been destroyed.
    {
        engine::PhysicsWorld filterWorld;
        engine::Animator firstAnimator{*dragon};
        engine::Animator secondAnimator{*dragon};
        engine::Animator isolatedAnimator{*dragon};
        for (engine::Animator* animator : {&firstAnimator, &secondAnimator, &isolatedAnimator}) {
            animator->play(0);
            animator->update(1.0F / 60.0F);
        }
        engine::Ragdoll first(filterWorld, firstAnimator, modelToWorld, true);
        engine::Ragdoll second(filterWorld, secondAnimator, modelToWorld, true);
        engine::Ragdoll isolated(filterWorld, isolatedAnimator, modelToWorld, false);
        if (!first.valid() || !second.valid() || !isolated.valid()) {
            engine::Log::error("testRagdoll: collision filter fixtures failed to build");
            return false;
        }
        struct GroupParts {
            JPH::CollisionGroup::GroupID id;
            std::array<JPH::CollisionGroup, 15> parts;
            std::array<bool, 15> seen{};
        };
        std::vector<GroupParts> groups;
        JPH::BodyIDVector bodies;
        filterWorld.world()->GetBodies(bodies);
        for (const JPH::BodyID body : bodies) {
            JPH::BodyLockRead lock(filterWorld.world()->GetBodyLockInterface(), body);
            if (!lock.Succeeded()) {
                return false;
            }
            const JPH::CollisionGroup& group = lock.GetBody().GetCollisionGroup();
            const auto subgroup = group.GetSubGroupID();
            if (group.GetGroupID() == JPH::CollisionGroup::cInvalidGroup || subgroup >= 15) {
                engine::Log::error("testRagdoll: invalid live collision group or subgroup");
                return false;
            }
            auto found = std::find_if(groups.begin(), groups.end(), [&group](const GroupParts& entry) {
                return entry.id == group.GetGroupID();
            });
            if (found == groups.end()) {
                groups.push_back(GroupParts{group.GetGroupID(), {}, {}});
                found = groups.end() - 1;
            }
            if (found->seen[subgroup]) {
                engine::Log::error("testRagdoll: duplicate subgroup in one doll");
                return false;
            }
            found->parts[subgroup] = group;
            found->seen[subgroup] = true;
        }
        bool filtersOk = groups.size() == 3 && bodies.size() == 45;
        size_t selfCollidingGroups = 0;
        for (const GroupParts& group : groups) {
            filtersOk = filtersOk && std::all_of(group.seen.begin(), group.seen.end(), [](bool seen) { return seen; });
            filtersOk = filtersOk && !group.parts[0].CanCollide(group.parts[1]);
            if (group.parts[11].CanCollide(group.parts[14])) {
                ++selfCollidingGroups;
            } else {
                for (size_t a = 0; a < 15; ++a) {
                    for (size_t b = a + 1; b < 15; ++b) {
                        filtersOk = filtersOk && !group.parts[a].CanCollide(group.parts[b]);
                    }
                }
            }
        }
        for (size_t a = 0; a < groups.size(); ++a) {
            for (size_t b = a + 1; b < groups.size(); ++b) {
                for (size_t part = 0; part < 15; ++part) {
                    filtersOk = filtersOk && groups[a].parts[part].CanCollide(groups[b].parts[part]);
                }
            }
        }
        if (!filtersOk || selfCollidingGroups != 2) {
            engine::Log::error("testRagdoll: live collision filter isolation failed");
            return false;
        }
    }

    bool ok = true;
    for (const bool selfCollide : {false, true}) {
        // Fresh animator per phase so the previous phase's override pose does
        // not leak into the next seed; the seed pose is the same Idle frame.
        engine::Animator animator{*dragon};
        animator.play(0);
        animator.update(1.0F / 60.0F); // seed pose for the ragdoll

        engine::Ragdoll ragdoll(physics, animator, modelToWorld, selfCollide);
        if (!ragdoll.valid() || ragdoll.bodyCount() != 15) {
            engine::Log::error("testRagdoll: build failed (self={}, valid={}, bodies={})",
                selfCollide, ragdoll.valid(), ragdoll.bodyCount());
            return false;
        }

        // Hinge-sign audit (the elbow-inversion root-cause guard): pins the
        // anatomical convention the limit windows in Ragdoll.cpp kSpecs are
        // built for. Measured from the seed skeleton itself, so it survives
        // any re-export of the DAE: the anterior comes from the toe bones
        // (feet point forward in the Idle seed — well conditioned no matter
        // what the arms do), up is hips-to-head, and the shoulder line is
        // the exact vector the Ragdoll turns into its hinge Z axis (same
        // modelToWorld mapping). The sign of anterior vs right x up
        // tells whether the rig's Left/Right bone layout is mirrored versus
        // anatomy; from that handedness the flexion signs follow: knee
        // flexion (heel backwards) reads POSITIVE, elbow flexion (hand
        // forwards) NEGATIVE on this rig. The windows [-0.10,+2.40] (knee)
        // and [-2.50,+0.10] (elbow) only work under that handedness; a flip
        // here is the "inside-out elbow" bug back again.
        if (!selfCollide) {
            const glm::mat4 toWorld = modelToWorld;
            const auto worldOf = [&](const char* bone) {
                const int idx = animator.nodeIndexForBone(bone);
                return glm::vec3{toWorld * animator.nodeGlobalTransform(idx)[3]};
            };
            const glm::vec3 up = glm::normalize(worldOf("Head") - worldOf("Hips"));
            const glm::vec3 shoulderLine
                = glm::normalize(worldOf("RightArm") - worldOf("LeftArm"));
            float worstToeAsymmetry = 0.0F;
            for (const char* sideName : {"Left", "Right"}) {
                const glm::vec3 toeDir
                    = worldOf((std::string{sideName} + "ToeBase").c_str())
                    - worldOf((std::string{sideName} + "Foot").c_str());
                const glm::vec3 anterior
                    = glm::normalize(toeDir - up * glm::dot(toeDir, up));
                const float handedness
                    = glm::sign(glm::dot(anterior, glm::cross(shoulderLine, up)));
                // -1 = mirrored bone layout: the shoulder line (Ragdoll Z
                // axis) points anatomically LEFT, so knee flexion measures
                // POSITIVE and elbow flexion NEGATIVE. +1 would be a
                // textbook rig needing the swapped windows (and a kSpecs
                // re-derivation); 0 = the skeleton gave no usable anterior.
                engine::Log::info("testRagdoll: hinge-sign audit {} toe anterior "
                    "vs right x up {:+.0f} (-1 = mirrored layout: knee +, elbow -)",
                    sideName == std::string_view{"Left"} ? "left" : "right",
                    handedness);
                if (handedness >= 0.0F) {
                    engine::Log::error("testRagdoll: hinge-sign audit failed on the "
                        "{} side - the elbow/knee windows in Ragdoll.cpp kSpecs are "
                        "built for a mirrored layout (elbow flexion NEGATIVE, knee "
                        "flexion POSITIVE)", sideName);
                    ok = false;
                }
                worstToeAsymmetry = glm::max(worstToeAsymmetry,
                    std::abs(glm::dot(anterior, up)));
            }
            if (worstToeAsymmetry > 0.70F) { // toes must not point at the sky
                engine::Log::error("testRagdoll: hinge-sign audit lost the toe "
                    "anterior (pointing away from the ground?)");
                ok = false;
            }
        }

        // A 2 m dynamic box spawned 15 m up: it reaches the settled pile at
        // ~15 m/s (0.26 m per step) — without CCD on spawned props it
        // tunnels through the thin limb capsules instead of landing on it.
        JPH::BodyID fastBox = physics.spawnBody(
            {engine::PhysicsBodyDesc::Shape::Box, {0.0F, 15.0F, 0.0F}, {1.0F, 1.0F, 1.0F}, 1.0F});

        const float hipsStart = ragdoll.hipsPosition().y;
        float worstStretch = 0.0F;
        bool finite = true;
        for (int step = 0; step < 120; ++step) {
            physics.step(1.0F / 60.0F);
            ragdoll.update();
            worstStretch = glm::max(worstStretch, ragdoll.maxJointStretch());
            const glm::vec3 hips = ragdoll.hipsPosition();
            finite = finite && std::isfinite(hips.x) && std::isfinite(hips.y) && std::isfinite(hips.z);
        }
        const float hipsEnd = ragdoll.hipsPosition().y;
        const float boxEndY = physics.world()->GetBodyInterface().GetPosition(fastBox).GetY();

        engine::Log::info("testRagdoll: self={} hips {:.2f} -> {:.2f}, boxEndY {:.2f}, "
            "jointStretch end={:.4f} worst={:.4f}, maxSpeed={:.2f}, finite={}",
            selfCollide, hipsStart, hipsEnd, boxEndY, ragdoll.maxJointStretch(), worstStretch,
            ragdoll.maxBodySpeed(), finite);
        const std::vector<float> hinges = ragdoll.hingeAngles();
        if (hinges.size() >= 4) {
            // Knee flexion is positive (heel backwards), elbow flexion
            // negative (hand forwards) on this rig — the hinge-sign audit
            // above pins it: an inverted sign here would mean the hinge axes
            // point the wrong anatomical way.
            engine::Log::info("testRagdoll: self={} knees {:+.2f}/{:+.2f} rad, "
                "elbows {:+.2f}/{:+.2f} rad",
                selfCollide, hinges[0], hinges[1], hinges[2], hinges[3]);
        }

        // Landed ON the props (not through) and the fast box rested on the
        // pile/platform instead of tunneling through to the terrain.
        ok = ok && finite && hipsEnd > 0.8F && boxEndY > 0.9F
            && (selfCollide || hipsStart - hipsEnd > 0.2F);
        // The ragdoll destructs here: constraints then bodies detach cleanly
        // (the second phase reuses the same world over the same terrain).
    }

    // Jump-then-ragdoll inertia: the constructor's inheritedVelocity must land
    // on every body and carry the doll ballistic-style — a mid-jump toggle
    // keeps the rise, a walk keeps the forward drift, the doll FLIES instead
    // of dropping dead in place. Fresh world: the loop's settled props crowd
    // the seed spot, the +Z plain is open (the ramp sits at -Z).
    {
        engine::PhysicsWorld flightWorld;
        flightWorld.addStaticTerrain(terrain);
        engine::Animator animator{*dragon};
        animator.play(0);
        animator.update(1.0F / 60.0F);

        const glm::vec3 launch{0.0F, 7.0F, 8.0F}; // jump rise + walk forward (+Z)
        engine::Ragdoll ragdoll(flightWorld, animator, modelToWorld, false, launch);
        if (!ragdoll.valid()) {
            engine::Log::error("testRagdoll: inertia build failed");
            return false;
        }
        // Seeding is exact before the first step: the velocity is pure state,
        // maxBodySpeed() reads it straight off the bodies.
        const float seededSpeed = ragdoll.maxBodySpeed();
        const glm::vec3 hipsStart = ragdoll.hipsPosition();
        float peakY = hipsStart.y;
        for (int step = 0; step < 30; ++step) {
            flightWorld.step(1.0F / 60.0F);
            ragdoll.update();
            peakY = glm::max(peakY, ragdoll.hipsPosition().y);
        }
        const glm::vec3 hipsEnd = ragdoll.hipsPosition();
        const float rise = peakY - hipsStart.y;
        const float drift = hipsEnd.z - hipsStart.z;
        engine::Log::info("testRagdoll: inertia seed speed {:.2f} (want {:.2f}), "
            "rise {:.2f} m, drift +Z {:.2f} m",
            seededSpeed, glm::length(launch), rise, drift);
        // Both components of the vector must show before gravity wins (0.5 s
        // at -9.81: ~2.3 m up, ~4 m forward — thresholds leave a wide margin).
        ok = ok && std::abs(seededSpeed - glm::length(launch)) < 0.05F
            && rise > 0.3F && drift > 0.5F;
    }

    // Animation momentum: the clips' last two sampled poses are finite-
    // differenced per body part, so every limb seeds with the velocity its
    // bones were carrying — a mid-stride walk hands the swing over to the
    // ragdoll (a waving arm keeps waving) instead of one uniform glide.
    {
        engine::PhysicsWorld walkWorld;
        walkWorld.addStaticTerrain(terrain);
        engine::Animator animator{*dragon};
        animator.play(2); // Walking (clip 0 = the model's own, 1 = Idle here)
        for (int i = 0; i < 45; ++i) {
            animator.update(1.0F / 60.0F); // into a full stride
        }

        const glm::vec3 launch{0.0F, 0.0F, 8.0F}; // walking pace, +Z
        engine::Ragdoll ragdoll(walkWorld, animator, modelToWorld, false, launch);
        if (!ragdoll.valid()) {
            engine::Log::error("testRagdoll: momentum build failed");
            return false;
        }
        const glm::vec3 hipsVelocity = ragdoll.partLinearVelocity(0);
        const glm::vec3 handVelocity = ragdoll.partLinearVelocity(11); // left hand
        const glm::vec3 forearmSpin = ragdoll.partAngularVelocity(10); // left forearm
        const glm::vec3 footVelocity = ragdoll.partLinearVelocity(5);  // left foot
        const glm::vec3 thighSpin = ragdoll.partAngularVelocity(3);    // left thigh
        const float perPartSpread = glm::length(handVelocity - hipsVelocity);
        engine::Log::info("testRagdoll: momentum hips {:.2f}/{:.2f}/{:.2f} m/s, "
            "hand-vs-hips spread {:.2f} m/s, forearm spin {:.2f} rad/s",
            hipsVelocity.x, hipsVelocity.y, hipsVelocity.z, perPartSpread,
            glm::length(forearmSpin));
        engine::Log::info("testRagdoll: momentum foot {:.2f}/{:.2f}/{:.2f} m/s (spread {:.2f}), "
            "thigh spin {:.2f} rad/s",
            footVelocity.x, footVelocity.y, footVelocity.z,
            glm::length(footVelocity - hipsVelocity), glm::length(thighSpin));

        // The pelvis carries (almost exactly) the capsule's velocity; the hand
        // carries MORE — its own swing relative to the body; the forearm spins
        // with the elbow's bend rate. All three prove the per-part handover.
        ok = ok && std::abs(hipsVelocity.z - launch.z) < 1.0F && perPartSpread > 0.25F
            && glm::length(forearmSpin) > 0.25F;

        // The momentum handover must not destabilize the landing: 2 s of
        // walking-pace tumble stays finite, inside the hinge limits, and the
        // doll comes to rest.
        float worstStretch = 0.0F;
        bool finite = true;
        for (int step = 0; step < 300; ++step) {
            walkWorld.step(1.0F / 60.0F);
            ragdoll.update();
            worstStretch = glm::max(worstStretch, ragdoll.maxJointStretch());
            const glm::vec3 hips = ragdoll.hipsPosition();
            finite = finite && std::isfinite(hips.x) && std::isfinite(hips.y) && std::isfinite(hips.z);
            if (step == 29 || step == 89 || step == 299) {
                engine::Log::info("testRagdoll: momentum t={} s, maxSpeed {:.2f} m/s, hips z {:.2f}",
                    static_cast<float>(step + 1) / 60.0F, ragdoll.maxBodySpeed(), hips.z);
            }
        }
        const std::vector<float> hinges = ragdoll.hingeAngles();
        bool hingesSane = hinges.size() >= 4;
        for (float angle : hinges) { // knee [-0.10, +2.40], elbow [-2.50, +0.10]
            hingesSane = hingesSane && angle > -2.55F && angle < 2.65F;
        }
        const float restSpeed = ragdoll.maxBodySpeed();
        engine::Log::info("testRagdoll: momentum landing stretch worst={:.4f}, "
            "restSpeed {:.2f} m/s, finite={}",
            worstStretch, restSpeed, finite);
        ok = ok && finite && hingesSane && worstStretch < 0.25F && restSpeed < 1.0F;
    }
    return ok;
}

// M2 check: full GL pipeline render + screenshot dump for manual verification.
bool runRenderer(engine::Window& window, engine::SceneRenderer* graphics, const char* artifactDirectory);
bool continueRendererTest(engine::Window& window, engine::SceneRenderer& renderer,
    const engine::Terrain& terrain, engine::MeshHandle terrainMesh, const std::array<engine::TextureHandle, 5>& terrainTextures,
    engine::Animator&& animator, const std::vector<engine::MeshHandle>& dragonMeshHandles,
    const std::array<engine::TextureHandle, 3>& dragonTextures, const glm::mat4& dragonFit);

bool runRenderer(engine::Window& window, engine::SceneRenderer* graphics, const char* artifactDirectory)
{
    namespace fs = std::filesystem;
    renderArtifactDirectory = artifactDirectory;
    fs::create_directories(renderArtifactDirectory);
    const fs::path assetsDir{CANDY_ASSETS_DIR};

    std::unique_ptr<engine::SceneRenderer> owner;
    if (!graphics) {
        auto result = engine::createSceneRenderer(engine::RenderBackend::OpenGL);
        if (!result) { return false; }
        owner = std::move(*result);
        graphics = owner.get();
    }
    engine::SceneRenderer& renderer = *graphics;
    if (auto initialized = owner ? renderer.init() : std::expected<void, engine::AssetError>{}; !initialized) {
        engine::Log::error("runRenderer: init failed: {}", initialized.error().message);
        return false;
    }
    const auto [framebufferWidth, framebufferHeight] = window.framebufferSize();
    renderer.resize(framebufferWidth, framebufferHeight);

    // Terrain: procedural hills — the SAME level the game runs on. This
    // screenshot is where mesh-vs-collider agreement (the quad diagonal), the
    // regenerated blend map and the avatar grounding are verified visually.
    const engine::Terrain terrain = engine::Terrain::makeHills();
    const engine::MeshHandle terrainMesh = renderer.uploadTerrainMesh(engine::generateTerrainMesh(terrain));
    const std::array<engine::TextureHandle, 5> terrainTextures = {
        renderer.createTextureFromFile((assetsDir / "terrain/blendMap.png").string(), true),
        renderer.createTextureFromFile((assetsDir / "terrain/grass.png").string(), true),
        renderer.createTextureFromFile((assetsDir / "terrain/rTexture.png").string(), true),
        renderer.createTextureFromFile((assetsDir / "terrain/gTexture.png").string(), true),
        renderer.createTextureFromFile((assetsDir / "terrain/bTexture.png").string(), true),
    };

    // CONTROL RIG: back to the 2017 hero (ganfaul) with the Walking clip.
    auto dragon = engine::Model::loadFromFile((assetsDir / "objects/dragon/ganfaul_m_aure.dae").generic_string());
    if (!dragon) {
        engine::Log::error("runRenderer: dragon failed: {}", dragon.error().message);
        return false;
    }
    dragon->loadAnimations((assetsDir / "objects/dragon/Idle.dae").generic_string());
    dragon->loadAnimations((assetsDir / "objects/dragon/Walking.dae").generic_string());

    engine::Animator animator{*dragon};
    animator.play(2); // Walking: compare limbs against the bind pose

    const engine::Aabb dragonAabb = engine::generateAabb(*dragon);
    const float dragonMaxExtent = glm::max(dragonAabb.halfExtents.x,
        glm::max(dragonAabb.halfExtents.y, dragonAabb.halfExtents.z));
    const float dragonScale = 1.8F / (2.0F * dragonMaxExtent);
    const glm::vec3 spot = terrain.findScenicSpot();
    const glm::mat4 dragonFit = glm::translate(glm::mat4{1.0F}, spot + glm::vec3{0.0F, 3.0F, 0.0F})
        * glm::scale(glm::mat4{1.0F}, glm::vec3{dragonScale})
        * glm::translate(glm::mat4{1.0F}, -dragonAabb.center);

    const auto& material = dragon->materials().empty() ? engine::Model::Material{} : dragon->materials().front();
    // The DAE references textures relative to its own folder; resolve against
    // sourceDirectory() and pass the JOINED path down — the raw "textures/…"
    // string only resolves when the process CWD happens to be that folder.
    const auto resolved = [&dragon](const std::string& file) {
        if (file.empty() || !fs::exists(fs::path{dragon->sourceDirectory()} / file)) {
            return file; // fall through to the assetsDir fallback below
        }
        return (fs::path{dragon->sourceDirectory()} / file).generic_string();
    };
    const auto fallback = [&assetsDir](const char* file) {
        return (assetsDir / "objects/dragon/textures" / file).generic_string();
    };
    std::string diffuseFile = resolved(material.diffuse);
    if (!fs::exists(diffuseFile)) {
        diffuseFile = fallback("Ganfaul_diffuse.png");
    }
    std::string normalFile = resolved(material.normal);
    if (!fs::exists(normalFile)) {
        normalFile = fallback("Ganfaul_normal.png");
    }
    std::string specularFile = resolved(material.specular);
    if (!fs::exists(specularFile)) {
        specularFile = fallback("Ganfaul_specular.png");
    }
    const std::array<engine::TextureHandle, 3> dragonTextures = {
        renderer.createTextureFromFile(diffuseFile, true),
        renderer.createTextureFromFile(normalFile),
        renderer.createTextureFromFile(specularFile),
    };
    // GPU skinning (the palette formula handles the unit compensation).
    std::vector<engine::MeshHandle> dragonMeshHandles;
    for (const auto& mesh : dragon->meshes()) {
        dragonMeshHandles.push_back(renderer.uploadMesh(mesh));
    }

    return continueRendererTest(window, renderer, terrain, terrainMesh, terrainTextures,
        std::move(animator), dragonMeshHandles, dragonTextures, dragonFit);
}

// Second half of the renderer selftest: physics bodies, camera, render passes.
bool continueRendererTest(engine::Window& window, engine::SceneRenderer& renderer,
    const engine::Terrain& terrain, engine::MeshHandle terrainMesh, const std::array<engine::TextureHandle, 5>& terrainTextures,
    engine::Animator&& animator, const std::vector<engine::MeshHandle>& dragonMeshHandles,
    const std::array<engine::TextureHandle, 3>& dragonTextures, const glm::mat4& dragonFit)
{
    std::vector<glm::mat4> bones(animator.bonePalette().size(), glm::mat4{1.0F});
    const auto drawInstanced = [&renderer](engine::MeshHandle mesh,
        std::span<const glm::mat4> instances, const glm::vec3& color) {
        renderer.draw(engine::InstancedDraw{mesh, {instances.begin(), instances.end()}, color});
    };
    const auto drawSkinned = [&renderer, &bones](engine::MeshHandle mesh,
        const glm::mat4& model, const std::array<engine::TextureHandle, 3>& textures) {
        renderer.draw(engine::SkinnedDraw{mesh, model, textures, bones});
    };
    const engine::MeshHandle boxMesh = renderer.uploadMesh(engine::makeBoxMesh({0.5F, 0.5F, 0.5F}));
    const engine::MeshHandle sphereMesh = renderer.uploadMesh(engine::makeSphereMesh(0.5F)); // same template as the interactive path
    const engine::MeshHandle cylinderMesh = renderer.uploadMesh(engine::makeCylinderMesh(0.5F, 0.5F));

    engine::PhysicsWorld physics;
    physics.addStaticTerrain(terrain);
    physics.spawnBody({engine::PhysicsBodyDesc::Shape::Box, {2.0F, 4.0F, 0.0F}, {0.5F, 0.5F, 0.5F}, 1.0F});
    physics.spawnBody({engine::PhysicsBodyDesc::Shape::Sphere, {-2.0F, 6.0F, 1.0F}, {1.0F, 0.0F, 0.0F}, 1.0F});
    physics.spawnBody({engine::PhysicsBodyDesc::Shape::Cylinder, {0.0F, 8.0F, 2.0F}, {0.5F, 1.0F, 0.0F}, 1.0F});

    const auto [framebufferWidth, framebufferHeight] = window.framebufferSize();
    // The avatar is feet-anchored (see dragonFit in main): stand it on the
    // terrain at capsule-center height so the selftest scene stays sensible.
    const glm::mat4 dragonWorld = glm::translate(glm::mat4{1.0F},
        glm::vec3{0.0F, terrain.heightAt(0.0F, 0.0F) + 0.9F, 0.0F}) * dragonFit;

    engine::Camera camera;
    camera.m_target = glm::vec3{dragonWorld[3]} + glm::vec3{0.0F, 0.8F, 0.0F}; // the standing avatar
    camera.m_distance = 16.0F;
    camera.m_pitch = 25.0F;
    camera.m_yaw = 210.0F;

    engine::Environment environment{
        .view = camera.viewMatrix(),
        .projection = camera.projectionMatrix(
            static_cast<float>(framebufferWidth) / static_cast<float>(framebufferHeight)),
        .cameraPosition = camera.position(),
        .sunDirection = glm::normalize(glm::vec3{0.4F, -1.0F, 0.2F}),
    };
    const glm::mat4 lightView = glm::lookAt(
        camera.m_target - environment.sunDirection * 100.0F, camera.m_target, glm::vec3{0.0F, 1.0F, 0.0F});
    const glm::mat4 lightViewProjection
        = glm::ortho(-60.0F, 60.0F, -60.0F, 60.0F, 1.0F, 300.0F) * lightView;

    const auto buildInstances = [&physics](engine::PhysicsBodyDesc::Shape shape) {
        std::vector<glm::mat4> matrices;
        for (const auto& snapshot : physics.snapshots()) {
            if (snapshot.shape != shape) {
                continue;
            }
            matrices.push_back(glm::translate(glm::mat4{1.0F}, snapshot.position)
                * glm::mat4_cast(snapshot.rotation)
                * game::shapeInstanceScale(shape, snapshot.extents));
        }
        return matrices;
    };

    // Warm up into a clear mid-stride pose before the captured frames.
    for (int warmup = 0; warmup < 15; ++warmup) {
        animator.update(1.0F / 30.0F);
    }

    for (int frame = 0; frame < 3; ++frame) {
        animator.update(1.0F / 30.0F); // advance deeper into the walk cycle
        if (frame >= 1) {
            const auto palette = animator.bonePalette();
            bones.assign(palette.begin(), palette.end());
        }
        physics.step(1.0F / 60.0F);

        renderer.beginFrame(environment);
        renderer.beginShadowPass(lightViewProjection);
        renderer.draw(engine::TerrainDraw{terrainMesh, terrainTextures});
        for (const engine::MeshHandle meshHandle : dragonMeshHandles) {
            drawSkinned(meshHandle, dragonWorld, dragonTextures);
        }
        drawInstanced(
            boxMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Box), {0.6F, 0.4F, 0.3F});
        drawInstanced(
            sphereMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Sphere), {0.3F, 0.5F, 0.7F});
        drawInstanced(
            cylinderMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Cylinder), {0.4F, 0.6F, 0.4F});
        renderer.endShadowPass();

        renderer.beginMainPass();
        renderer.drawSky();
        renderer.draw(engine::TerrainDraw{terrainMesh, terrainTextures});
        for (const engine::MeshHandle meshHandle : dragonMeshHandles) {
            drawSkinned(meshHandle, dragonWorld, dragonTextures);
        }
        drawInstanced(
            boxMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Box), {0.6F, 0.4F, 0.3F});
        drawInstanced(
            sphereMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Sphere), {0.3F, 0.5F, 0.7F});
        drawInstanced(
            cylinderMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Cylinder), {0.4F, 0.6F, 0.4F});
        renderer.endMainPass();

        if (frame == 0) {
            if (!renderer.saveScreenshot((renderArtifactDirectory + "/selftest_bind.png"))) { return false; }
        } else if (frame == 1) {
            if (!renderer.saveScreenshot((renderArtifactDirectory + "/selftest_probe.png"))) { return false; }
            renderer.beginOverlayPass();
            renderer.draw(engine::WireframeDraw{terrainMesh, {1.0F, 0.8F, 0.1F}, 0.35F});
            // Keep the overlay probe beside the avatar, inside this camera's view.
            const glm::mat4 overlayInstance = glm::translate(glm::mat4{1.0F},
                glm::vec3{dragonWorld[3]} + glm::vec3{2.0F, 1.0F, 0.0F});
            renderer.draw(engine::ColliderDraw{boxMesh, {overlayInstance},
                {0.1F, 1.0F, 0.2F}, 0.5F});
            renderer.endOverlayPass();
            if (!renderer.saveScreenshot((renderArtifactDirectory + "/selftest_overlays.png"))) { return false; }
        }
        renderer.present(window);
    }

    // CORPSE-vs-props check: drop a ragdoll onto a static box platform +
    // cylinder pillar, drop a fast dynamic box onto the settled pile, then
    // render the skinned corpse WITH its real capsule colliders overlaid in
    // bright green. The screenshot must show green capsule surfaces resting
    // exactly on the prop tops; the (fatter) skinned mesh may poke a few
    // centimeters into them — that is the visual-vs-collider gap, not physics.
    {
        // The renderer-test avatar stands at terrain.findScenicSpot() (~180 m
        // from the origin). Anchor everything to the SEED POSE: probe the seed
        // at lift 0, then rebuild the ragdoll lifted so the platform (top =
        // local terrain + 1.2 m, so it visibly pokes out of the hill) stays
        // 0.6+ m below the lowest seeded capsule.
        const auto makeRagdoll = [&](float lift) {
            return std::make_unique<engine::Ragdoll>(physics, animator,
                glm::translate(glm::mat4{1.0F}, glm::vec3{0.0F, lift, 0.0F}) * dragonWorld, false);
        };
        std::unique_ptr<engine::Ragdoll> ragdoll = makeRagdoll(0.0F);
        if (!ragdoll->valid()) {
            engine::Log::error("continueRendererTest: ragdoll build failed");
            return false;
        }
        float seedLowest = 1e9F;
        glm::vec3 seedCenter{0.0F};
        {
            const auto snaps = ragdoll->colliderSnapshots();
            for (const auto& c : snaps) {
                const glm::vec3 axis = c.rotation * glm::vec3{0.0F, 1.0F, 0.0F};
                seedLowest = glm::min(seedLowest, (c.center - (glm::abs(axis) * c.halfCylinder + c.radius)).y);
                seedCenter += c.center;
            }
            seedCenter /= static_cast<float>(snaps.size());
        }
        const float terrainUnderPile = terrain.heightAt(seedCenter.x, seedCenter.z);
        const float platformTop = terrainUnderPile + 1.2F;
        const float seedLift = glm::max(0.0F, platformTop + 0.6F - seedLowest);
        if (seedLift > 0.01F) {
            ragdoll = makeRagdoll(seedLift); // rebuild: same animator pose, lifted seed
            seedLowest += seedLift;
        }
        physics.spawnBody({engine::PhysicsBodyDesc::Shape::Box,
            {seedCenter.x, platformTop - 0.5F, seedCenter.z}, {1.5F, 0.5F, 1.5F}, 0.0F});
        physics.spawnBody({engine::PhysicsBodyDesc::Shape::Cylinder,
            {seedCenter.x + 2.4F, platformTop - 0.5F, seedCenter.z}, {0.5F, 0.5F, 0.0F}, 0.0F});
        JPH::BodyID fastBox = physics.spawnBody(
            {engine::PhysicsBodyDesc::Shape::Box, {seedCenter.x + 1.8F, seedLowest + 15.0F, seedCenter.z},
                {1.0F, 1.0F, 1.0F}, 1.0F}); // offset: lands beside the corpse so it stays visible

        for (int step = 0; step < 120; ++step) {
            physics.step(1.0F / 60.0F);
            ragdoll->update();
        }

        // Numeric read-back: capsule clearance against the platform top
        // (0 = resting ON it; negative = collider itself inside it).
        float clearanceOnPlatform = 1e9F;
        float clearanceAny = 1e9F;
        for (const auto& collider : ragdoll->colliderSnapshots()) {
            const glm::vec3 axis = collider.rotation * glm::vec3{0.0F, 1.0F, 0.0F};
            const glm::vec3 halfExtent = glm::abs(axis) * collider.halfCylinder + collider.radius;
            const float clearance = (collider.center - halfExtent).y - platformTop;
            clearanceAny = glm::min(clearanceAny, clearance);
            if (glm::abs(collider.center.x - seedCenter.x) < 1.4F
                && glm::abs(collider.center.z - seedCenter.z) < 1.4F) {
                clearanceOnPlatform = glm::min(clearanceOnPlatform, clearance);
            }
        }
        engine::Log::info("continueRendererTest: capsule clearance vs platform top: on-platform "
            "{:+.3f} m, any part {:+.3f} m; fast box rests at y {:.2f} (top {:.2f})",
            clearanceOnPlatform, clearanceAny, physics.world()->GetBodyInterface().GetPosition(fastBox).GetY(), platformTop);

        // Static spawned bodies are intentionally excluded from snapshots()
        // ("static geometry is drawn by dedicated renderers"), and these test
        // platforms have no dedicated renderer — draw them explicitly here.
        const glm::mat4 platformInstance
            = glm::translate(glm::mat4{1.0F}, glm::vec3{seedCenter.x, platformTop - 0.5F, seedCenter.z})
            * glm::scale(glm::mat4{1.0F}, glm::vec3{3.0F, 1.0F, 3.0F}); // box platform: 3x1x3
        const glm::mat4 pillarInstance
            = glm::translate(glm::mat4{1.0F}, glm::vec3{seedCenter.x + 2.4F, platformTop - 0.5F, seedCenter.z})
            * glm::scale(glm::mat4{1.0F}, glm::vec3{1.0F, 0.5F, 1.0F}); // pillar: 1 m tall, r 0.5

        camera.m_target = ragdoll->hipsPosition(); // aim at the pile
        camera.m_distance = 9.0F;
        camera.m_pitch = 32.0F;
        camera.m_yaw = 200.0F;
        const engine::Environment ragdollEnvironment{
            .view = camera.viewMatrix(),
            .projection = camera.projectionMatrix(
                static_cast<float>(framebufferWidth) / static_cast<float>(framebufferHeight)),
            .cameraPosition = camera.position(),
            .sunDirection = glm::normalize(glm::vec3{0.4F, -1.0F, 0.2F}),
        };
        const glm::mat4 ragdollLightView = glm::lookAt(
            camera.m_target - ragdollEnvironment.sunDirection * 100.0F, camera.m_target,
            glm::vec3{0.0F, 1.0F, 0.0F});
        const glm::mat4 ragdollLightProjection
            = glm::ortho(-20.0F, 20.0F, -20.0F, 20.0F, 1.0F, 300.0F) * ragdollLightView;

        // The REAL colliders: cylinder template for each capsule's axis
        // segment + sphere caps at both ends, bright green.
        std::vector<glm::mat4> colliderSegments;
        std::vector<glm::mat4> colliderCaps;
        for (const auto& collider : ragdoll->colliderSnapshots()) {
            const glm::mat4 world = glm::translate(glm::mat4{1.0F}, collider.center)
                * glm::mat4_cast(collider.rotation);
            colliderSegments.push_back(world * glm::scale(glm::mat4{1.0F},
                glm::vec3{2.0F * collider.radius, collider.halfCylinder, 2.0F * collider.radius}));
            const glm::vec3 capOffset{0.0F, collider.halfCylinder, 0.0F};
            const glm::mat4 capScale = glm::scale(glm::mat4{1.0F}, glm::vec3{2.0F * collider.radius});
            colliderCaps.push_back(glm::translate(glm::mat4{1.0F}, collider.center + collider.rotation * capOffset) * capScale);
            colliderCaps.push_back(glm::translate(glm::mat4{1.0F}, collider.center - collider.rotation * capOffset) * capScale);
        }

        const auto palette = animator.bonePalette();
        bones.assign(palette.begin(), palette.end()); // the ragdoll pose
        renderer.beginFrame(ragdollEnvironment);
        for (const bool shadow : {true, false}) {
            if (shadow) {
                renderer.beginShadowPass(ragdollLightProjection);
            } else {
                renderer.beginMainPass();
                renderer.drawSky();
            }
            renderer.draw(engine::TerrainDraw{terrainMesh, terrainTextures});
            for (const engine::MeshHandle meshHandle : dragonMeshHandles) {
                drawSkinned(meshHandle, dragonWorld, dragonTextures);
            }
            for (const auto [shape, mesh] : {
                     std::pair{engine::PhysicsBodyDesc::Shape::Box, boxMesh},
                     std::pair{engine::PhysicsBodyDesc::Shape::Sphere, sphereMesh},
                     std::pair{engine::PhysicsBodyDesc::Shape::Cylinder, cylinderMesh}}) {
                drawInstanced(mesh, buildInstances(shape), {0.6F, 0.4F, 0.3F});
            }
            drawInstanced(boxMesh, std::span{&platformInstance, 1}, {0.45F, 0.42F, 0.4F});
            drawInstanced(cylinderMesh, std::span{&pillarInstance, 1}, {0.45F, 0.42F, 0.4F});
            drawInstanced(cylinderMesh, colliderSegments, {0.1F, 1.0F, 0.2F});
            drawInstanced(sphereMesh, colliderCaps, {0.1F, 1.0F, 0.2F});
            if (shadow) {
                renderer.endShadowPass();
            } else {
                renderer.endMainPass();
            }
        }

        const bool saved = renderer.saveScreenshot((renderArtifactDirectory + "/selftest_ragdoll_colliders.png"));
        renderer.present(window);
        if (!saved || dragonMeshHandles.empty()) {
            return false;
        }
        return runRendererContractTest(renderer, window, dragonMeshHandles.front(),
            dragonTextures, environment, dragonWorld, bones, renderArtifactDirectory);
    }
}
} // namespace selftest
