# Engine shared library: core (log/time), platform (window/input), ui (ImGui overlay).
# Shared Renderer interface with Vulkan and OpenGL implementations.

add_library(engine SHARED
    src/application/Application.cpp
    src/application/LaunchOptions.cpp
    src/application/ApplicationHost.cpp
    src/animation/FootGrounding.cpp
    src/project/ProjectContext.cpp
    src/core/Log.cpp
    src/core/Input.cpp
    src/platform/Window.cpp
    src/ui/Ui.cpp
    src/ui/GlUiBackend.cpp
    src/ui/VulkanUiBackend.cpp
    src/ui/UiTexture.cpp
    src/assets/Image.cpp
    src/assets/AssetRegistry.cpp
    src/assets/AssetStore.cpp
    src/assets/Model.cpp
    src/assets/ModelBinary.cpp
    src/assets/ModelImport.cpp
    src/assets/AssimpImport.cpp
    src/animation/Animator.cpp
    src/animation/IkSolver.cpp
    src/assets/Terrain.cpp
    src/assets/TerrainAsset.cpp
    src/geometry/Primitives.cpp
    src/scene/SceneDocument.cpp
    src/scene/RuntimeWorld.cpp
    src/scene/Descriptions.cpp
    src/scene/SceneUpdates.cpp
    src/scene/Scene.cpp
    src/scene/TransformSystem.cpp
    src/physics/PhysicsWorld.cpp
    src/physics/PlayerController.cpp
    src/physics/Ragdoll.cpp
    src/renderers/SceneRenderer.cpp
    src/renderers/clients/SceneRenderClient.cpp
    src/renderers/clients/ScenePasses.cpp
    src/renderers/clients/ScenePresets.cpp
    src/renderers/clients/ScenePipelines.cpp
    src/renderers/clients/SelectionPasses.cpp
    src/renderers/rhi/CommandList.cpp
    src/renderers/rhi/Device.cpp
    src/renderers/rhi/RenderGraph.cpp
    src/renderers/rhi/GlDevice.cpp
    src/renderers/rhi/VulkanRhi.cpp
    src/renderers/gl/GlShader.cpp
    src/renderers/vk/VulkanResources.cpp
    src/renderers/vk/VulkanRender.cpp
    src/renderers/vk/VulkanDevice.cpp
    src/renderers/vk/VulkanUiRenderer.cpp
    src/renderers/vk/VulkanSwapchain.cpp
)

target_include_directories(engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_compile_definitions(engine PUBLIC
    GLFW_INCLUDE_NONE   # include glfw3.h without any GL headers
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

target_link_libraries(engine PUBLIC
    candy_cpu
    imgui
    glfw
    spdlog::spdlog
    glm::glm
    stb
    EnTT::EnTT
)

# assimp headers are not exposed in engine's public interface -> PRIVATE.
target_link_libraries(engine PRIVATE assimp::assimp yaml-cpp::yaml-cpp)

target_link_libraries(engine PUBLIC Jolt)

# --- GLEW (temporary vendored static lib from Engine1.0) --------------------------
# TODO: replace with glad2 (FetchContent) once the GitHub credential manager
# stops popping auth dialogs on this machine.
add_library(glew INTERFACE)
target_include_directories(glew INTERFACE ${CMAKE_SOURCE_DIR}/third_party/glew/include)
target_link_libraries(glew INTERFACE
    ${CMAKE_SOURCE_DIR}/third_party/glew/lib/glew32s.lib
    opengl32
)
target_compile_definitions(glew INTERFACE GLEW_STATIC)

# GL usage stays inside engine .cpp files -> PRIVATE.
target_link_libraries(engine PRIVATE glew)
target_link_libraries(engine PRIVATE Vulkan::Vulkan vk-bootstrap::vk-bootstrap
    GPUOpen::VulkanMemoryAllocator)

set(candy_vk_shader_outputs)
foreach(shader editor_composite.vert editor.vert editor_pick.frag editor_outline.frag
        static.vert static.frag terrain.vert terrain.frag skinned.vert skinned.frag skinning.comp
        sky.vert sky.frag overlay.vert overlay.frag shadow.vert skinned_shadow.vert
        test_raster.vert test_raster.frag)
    set(shader_source "${CMAKE_SOURCE_DIR}/shaders/common/${shader}")
    set(shader_output "${CMAKE_CURRENT_BINARY_DIR}/shaders/${shader}.spv")
    add_custom_command(OUTPUT "${shader_output}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/shaders"
        COMMAND Vulkan::glslc --target-env=vulkan1.4 -I "${CMAKE_SOURCE_DIR}/shaders/common"
            "${shader_source}" -o "${shader_output}"
        DEPENDS "${shader_source}"
            "${CMAKE_SOURCE_DIR}/shaders/common/inc/api.glsl"
            "${CMAKE_SOURCE_DIR}/shaders/common/inc/static.glsl"
            "${CMAKE_SOURCE_DIR}/shaders/common/inc/pbr.glsl"
            "${CMAKE_SOURCE_DIR}/shaders/common/inc/surface_lighting.glsl"
            "${CMAKE_SOURCE_DIR}/shaders/common/inc/skinning.glsl"
        VERBATIM)
    list(APPEND candy_vk_shader_outputs "${shader_output}")
endforeach()
add_custom_target(candy_vk_shaders DEPENDS ${candy_vk_shader_outputs})
add_dependencies(engine candy_vk_shaders)
target_compile_definitions(engine PRIVATE
    CANDY_VK_SHADERS_DIR="${CMAKE_CURRENT_BINARY_DIR}/shaders")
target_compile_definitions(engine PRIVATE CANDY_COMMON_SHADERS_DIR="${CMAKE_SOURCE_DIR}/shaders/common")

target_link_libraries(engine PUBLIC candy_warnings)

# Export the existing C++ API; consumers must use the same MSVC/CRT/configuration.
set_target_properties(engine PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON DEBUG_POSTFIX "")
