cmake_minimum_required(VERSION 3.28)

project(Candy
    VERSION 0.1.0
    DESCRIPTION "Engine 2.0 'Candy': OpenGL 4.6 reference renderer + Vulkan 1.4, C++23, Dear ImGui"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# CPU requirements belong to our targets, independently of dependency defaults.
add_library(candy_cpu INTERFACE)
if(MSVC AND CMAKE_GENERATOR_PLATFORM STREQUAL "x64")
    target_compile_options(candy_cpu INTERFACE /arch:AVX2)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerWarnings)
# All consumers and DLL dependencies use the same dynamic MSVC runtime.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
# Keep executables and their runtime DLLs together, including offline tools.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
include(Dependencies)

add_subdirectory(engine)
include(Applications)
add_subdirectory(demo)
add_subdirectory(editor)
add_subdirectory(tests)
add_subdirectory(tools)

# candy as the startup project when opening the generated solution in Visual Studio.
set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT candy)
