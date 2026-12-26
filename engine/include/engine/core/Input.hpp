#pragma once

#include <array>
#include <functional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace engine {

// Keyboard/mouse state with edge detection, fed by GLFW callbacks
// (replaces the 2017 global `Key.keys` boolean vector). On top of polling,
// key edges can be routed to subscribed action handlers (addActionOnPress /
// addActionOnRelease), pumped once per tick by dispatchActions().
class Input final {
public:
    static constexpr int m_maxKeys = 512;          // GLFW_KEY_LAST + 1
    static constexpr int m_maxMouseButtons = 8;    // GLFW_MOUSE_BUTTON_LAST + 1

    // --- callbacks (installed by Window) -----------------------------------
    void onKey(int key, int action);
    void onMouseMove(double x, double y);
    void onMouseButton(int button, int action);
    void onScroll(double xoffset, double yoffset);

    // --- actions (edge-triggered handlers, pumped by dispatchActions) -------
    // Subscribe a handler fired when the key goes down / goes up. Multiple
    // handlers per key are allowed and run in subscribe order. Handlers run
    // on the main thread (GLFW callbacks fire inside pollEvents), so they may
    // safely touch engine objects such as an Animator.
    using ActionCallback = std::function<void()>;
    void addActionOnPress(int key, ActionCallback callback);
    void addActionOnRelease(int key, ActionCallback callback);
    // Drops every subscribed handler and the pending edge queue.
    void clearActions();
    void resetState();
    // Fires the key edges queued since the previous call, then clears the
    // queue. Call exactly once per tick, AFTER Window::pollEvents().
    void dispatchActions();

    // --- frame bookkeeping ---------------------------------------------------
    // Call at the very start of a frame, BEFORE polling events: snapshots the
    // current state so pressed()/released() report per-frame edges.
    void beginFrame();

    // --- queries -------------------------------------------------------------
    [[nodiscard]] bool isDown(int key) const;
    [[nodiscard]] bool pressed(int key) const;   // went down this frame
    [[nodiscard]] bool released(int key) const;  // went up this frame
    [[nodiscard]] bool anyKeyDown() const;

    [[nodiscard]] bool mouseDown(int button) const;
    [[nodiscard]] bool mousePressed(int button) const;

    [[nodiscard]] std::pair<double, double> mousePosition() const { return {m_mouseX, m_mouseY}; }
    [[nodiscard]] std::pair<double, double> mouseDelta() const { return {m_mouseDX, m_mouseDY}; }
    [[nodiscard]] std::pair<double, double> scrollDelta() const { return {m_scrollDX, m_scrollDY}; }

private:
    [[nodiscard]] static int clampKey(int key) { return (key >= 0 && key < m_maxKeys) ? key : 0; }

    std::array<bool, m_maxKeys> m_keys{};          // current
    std::array<bool, m_maxKeys> m_prevKeys{};      // previous frame
    std::array<bool, m_maxMouseButtons> m_mouseButtons{};
    std::array<bool, m_maxMouseButtons> m_prevMouseButtons{};

    double m_mouseX = 0.0;
    double m_mouseY = 0.0;
    double m_mouseDX = 0.0;
    double m_mouseDY = 0.0;
    double m_lastX = 0.0;
    double m_lastY = 0.0;
    bool m_firstMouse = true;

    double m_scrollDX = 0.0;
    double m_scrollDY = 0.0;

    // Action subscriptions by key + the edges onKey() queued since the last
    // dispatchActions(): handlers run at a defined point of the tick, not
    // synchronously inside the GLFW callback.
    std::unordered_map<int, std::vector<ActionCallback>> m_pressActions;
    std::unordered_map<int, std::vector<ActionCallback>> m_releaseActions;
    std::vector<int> m_pendingPresses;
    std::vector<int> m_pendingReleases;
};

} // namespace engine
