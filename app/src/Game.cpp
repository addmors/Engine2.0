#include "DemoSession.hpp"
#include <engine/core/Input.hpp>
#include <engine/core/Log.hpp>
#include <engine/platform/Window.hpp>
#include <engine/renderers/Renderer.hpp>
#include <engine/scene/Components.hpp>
#include <engine/ui/Ui.hpp>

namespace game {

DemoSession::DemoSession(engine::Window& window, engine::Input& input, engine::Ui& ui, engine::Renderer& renderer)
    : window(window), input(input), ui(ui), renderer(renderer)
{
}

DemoSession::~DemoSession()
{
    // Input outlives the world, including when bootstrap or a frame throws.
    input.clearActions();
}

int DemoSession::run(unsigned frameLimit)
{
    bootstrap();
    while (!window.shouldClose()) {
        update();
        render();
        drawUi();
        renderer.renderUi(ui);
        renderer.present(window);
        if (frameLimit && --frameLimit == 0) { window.requestClose(); }
        ++frameIndex;
    }
    if (const auto* body = registry.try_get<engine::RagdollC>(avatar);
        body != nullptr && body->ragdoll != nullptr) {
        const auto hips = body->ragdoll->hipsPosition();
        engine::Log::info("avatar exit: hips=({:.3f}, {:.3f}, {:.3f}), motors={}, supported={}",
            hips.x, hips.y, hips.z, body->ragdoll->motorsEnabled(), body->ragdoll->standingSupported());
    }
    engine::Log::info("clean exit after {} frames", frameIndex);
    return 0;
}

int run(engine::Window& window, engine::Input& input, engine::Ui& ui, engine::Renderer& renderer, unsigned frameLimit)
{
    DemoSession session{window, input, ui, renderer};
    return session.run(frameLimit);
}

} // namespace game
