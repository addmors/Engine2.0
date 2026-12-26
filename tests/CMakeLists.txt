# Selftests and renderer fixtures have their own executable and entry point.
add_executable(candy_tests
    src/main.cpp
    src/VulkanSmoke.cpp
    src/TestRuntime.cpp
    src/EditorSelfTest.cpp
    src/ContactSelfTest.cpp
    src/RuntimeSelfTest.cpp
    src/ModelImportSelfTest.cpp
    src/RendererScene.cpp
    src/PickingSelfTest.cpp
    src/RhiSelfTest.cpp
    src/RhiRequestSelfTest.cpp
    src/ProjectSelfTest.cpp
    src/AssetSelfTest.cpp
    src/DescriptionSelfTest.cpp
    src/SceneSelfTest.cpp
    src/TerrainSelfTest.cpp
    src/SelfTest.cpp
)
target_link_libraries(candy_tests PRIVATE candy_demo_support candy_editor_settings)
candy_configure_application(candy_tests)
