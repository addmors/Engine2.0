# Engine static library: core (log/time), platform (window/input), ui (ImGui overlay).
# Shared Renderer interface with Vulkan and OpenGL implementations.

add_library(engine STATIC
    src/project/ProjectContext.cpp
    src/core/Log.cpp
    src/core/Input.cpp
    src/platform/Window.cpp
    src/ui/Ui.cpp
    src/assets/Image.cpp
    src/assets/Model.cpp
    src/assets/Animator.cpp
    src/animation/IkSolver.cpp
    src/scene/Terrain.cpp
    src/scene/TerrainMesh.cpp
    src/scene/Primitives.cpp
    src/scene/Scene.cpp
    src/scene/TransformSystem.cpp
    src/physics/PhysicsWorld.cpp
    src/physics/PlayerController.cpp
    src/physics/Ragdoll.cpp
    src/renderers/gl/GlShader.cpp
    src/renderers/gl/GlTexture.cpp
    src/renderers/gl/GlMesh.cpp
    src/renderers/gl/GlRenderer.cpp
    src/renderers/gl/GlFrameDump.cpp
    src/renderers/vk/VulkanResources.cpp
    src/renderers/vk/VulkanSmoke.cpp
)

target_include_directories(engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_compile_definitions(engine PUBLIC
    GLFW_INCLUDE_NONE   # include glfw3.h without any GL headers
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

target_link_libraries(engine PUBLIC
    imgui
    glfw
    spdlog::spdlog
    glm::glm
    stb
    EnTT::EnTT
)

# assimp headers are not exposed in engine's public interface -> PRIVATE.
target_link_libraries(engine PRIVATE assimp::assimp yaml-cpp::yaml-cpp)

# bullet 3.25's old-style CMake doesn't export include dirs through its targets.
target_include_directories(engine PUBLIC ${bullet3_SOURCE_DIR}/src)
target_link_libraries(engine PUBLIC
    BulletDynamics
    BulletCollision
    LinearMath
)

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
foreach(shader static.vert static.frag sky.vert sky.frag overlay.vert overlay.frag shadow.vert)
    set(shader_source "${CMAKE_SOURCE_DIR}/shaders/vk/${shader}")
    set(shader_output "${CMAKE_CURRENT_BINARY_DIR}/shaders/${shader}.spv")
    add_custom_command(OUTPUT "${shader_output}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/shaders"
        COMMAND Vulkan::glslc --target-env=vulkan1.4 -I "${CMAKE_SOURCE_DIR}/shaders/vk"
            "${shader_source}" -o "${shader_output}"
        DEPENDS "${CMAKE_SOURCE_DIR}/shaders/vk/inc/pbr.glsl" "${shader_source}" "${CMAKE_SOURCE_DIR}/shaders/vk/inc/static.glsl"
        VERBATIM)
    list(APPEND candy_vk_shader_outputs "${shader_output}")
endforeach()
add_custom_target(candy_vk_shaders DEPENDS ${candy_vk_shader_outputs})
add_dependencies(engine candy_vk_shaders)
target_compile_definitions(engine PRIVATE
    CANDY_VK_SHADERS_DIR="${CMAKE_CURRENT_BINARY_DIR}/shaders")

# Baked-in path so the renderer can find its shader sources.
target_compile_definitions(engine PRIVATE
    CANDY_SHADERS_DIR="${CMAKE_SOURCE_DIR}/shaders/gl"
)

target_link_libraries(engine PUBLIC candy_warnings)
