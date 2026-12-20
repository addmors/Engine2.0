# The candy executable: the 2017 scene resurrected, one milestone at a time.

add_executable(candy
    src/main.cpp
    src/Application.cpp
    src/LaunchOptions.cpp
    src/ApplicationRuntime.cpp
    src/Editor.cpp
    src/RendererScene.cpp
    src/ProjectSelfTest.cpp
    src/AssetSelfTest.cpp
    src/DescriptionSelfTest.cpp
    src/SceneSelfTest.cpp
    src/TerrainSelfTest.cpp
    src/ArmReach.cpp
    src/FootGrounding.cpp
    src/Game.cpp
    src/DemoInput.cpp
    src/DemoBootstrap.cpp
    src/DemoUpdate.cpp
    src/DemoRender.cpp
    src/DemoUi.cpp
    src/SelfTest.cpp
    src/UiPanels.cpp
    src/systems/AvatarSystem.cpp
    src/systems/PropSystem.cpp
)

target_include_directories(candy PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_link_libraries(candy PRIVATE
    engine
    candy_warnings
)

# Assets (resources/, assets/) are referenced relative to the repository root.
set_target_properties(candy PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)

# Baked-in path to the asset folder for selftests and tooling.
target_compile_definitions(candy PRIVATE
    CANDY_ASSETS_DIR="${CMAKE_SOURCE_DIR}/assets"
)
