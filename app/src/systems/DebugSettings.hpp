#pragma once

namespace game {

// Scene-wide toggles owned by the debug UI, stored once in the registry
// context. The UI writes them; the systems read them.
struct DebugSettings {
    bool ragdollToggleRequested = false; // set by the Physics panel, consumed next frame
    bool avatarDead = false;
    bool ragdollSelfCollide = true;
    bool ragdollMotors = true;
    bool ragdollStandingAssist = true;
    bool ragdollRestartRequested = false;
    float motorFrequency = 6.0F;
    float motorDamping = 1.0F;
    float motorTorque = 160.0F;
    float ragdollPushImpulse = 35.0F;
    bool ragdollPushRequested = false;
    bool showPropColliders = true;
    bool showTerrainCollider = false;
    bool showUi = true;
    bool showDemo = false;
};

} // namespace game
