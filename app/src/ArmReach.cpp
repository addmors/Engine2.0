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
#include <Jolt/Physics/Body/MotionProperties.h>
#include <engine/renderers/Renderer.hpp>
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
    m_tuning.hasTarget = false;
    m_tuning.clamped = false;
    m_tuning.hitDynamic = false;
    m_tuning.punchSpeed = 0.0F;
}

void ArmReach::update(engine::Animator& animator, const glm::mat4& modelToWorld,
    const engine::Camera& camera, engine::PhysicsWorld* physics, const bool reaching,
    const float deltaSeconds, const std::optional<glm::vec3> physicalHand)
{
    IkTuning& ik = m_tuning;
    ik.physicalHand = physicalHand.has_value();
    if (!m_attached || !ik.enabled) {
        resetForRagdoll();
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
    const glm::mat4& g2w = modelToWorld;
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
    const glm::vec3 from = physicalHand.value_or(ik.hasClamped ? ik.clampedTarget : handWorld);
    const auto clamped = physics->clampSphereTarget(from, desired, ik.handRadius);

    // Punch / push feedback from the DESIRED target's velocity (the pre-clamp
    // intent — a clamped hand keeps pushing). Modelled as an inelastic
    // contact between a hand of mass punchMass and the body: the impulse is
    // driven by the CLOSING speed along the contact normal, so once the body
    // moves as fast as the hand no more momentum is added. (The old version
    // re-applied hand_speed * mass EVERY frame of contact, which accumulated
    // without bound and fired props away.) The speed is capped so a frame
    // hitch or a camera whip cannot turn into a rocket.
    constexpr float maxHandSpeed = 12.0F; // m/s
    glm::vec3 handVelocity{0.0F};
    if (ik.hasDesired) {
        handVelocity = (desired - ik.desiredTarget) / glm::max(deltaSeconds, 1e-4F);
        const float speed = glm::length(handVelocity);
        if (speed > maxHandSpeed) {
            handVelocity *= maxHandSpeed / speed;
        }
    }
    ik.punchSpeed = glm::length(handVelocity);
    float bodyMass = 0.0F;
    if (!clamped.body.IsInvalid()) {
        JPH::BodyLockRead lock(physics->world()->GetBodyLockInterface(), clamped.body);
        if (lock.Succeeded() && lock.GetBody().IsDynamic()) {
            bodyMass = 1.0F / lock.GetBody().GetMotionProperties()->GetInverseMass();
        }
    }
    // Physical hands push through contacts; never add a second synthetic punch.
    if (!physicalHand.has_value() && ik.punchSpeed > ik.punchThreshold && bodyMass > 0.0F && ik.punchMass > 0.0F) {
        auto& interface = physics->world()->GetBodyInterface();
        const JPH::RVec3 hitPoint = engine::toPhysics(clamped.hitPoint);
        const glm::vec3 bodyVel = engine::physicsToGlm(interface.GetPointVelocity(clamped.body, hitPoint));
        // Sweep normal points from the body toward the hand; push along -n.
        const glm::vec3 pushDir = -clamped.hitNormal;
        const float closing = glm::dot(
            handVelocity - bodyVel, pushDir);
        if (closing > 0.0F) {
            const float effectiveMass = ik.punchMass * bodyMass / (ik.punchMass + bodyMass);
            const glm::vec3 impulse = pushDir * (closing * effectiveMass);
            interface.AddImpulse(clamped.body, engine::toPhysics(impulse), hitPoint);
        }
    }

    std::vector<engine::Animator::Trs> pose = animator.snapshotPose();
    m_ik.solve(animator, modelToWorld, clamped.position, ik.weight, pose);
    animator.commitPose(pose);

    ik.desiredTarget = desired;
    ik.clampedTarget = clamped.position;
    ik.clamped = clamped.clamped;
    ik.hitDynamic = bodyMass > 0.0F;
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
        if (ik.physicalHand) {
            ImGui::TextDisabled("Props respond to physical hand contact");
        } else {
            ImGui::SliderFloat("punch threshold (m/s)", &ik.punchThreshold, 0.0F, 8.0F);
            ImGui::SliderFloat("punch mass (kg)", &ik.punchMass, 0.0F, 2.0F);
        }
        ImGui::Separator();
        ImGui::Text("ik weight: %.2f", ik.weight);
        ImGui::Text("target speed: %.1f m/s", ik.punchSpeed);
        ImGui::Text("clamped: %s", ik.clamped ? (ik.hitDynamic ? "yes (dynamic)" : "yes (static)") : "no");
    }
    ImGui::End();
}

void ArmReach::drawDebug(engine::Renderer& renderer, const engine::MeshHandle sphereMesh) const
{
    const IkTuning& ik = m_tuning;
    if (!ik.drawDebug || !ik.hasTarget) {
        return;
    }
    glm::mat4 desiredMark
        = glm::scale(glm::translate(glm::mat4{1.0F}, ik.desiredTarget), glm::vec3{0.03F});
    renderer.draw(engine::InstancedDraw{sphereMesh, {desiredMark}, {0.2F, 0.9F, 0.3F}});
    if (ik.clamped) {
        glm::mat4 clampedMark
            = glm::scale(glm::translate(glm::mat4{1.0F}, ik.clampedTarget), glm::vec3{0.05F});
        renderer.draw(engine::InstancedDraw{sphereMesh, {clampedMark}, {1.0F, 0.25F, 0.15F}});
    }
}

} // namespace game
