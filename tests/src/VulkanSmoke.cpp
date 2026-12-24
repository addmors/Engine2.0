#include "VulkanSmoke.hpp"
#include <engine/renderers/vk/VulkanValidation.hpp>
#include <engine/renderers/SceneRenderer.hpp>
#include <engine/renderers/StaticSceneFixture.hpp>
#include <engine/platform/Window.hpp>
#include <engine/core/Log.hpp>
#include <algorithm>
#include <chrono>
#include <exception>
#include <stdexcept>

namespace engine {
    bool runVulkanSmoke(Window &window, bool automated)
    {
        VulkanValidationState validation;
        bool passed = false;
        try
        {
            // Destruction and its validation messages are included in the result.
            auto renderer = createVulkanValidationRenderer(window, validation, automated);
            auto &smoke = *renderer;
            const auto fixture = uploadStaticSceneFixture(smoke);
            const auto started = std::chrono::steady_clock::now();
            unsigned step = 0;
            unsigned minimized = 0;
            unsigned restored = 0;
            unsigned retirementRequests = 0;
            bool captureRequested = false;
            for (; !window.shouldClose(); ++step)
            {
                Window::pollEvents();
                if (window.keyPressed(GLFW_KEY_ESCAPE))
                {
                    window.requestClose();
                }
                if (automated)
                {
                    if (std::chrono::steady_clock::now() - started > std::chrono::seconds{30})
                    {
                        throw std::runtime_error("Vulkan automated smoke timed out");
                    }
                    if (step == 20 || step == 100)
                    {
                        glfwSetWindowSize(window.handle(), 800, 600);
                    }
                    if (step == 40 || step == 120)
                    {
                        glfwSetWindowSize(window.handle(), 1100, 620);
                    }
                    if (step == 60 || step == 140)
                    {
                        glfwIconifyWindow(window.handle());
                    }
                    if (step == 70 || step == 150)
                    {
                        glfwRestoreWindow(window.handle());
                    }
                    Window::pollEvents();
                    if (glfwGetWindowAttrib(window.handle(), GLFW_ICONIFIED))
                    {
                        ++minimized;
                    }
                    if ((step == 80 || step == 160) && !glfwGetWindowAttrib(window.handle(), GLFW_ICONIFIED))
                    {
                        ++restored;
                    }
                }
                const auto [width, height] = window.framebufferSize();
                smoke.beginFrame(staticSceneEnvironment(static_cast<float>(width) / static_cast<float>(std::max(height, 1))));
                drawStaticSceneFixture(smoke, fixture);
                const auto before = vulkanRenderStatistics(smoke);
                if (automated && !captureRequested && before.frames >= 10)
                {
                    requestVulkanValidationCapture(smoke, "artifacts/vulkan-stage5/static-vulkan.png");
                    captureRequested = true;
                }
                if (automated && retirementRequests < 2 &&
                    before.frames >= (retirementRequests == 0 ? 35u : 95u))
                {
                    requestVulkanStorageRetirement(smoke);
                    ++retirementRequests;
                }
                const bool drew = drawVulkanValidationFrame(smoke, window);
                if (!drew)
                {
                    glfwWaitEventsTimeout(0.02);
                }
                const auto stats = vulkanRenderStatistics(smoke);
                if (automated && step >= 200 && stats.frames >= 120)
                {
                    (void)finishVulkanValidation(smoke);
                    passed = stats.recreations >= 5 && stats.suspended > 0 && minimized > 0 && restored == 2 && stats.retired == 2;
                    Log::info("Vulkan retired resource buffers: {}", stats.retired);
                    Log::info("Vulkan smoke: {} frames, {} swapchains, {} suspended, {} minimized, {} restores",
                              stats.frames, stats.recreations, stats.suspended, minimized, restored);
                    break;
                }
            }
            if (!automated)
            {
                passed = true;
            }
        }
        catch (const std::exception &e)
        {
            Log::error("Vulkan smoke failed: {}", e.what());
        }
        Log::info("Vulkan smoke result: {}, {} validation errors, {} warnings",
                  passed ? "passed" : "failed", validation.errors.load(), validation.warnings.load());
        return passed && validation.errors == 0;
    }
} // namespace engine
