# Gameplay adapters belong to the demo and are also exercised by tests.
add_library(candy_demo_support STATIC
    src/ArmReach.cpp
    src/UiPanels.cpp
    src/systems/AvatarSystem.cpp
    src/systems/PropSystem.cpp
)
target_include_directories(candy_demo_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(candy_demo_support PUBLIC engine candy_warnings)

add_executable(candy
    src/main.cpp
    src/Game.cpp
    src/DemoInput.cpp
    src/DemoBootstrap.cpp
    src/DemoUpdate.cpp
    src/DemoRender.cpp
    src/DemoUi.cpp
)
target_link_libraries(candy PRIVATE candy_demo_support)
candy_configure_application(candy)
