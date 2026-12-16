# AGENTS.md — шпаргалка для ИИ-агентов (Codex читает автоматически при старте)

**Candy (Engine 2.0)** — игровой движок на C++23: OpenGL 4.6 (референс-рендерер), Vulkan 1.4 (в плане), Dear ImGui (docking), EnTT ECS, Bullet Physics, Assimp. Сборка — CMake 3.28+ с preset'ами; платформа **только Windows x64 / Visual Studio 2022 (MSVC)**.

## Карта модулей

| Путь | Что там | Таргет |
|---|---|---|
| `engine/` | Ядро (static lib). Публичные хедеры — `include/engine/`: `core/` (Log, Time, Input), `platform/` (Window), `ui/` (ImGui-оверлей), `assets/` (Image, Model, Animator), `animation/` (IkSolver), `scene/` (Scene, Components, Terrain, Primitives, Frustum; ECS на EnTT), `physics/` (PhysicsWorld, PlayerController, Ragdoll), `renderers/gl/` (GlRenderer, GlShader, GlTexture, GlMesh). Реализации — зеркально в `src/`. | `engine` |
| `app/` | Exe `candy` — сцена: `Game.cpp`, `SelfTest.cpp` (селфтесты), `components/`, `systems/`. | `candy` |
| `tools/` | Офлайн-инструменты (`blendmap_gen` — пересборка `assets/terrain/blendMap.png`). | `blendmap_gen` |
| `shaders/gl/` | GLSL-шейдеры (`*.vert`/`*.frag`) + `inc/*.ubo` (общие UBO). Путь зашит в binary (`CANDY_SHADERS_DIR`). | — |
| `assets/` | Ресурсы: `terrain/`, `effects/`, `water/` — текстуры (в git); `objects/` — бинарные модели 47 МБ (ignored, не читать). | — |
| `cmake/` | `Dependencies.cmake` — ВСЕ версии зависимостей (FetchContent → `build/<preset>/_deps/`); `CompilerWarnings.cmake` — `/W4 /permissive-` (INTERFACE-таргет `candy_warnings`). | — |

Тестового фреймворка (CTest/GTest) нет. Проверка кода — селфтесты внутри `candy` (см. ниже).

## Команды (PowerShell, из корня репо)

```powershell
# Конфигурация (один раз на preset; скачивает 8 зависимостей — не запускать без необходимости)
cmake --preset debug              # или release

# Сборка ОДНОГО таргета — предпочтительно:
cmake --build --preset debug --target candy     # или: engine, blendmap_gen
cmake --build --preset debug                    # полная сборка (медленнее)

# Запуск — из корня репо (активы лежат относительно корня):
.\build\debug\app\Debug\candy.exe

# Селфтесты (= тесты): headless-наборы (assets, animation, IK, foot IK, physics,
# player, scene graph, avatar ECS, ragdoll) + GL-рендер. Exit code 1 = падение.
.\build\debug\app\Debug\candy.exe --selftest
```

- Правки в `engine/` → пересобрать `--target engine` (или сразу `candy` — подхватит).
- Новый `.cpp` добавляется явным списком в `CMakeLists.txt` соответствующего модуля (GLOB нет); после правки списка нужна переконфигурация.

## Жёсткие ограничения

- **НЕ читать и НЕ искать (grep/rg) в:** `build/` (1.9 ГБ: объектники + `_deps/` с исходниками glfw, bullet3, assimp, imgui...), `third_party/` (автосгенерированный `glew.h` 1.3 МБ + prebuilt `glew32s.lib`), `assets/objects/` (бинарные модели). Полный список — `.codexignore`.
- **НЕ редактировать** ничего внутри `build/`, `third_party/` — правки в `_deps/` молча исчезнут при переконфигурации.
- **НЕ запускать** полную пересборку / `--clean-first` / `cmake --fresh` / удаление `build/` без прямой необходимости — пересборка с нуля занимает десятки минут.
- Версии зависимостей менять **только** в `cmake/Dependencies.cmake` (pinned-теги); не скачивать библиотеки вручную и не добавлять в `third_party/`.
- Не предлагать Linux-специфичные пути/сборки — проект Windows-only.

## Конвенции кода

- C++23, но только стабильно поддерживаемые MSVC фичи; EnTT — API ветки 3.x (не v4).
- Новый код компилируется без новых ворнингов (`/W4 /permissive-`, без `/WX`).
- Форматирование: 4 пробела, LF, UTF-8 (`.editorconfig`). Комментарии в коде — на английском (как в существующем коде).
