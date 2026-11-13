// ArmReach.cpp -- the right-arm IK reach feature (see ArmReach.hpp). The
// per-frame pass works on the pose the animator JUST sampled: the desired
// target is clamped by the physics sensor, fast swings punch dynamic props,
// and the two-bone solve blends into the snapshot and commits WITHOUT
// ending the crossfade running underneath (Animator::commitPose).
#include <span>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>

#include <engine/assets/Animator.hpp>
#include <engine/physics/PhysicsWorld.hpp>
#include <engine/renderers/gl/GlRenderer.hpp>
#include <engine/scene/Camera.hpp>

#include "ArmReach.hpp"

namespace game {

void ArmReach::attach(const engine::Animator& animator)
{
    m_attached = m_ik.attach(animator, "RightArm", "RightForeArm", "RightHand");
}

void ArmReach::resetForRagdoll()
{
    m_tuning.weight = 0.0F;
    m_tuning.hasDesired = false;
    m_tuning.hasClamped = false;
}

void ArmReach::update(engine::Animator& animator, const glm::mat4& modelToWorld,
    const engine::Camera& camera, engine::PhysicsWorld* physics, const bool reaching,
    const float deltaSeconds)
{
    IkTuning& ik = m_tuning;
    if (!m_attached || !ik.enabled) {
        return;
    }

    // Weight fades toward the held/released state.
    const float weightTarget = reaching ? 1.0F : 0.0F;
    const float fadeStep = glm::max(deltaSeconds, 1e-4F) / glm::max(ik.fadeTime, 1e-3F);
    if (ik.weight < weightTarget) {
        ik.weight = glm::min(ik.weight + fadeStep, weightTarget);
    } else {
        ik.weight = glm::max(ik.weight - fadeStep, weightTarget);
    }

    if (ik.weight <= 0.0F || physics == nullptr) {
        ik.hasDesired = false;
        ik.hasClamped = false;
        ik.hasTarget = false;
        return;
    }

    // Desired reach: straight out from the shoulder along the view axis (the
    // avatar faces renderedYaw + 180, which is the camera's forward
    // direction).
    const glm::mat4 g2w = engine::TwoBoneIk::gMToWorldMatrix(modelToWorld);
    const glm::vec3 shoulderWorld
        = glm::vec3{g2w * animator.nodeGlobalTransform(m_ik.chain().root)[3]};
    glm::vec3 forward = camera.forward();
    forward.y = 0.0F;
    forward = glm::length(forward) > 1e-4F ? glm::normalize(forward)
                                           : glm::vec3{0.0F, 0.0F, 1.0F};
    const glm::vec3 desired = shoulderWorld + forward * ik.reachDistance;
    const glm::vec3 handWorld
        = glm::vec3{g2w * animator.nodeGlobalTransform(m_ik.chain().end)[3]};

    // Sweep from the hand's last safe point (or its animated position on the
    // first frame) — obstacles between the hand and the target cannot be
    // crossed.
    const glm::vec3 from = ik.hasClamped ? ik.clampedTarget : handWorld;
    const auto clamped = physics->clampSphereTarget(from, desired, ik.handRadius);

    // Punch feedback: impulse from the DESIRED target's speed (the pre-clamp
    // intent — a clamped hand keeps pushing).
    ik.punchSpeed = ik.hasDesired
        ? glm::length(desired - ik.desiredTarget) / glm::max(deltaSeconds, 1e-4F)
        : 0.0F;
    if (ik.punchSpeed > ik.punchThreshold && clamped.body != nullptr
        && clamped.body->getMass() > 0.0F) {
        const glm::vec3 impulse = (desired - ik.desiredTarget)
            / glm::max(deltaSeconds, 1e-4F) * ik.punchMass;
        clamped.body->activate(true);
        const btVector3 center = clamped.body->getCenterOfMassPosition();
        clamped.body->applyImpulse(btVector3{impulse.x, impulse.y, impulse.z},
            btVector3{clamped.hitPoint.x - center.x(), clamped.hitPoint.y - center.y(),
                clamped.hitPoint.z - center.z()});
    }

    std::vector<engine::Animator::Trs> pose = animator.snapshotPose();
    m_ik.solve(animator, modelToWorld, clamped.position, ik.weight, pose);
    animator.commitPose(pose);

    ik.desiredTarget = desired;
    ik.clampedTarget = clamped.position;
    ik.clamped = clamped.clamped;
    ik.hitDynamic = clamped.body != nullptr && clamped.body->getMass() > 0.0F;
    ik.hasDesired = true;
    ik.hasClamped = true;
    ik.hasTarget = true;
}

void ArmReach::drawPanel()
{
    if (!m_attached) {
        return;
    }
    IkTuning& ik = m_tuning;
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2{viewport->WorkPos.x + 12.0F,
        viewport->WorkPos.y + viewport->WorkSize.y - 480.0F}, ImGuiCond_FirstUseEver,
        ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{300.0F, 240.0F}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("IK reach")) {
        ImGui::TextDisabled("hold E: the arm reaches along the view axis");
        ImGui::Checkbox("IK enabled", &ik.enabled);
        ImGui::Checkbox("draw targets", &ik.drawDebug);
        ImGui::SliderFloat("reach (m)", &ik.reachDistance, 0.2F, 1.0F);
        ImGui::SliderFloat("hand radius (m)", &ik.handRadius, 0.02F, 0.15F);
        ImGui::SliderFloat("weight fade (s)", &ik.fadeTime, 0.05F, 0.5F);
        ImGui::Separator();
        ImGui::SliderFloat("punch threshold (m/s)", &ik.punchThreshold, 0.0F, 8.0F);
        ImGui::SliderFloat("punch mass (kg)", &ik.punchMass, 0.0F, 2.0F);
        ImGui::Separator();
        ImGui::Text("ik weight: %.2f", ik.weight);
        ImGui::Text("target speed: %.1f m/s", ik.punchSpeed);
        ImGui::Text("clamped: %s", ik.clamped ? (ik.hitDynamic ? "yes (dynamic)" : "yes (static)") : "no");
    }
    ImGui::End();
}

void ArmReach::drawDebug(engine::GlRenderer& renderer, const uint32_t sphereMesh) const
{
    const IkTuning& ik = m_tuning;
    if (!ik.drawDebug || !ik.hasTarget) {
        return;
    }
    glm::mat4 desiredMark
        = glm::scale(glm::translate(glm::mat4{1.0F}, ik.desiredTarget), glm::vec3{0.03F});
    renderer.drawInstanced(sphereMesh, std::span{&desiredMark, 1}, {0.2F, 0.9F, 0.3F});
    if (ik.clamped) {
        glm::mat4 clampedMark
            = glm::scale(glm::translate(glm::mat4{1.0F}, ik.clampedTarget), glm::vec3{0.05F});
        renderer.drawInstanced(sphereMesh, std::span{&clampedMark, 1}, {1.0F, 0.25F, 0.15F});
    }
}

} // namespace game
