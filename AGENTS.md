# AGENTS.md — шпаргалка для ИИ-агентов (Codex читает автоматически при старте)

**Candy (Engine 2.0)** — игровой движок на C++23: OpenGL 4.6 (`--renderer=gl`, референс), Vulkan 1.4 по умолчанию, Dear ImGui (docking), EnTT ECS, Jolt Physics, Assimp. Развитие движка — по `ENGINE_ROADMAP.md`. Сборка — CMake 3.28+ с preset'ами; платформа **только Windows x64 / Visual Studio 2022 (MSVC)**.

## Карта модулей

| Путь | Что там | Таргет |
|---|---|---|
| `engine/` | Ядро (engine.dll). Публичные хедеры — `include/engine/`: `core/` (Log, Time, Input), `platform/` (Window), `ui/` (ImGui-оверлей), `assets/` (реестр/хранилище, Image, Model, Terrain), `geometry/` (Primitives, Aabb), `math/` (Frustum), `animation/` (Animator, IkSolver), `scene/` (Scene, Transform, иерархия, описания и YAML сцен; ECS на EnTT), `physics/` (PhysicsWorld, PlayerController, Ragdoll), `renderers/` (Renderer, Camera, SceneRenderer), `renderers/gl/` и `renderers/vk/`. Реализации — зеркально в `src/`. | `engine` |
| `demo/` | Демо: свой `main.cpp`, Game/DemoSession, игровые `components/`, `systems/`, панели. | `candy` |
| `editor/` | Редактор: свой `main.cpp`, Editor, локальные WorkspaceSettings. | `candy_editor` |
| `tests/` | Свой `main.cpp`, TestRuntime, все CPU/GPU selftest-наборы и renderer fixtures; проверка настроек редактора — EditorSelfTest. | `candy_tests` |
| `tools/` | Офлайн-инструменты (`blendmap_gen` — пересборка `assets/terrain/blendMap.png`). | `blendmap_gen` |
| `shaders/gl/` | GLSL-шейдеры (`*.vert`/`*.frag`) + `inc/*.ubo` (общие UBO). Путь зашит в binary (`CANDY_SHADERS_DIR`). | — |
| `assets/` | Ресурсы: `terrain/`, `effects/`, `water/` — текстуры (в git); `objects/` — бинарные модели 47 МБ (ignored, не читать). | — |
| `cmake/` | `Dependencies.cmake` — ВСЕ версии зависимостей (FetchContent → `build/<preset>/_deps/`); `CompilerWarnings.cmake` — `/W4 /permissive-` (INTERFACE-таргет `candy_warnings`). | — |

Нужен Vulkan SDK 1.4 (VULKAN_SDK, glslc, validation layers) и драйвер Vulkan 1.4 с features/extensions из RENDERER.md. Debug включает synchronization validation. `shaders/vk/` компилируется при сборке в `build/<preset>/engine/shaders/` (CANDY_VK_SHADERS_DIR); includes отслеживает CMake.

Тестового фреймворка (CTest/GTest) нет. Проверка кода — селфтесты в отдельном `candy_tests` (см. ниже). Демо — `candy`, редактор — `candy_editor`; все exe и DLL лежат в `build/<preset>/bin/<Debug|Release>/`.

## Команды (PowerShell, из корня репо)

```powershell
# Конфигурация (один раз на preset; скачивает 8 зависимостей — не запускать без необходимости)
cmake --preset debug              # или release

# Сборка ОДНОГО таргета — предпочтительно:
cmake --build --preset debug --target candy     # или: engine, candy_editor, candy_tests, blendmap_gen
cmake --build --preset debug                    # полная сборка (медленнее)

# Запуск — из корня репо (активы лежат относительно корня):
.\build\debug\bin\Debug\candy.exe

# Селфтесты (= тесты): headless-наборы (assets, animation, IK, foot IK, physics,
# player, scene graph, avatar ECS, ragdoll) + выбранный рендерер (по умолчанию Vulkan). Exit code 1 = падение.
.\build\debug\bin\Debug\candy_tests.exe --selftest
.\build\debug\bin\Debug\candy_tests.exe --selftest --renderer=gl
```

- Правки в `engine/` → пересобрать `--target engine` (или сразу `candy` — подхватит).
- Новый `.cpp` добавляется явным списком в `CMakeLists.txt` соответствующего модуля (GLOB нет); после правки списка нужна переконфигурация.

## План развития движка — рабочий процесс

Единственный источник правды о развитии до полноценного движка — `ENGINE_ROADMAP.md` (в корне репо). Любая работа по плану начинается с чтения этого файла: статус в шапке, зависимости и статусы пунктов.
раздел «Журнал» в файле `CHANGELOG.md` в него только дописывать что сделалось по итогу работы над пунктами(ориентироваться по прошлым записям в журнале)

- **«Поехали дальше по плану» / «продолжай по плану» / «следующий пункт»**: найти в плане первый пункт со статусом «не начат» (или частично выполненный), убедиться, что его зависимости завершены, и выполнить **только этот пункт**.
- **«Выполни пункт N»**: выполняется только указанный этап и его проверки. Следующий этап — только по отдельной команде. Предыдущие этапы автоматически не выполняются и не «доделываются».
- Нумерация и порядок пунктов не меняются без явного изменения плана. Vulkan остаётся основным backend, GL сохраняется; изменения общего рендера проверять на обоих backend.
- Внутри пункта следовать его чек-листу и критерию «Готово». Субагенты допустимы в рамках одобренного этапа; общий контракт и интеграция — ответственность основного агента.
- **Не создавать коммиты**, не трогать чужие изменения, соблюдать «Жёсткие ограничения» и `.codexignore`.
- **После этапа** — обязательно:
    - обновить строку `Статус:` пункта и итоговую строку в шапке плана;
    - дописать запись в «Журнал» плана по формату: пункт/дата; статус; изменения; проверки/результаты; артефакты; ограничения. Если критерии «Готово» не выполнены — указать частичный статус и что осталось;
    - артефакты (кадры и т.п.) хранить вне запрещённых каталогов, бинарники в git автоматически не добавлять.
- Если все пункты завершены — сообщить об этом и не продолжать работу за пределами плана без явной команды.

## Работа через субагентов

- Делегировать субагентам только сложные многофайловые подзадачи, которые можно выполнять независимо. Простые и локальные правки, небольшие проверки и документацию основной агент выполняет сам; не дробить каждую задачу между субагентами.
- Основной агент отвечает за общий контракт, интеграцию и итоговые проверки. Не запускать одновременно конфликтующие правки одних файлов или сборки одного preset.
- Делегирование не расширяет одобренный объём: выполнять только текущий пункт плана.
- Для Vulkan использовать vk-bootstrap и Vulkan-Hpp; GPU-память выделять через VMA. Не писать ручной boilerplate на Vulkan C API; C-типы допустимы на границах GLFW/vk-bootstrap/VMA.

## Жёсткие ограничения

- **НЕ читать и НЕ искать (grep/rg) в:** `build/` (1.9 ГБ: объектники + `_deps/` с исходниками glfw, Jolt, assimp, imgui...), `third_party/` (автосгенерированный `glew.h` 1.3 МБ + prebuilt `glew32s.lib`), `assets/objects/` (бинарные модели). Полный список — `.codexignore`.
- **НЕ редактировать** ничего внутри `build/`, `third_party/` — правки в `_deps/` молча исчезнут при переконфигурации.
- **НЕ запускать** полную пересборку / `--clean-first` / `cmake --fresh` / удаление `build/` без прямой необходимости — пересборка с нуля занимает десятки минут.
- Версии зависимостей менять **только** в `cmake/Dependencies.cmake` (pinned-теги); не скачивать библиотеки вручную и не добавлять в `third_party/`.
- Не предлагать Linux-специфичные пути/сборки — проект Windows-only.

## Границы ресурсов и сцены

Контракт модулей и владения — `ARCHITECTURE.md`. Scene хранит экземпляры и ссылки на ресурсы; общие данные и GPU-представления принадлежат AssetStore. Генераторы mesh находятся в `geometry/Primitives.hpp`, данные terrain — в `assets/`, компоненты подсистем — в их собственных `Components.hpp`. Не возвращать геометрию, frustum или renderer-компоненты в `scene/`.

## Конвенции кода

- C++23, но только стабильно поддерживаемые MSVC фичи; EnTT — API ветки 3.x (не v4).
- Новый код компилируется без новых ворнингов (`/W4 /permissive-`, без `/WX`).
- Форматирование: 4 пробела, LF, UTF-8 (`.editorconfig`). Комментарии в коде — на английском (как в существующем коде).
