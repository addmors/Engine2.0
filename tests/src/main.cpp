#include "TestRuntime.hpp"
#include <engine/application/Application.hpp>

int main(int argc, char* argv[])
{
    return engine::application::run(argc, argv, engine::application::ApplicationKind::Tests,
        {}, selftest::runApplication, selftest::runCommand);
}
