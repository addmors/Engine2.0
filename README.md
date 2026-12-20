# Candy — Engine 2.0

Движок для Windows x64 / Visual Studio 2022, C++23. Vulkan 1.4 — по умолчанию;
OpenGL 4.6 — через `--renderer=gl`. Dear ImGui docking, EnTT, Jolt Physics и Assimp.

## Сборка и запуск

Нужны VS2022 Desktop C++, CMake 3.28+, Vulkan SDK 1.4 с glslc и validation
layers. Установщик SDK задаёт VULKAN_SDK; откройте новый терминал после установки.
Нужен драйвер Vulkan 1.4 с features/extensions из [RENDERER.md](RENDERER.md).
При несовместимом устройстве выводится явная ошибка. Версии зависимостей
закреплены в cmake/Dependencies.cmake; загрузка — через FetchContent.

CPU-профиль — AVX2: нужны AVX2, FMA, F16C, BMI1/2 и LZCNT. Флаг
`/arch:AVX2` задаётся через общий таргет `candy_cpu` для Debug и Release;
Jolt использует согласованные SIMD-настройки, AVX-512 выключен. Профиль не
привязан к конкретной модели процессора; переключения на SSE при запуске нет.

Запускайте из корня репозитория (активы разрешаются относительно него):

```powershell
cmake --preset debug
cmake --build --preset debug --target candy candy_editor candy_tests blendmap_gen
.\build\debug\bin\Debug\candy.exe
.\build\debug\bin\Debug\candy.exe --renderer=gl
.\build\debug\bin\Debug\candy_tests.exe --selftest
.\build\debug\bin\Debug\candy_tests.exe --selftest --renderer=gl
cmake --preset release
cmake --build --preset release --target candy
.\build\release\bin\Release\candy.exe
```

`candy_tests.exe` без аргументов (или с `--selftest`) проверяет CPU и выбранный backend, exit 0 — успех. Debug Vulkan
включает synchronization validation. `--frames=120` ограничивает обычный запуск
Game. UI/resize и WSI stress описаны в [RENDERER.md](RENDERER.md).

Контракт проекта и сериализации YAML: [PROJECT_FORMAT.md](PROJECT_FORMAT.md).
Проверка проекта без окна/GPU: `candy.exe --check-project --project <файл.yaml>`.
`--selftest-project` проверяет загрузчик, `--selftest-cpu` — проект и CPU-наборы.
`--selftest-assets` проверяет реестр ресурсов, YAML-метаданные и CPU-владение;
обычный `--selftest` также проверяет загрузку/освобождение ресурсов на GPU.
Пример: `examples/minimal/project.candy.yaml`. Демо открывает стартовую сцену
выбранного проекта; без `--project` открывается `demo.candy.yaml`.
Режим редактора: `candy_editor.exe` (также с `--project` и `--renderer=gl`).
Управление, настройки и сценарий приёмки: [EDITOR.md](EDITOR.md).

## Структура и шейдеры

Движок — `engine.dll`; демо — `candy.exe`, редактор — `candy_editor.exe`,
тесты и renderer fixtures — `candy_tests.exe`. Все exe и runtime DLL находятся
рядом в `build/<preset>/bin/<Debug|Release>/`, включая `blendmap_gen.exe`.
Флаги `--selftest-*` относятся к тестовому exe. Отдельный player появится
при реализации его runtime.

- `engine/` — core, platform, ui, assets, animation, scene, physics;
  `renderers/` — общий Renderer и реализации gl/vk.
- `demo/` — демо, игровые компоненты, системы и панели; свой main.cpp и CMakeLists.txt.
- `editor/` — редактор и настройки workspace; свой main.cpp и CMakeLists.txt.
- `tests/` — селфтесты, renderer fixtures и их запуск; свой main.cpp и CMakeLists.txt.
- `engine/include/engine/application/` и `engine/src/application/` — общий запуск,
  параметры командной строки и ApplicationHost внутри DLL; зависимостей от потребителей нет.
- `shaders/vk/` — GLSL → SPIR-V через SDK glslc при сборке; includes
  отслеживаются CMake. Выход: `build/<preset>/engine/shaders/`, путь в binary
  задан через CANDY_VK_SHADERS_DIR.
- `shaders/gl/` — исходники GL, путь CANDY_SHADERS_DIR.
- `assets/` — ресурсы; `tools/` — офлайн-инструменты; `cmake/` — зависимости.

## Мир сцены

Мир — это `engine::Scene` над `entt::registry`. Сущности — обычные id, состояние
разложено по компонентам (`engine/scene/Components.hpp`):

- **иерархия**: `Transform` (локальная) + `WorldTransform` + `Hierarchy`
  (интрузивный список детей), обход — `updateWorldTransforms()`;
- **рендер**: `MeshRenderer` (инстансинг по общему мешу), `SkinnedMeshRenderer`,
  `TerrainRenderer`, `BoundingSphere` (фрустум-куллинг);
- **физика**: `RigidBody` (тело принадлежит `PhysicsWorld`, компонент лишь
  ссылается; удаление сущности освобождает тело через хук `on_destroy`);
- **подсистемы**: `AnimatorC`, `PlayerControllerC`, `RagdollC` — за
  `unique_ptr`, потому что держат обратные ссылки и физические объекты, а хранилища
  EnTT перемещают значения. Наличие `RagdollC` и есть режим рэгдолла —
  переключение это `emplace`/`remove`, побочные эффекты живут в хуках.

Синглтоны сцены (`PhysicsWorld`, `RenderAssets`, `DebugSettings`) лежат в
`registry.ctx()`.

## План развития

[ENGINE_ROADMAP.md](ENGINE_ROADMAP.md) — этапы развития Candy до полноценного
игрового движка: проекты и ресурсы, сцены, редактор, игровые системы и экспорт
самостоятельной Windows-игры. Перенос на Vulkan завершён; устройство
и ограничения рендерера описаны в [RENDERER.md](RENDERER.md).
