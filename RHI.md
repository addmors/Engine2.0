# Renderer, RHI и клиентские проходы

`engine::Renderer` — публичное имя `rhi::Device`. Он создаёт GPU-ресурсы и pipeline
по переданным описаниям, предоставляет командный список кадра и отправляет работу.
В его контракте нет terrain, теней, selection, материалов сцены или обязательного
набора проходов. Создание renderer не создаёт pipeline для этих возможностей.

```text
Клиент: свои описания / необязательные ScenePresets
                       |
             PipelineDesc + RenderGraph
                       |
          Renderer / rhi::Device + CommandList
                       |
                 Vulkan или OpenGL
```

Пресет — обычная функция на стороне клиента, возвращающая `PipelineDesc`.
Renderer не получает имя пресета и не выбирает реализацию по типу эффекта.
Шейдеры, форматы attachments, vertex layout, depth/blend/raster state и bindings
поступают как данные. Клиент может изменить описание или полностью составить своё.

## Как SceneRenderClient выбирает pipeline

При подаче объектов клиент объединяет соседние пакеты одного прохода в `RenderList`.
Каждый список хранит диапазон в общем массиве пакетов. Тени попадают в отдельный
проход перед цветом. Порядок остальных списков сохраняется, включая наложения
с прозрачностью. Цвет и глубина очищаются только в первом цветовом проходе.

В `ScenePipelines.cpp` каждый встроенный набор шейдеров задаёт ожидаемый формат
исходной геометрии и пресеты для поддерживаемых проходов. Например, один набор
terrain обслуживает основной проход, тени, каркас и picking. Параметры PBR
и карты материала передаются с пакетом и не создают новых вариантов pipeline.

Кеш принадлежит клиенту и создаёт графические pipeline по первому запросу.
Ключ включает проход, адрес статического набора шейдеров и формат цели.
Форматы теней и picking фиксированы. Возможности устройства постоянны,
а пресет определяет остальные состояния. Если состояние станет настраиваемым
для отдельных объектов, его нужно учесть в ключе.

## Минимальный запрос

Окно должно иметь соответствующий графический API. Клиент сам определяет время
жизни своих pipeline и ресурсов:

```cpp
auto renderer = engine::createRenderer(engine::rhi::Api::Vulkan, window);
renderer->initialize();

engine::rhi::PipelineDesc description;
description.m_vertexShader = "my_effect.vert";
description.m_fragmentShader = "my_effect.frag";
// Set layouts, attachment formats and GPU state required by these shaders.
auto pipeline = renderer->createPipeline(description);
```

Либо клиент использует готовое описание:

```cpp
auto description = engine::presets::shadows();
auto pipeline = renderer->createPipeline(description);
```

Для renderer эти два вызова одинаковы. `ScenePresets.hpp` не включён в контракт
renderer или backend. Свои shader-файлы добавляются в явный список компиляции
`engine/CMakeLists.txt`: Vulkan читает SPIR-V, GL — общий исходный GLSL.

Клиент создаёт target и данные draw-команды, затем добавляет проход:

```cpp
const auto frame = renderer->beginFrame();
if (frame.m_commands) {
    engine::rhi::RenderGraph graph;
    graph.import(*color, engine::rhi::Access::Undefined);
    graph.import(*depth, engine::rhi::Access::Undefined);
    graph.add({"My effect", target.get(),
        {{color.get(), engine::rhi::Access::ColorAttachment},
         {depth.get(), engine::rhi::Access::DepthAttachment}},
        {{pipeline.get(), geometry.get(), &bindings, constants, drawParameters}}});
    graph.execute(*frame.m_commands);
    renderer->endFrame();
    renderer->present(window);
}
```

Пример реального клиента без сценовых пресетов и native API:
[RhiRequestSelfTest.cpp](tests/src/RhiRequestSelfTest.cpp). Он динамически создаёт
два pipeline, рисует два прохода с разными параметрами, загружает результат первого
прохода во втором и проверяет пиксели после blending через обычный readback.

## Границы реализации

| Часть | Ответственность |
|---|---|
| `Renderer.hpp`, `rhi/Device.hpp` | Общий ресурсный и кадровый API |
| `rhi/CommandList.hpp` | Attachments, переходы доступа, bindings, constants, draw |
| `rhi/RenderGraph.hpp` | Описания проходов, порядок и переходы доступа |
| `src/renderers/rhi/GlDevice.cpp` | Выполнение общих запросов через OpenGL |
| `src/renderers/rhi/VulkanRhi.cpp` | Выполнение общих запросов через Vulkan-Hpp/VMA |
| `renderers/clients/ScenePresets.hpp` | Необязательные клиентские описания pipeline |
| `SceneRenderer`, `src/renderers/clients/` | Клиент для существующих Scene/AssetStore, демо и редактора |
| `src/ui/` | ImGui и native texture interoperability |

`ApplicationHost::renderer()` возвращает общий renderer.
`ApplicationHost::sceneRenderer()` — существующий сценовый клиент. Этот клиент
сохраняет удобные `draw(TerrainDraw)`, `beginShadowPass`, picking и highlight;
он составляет из них обычные запросы RHI. Эти методы не являются возможностями
или виртуальными методами самого renderer.

Сценовый клиент создаёт pipeline только при первом соответствующем запросе.
Без запроса теней не выделяются его карты 4096×4096 и не создаётся shadow pipeline.
У встроенного surface shader остаётся обязательный depth descriptor: клиент
использует для него один общий depth 1×1, который очищается один раз.
Пустой picking очищает ID target без создания picking/highlight pipeline.

## Простой render graph

Граф хранит данные проходов и выполняет их в порядке добавления. Чтения и записи
задаются прямыми ссылками на ресурсы; callbacks и передаваемых потребителю функций
поиска нет. Повторный импорт отклоняется в `import`, пустой target — в `add`.
Исполнение — один обход проходов и их ресурсов: получить предыдущее состояние,
поставить необходимый переход и выполнить команды. Отдельного проверочного
обхода, временных sets и повторного поиска attachments нет.

Клиент отвечает за правильность attachments, доступов и инициализацию читаемых
данных. Необъявленный ресурс останавливает выполнение на месте обращения;
предыдущие проходы уже могли выполнить или записать GPU-команды.

Для каждого ресурса отслеживается предыдущее использование. Vulkan получает
image barriers и переходы layouts; GL использует упорядочивание raster-команд.
Повторная запись требует зависимости даже без изменения layout; последовательные
sampled-чтения не создают лишний barrier. Ресурсы, только читаемые шейдерами и
загруженные вне графа, уже находятся в sampled-состоянии; изменяемые ресурсы
проходов клиент объявляет явно. Граф не анализирует шейдеры и не выводит их
зависимости из descriptor sets.

Сейчас это raster graph одной graphics queue. Автоматического переупорядочивания,
async compute, transient aliasing и скрытого удаления проходов нет. Он выполняет
именно запросы клиента. Проходы не зависят от наследования для каждой возможности.

Vulkan RHI поддерживает compute dispatch в графической очереди вне растрового
прохода. Клиент сцены запускает скиннинг перед выполнением графа, записывает
барьер между compute и чтением вершин и передаёт результат в качестве
вершинного буфера для индексированной отрисовки.

## Владение и соглашения

- Renderer живёт дольше всех созданных им ресурсов. GPU-объекты возвращаются
  через `unique_ptr`; они не переносятся между устройствами.
- Граф владеет описаниями проходов, но заимствует GPU-объекты, bindings и spans
  constants до `execute`. RHI потребляет CPU-данные до возврата из команды.
- `beginFrame` ожидает fence повторно используемого slot 0/1. Клиент обновляет
  frame-local buffers только после этого. Перед уничтожением ресурсов нужен
  завершённый последний frame либо `waitIdle`.
- `endFrame` отправляет работу; `present` отделён для синхронного readback.
  Пиксели возвращаются строками сверху вниз. Readback синхронный.
- Constants ограничены 128 байтами; Vulkan использует push constants, GL — UBO
  binding 4. Соответствующий ABI задаёт `shaders/common/inc/api.glsl`.
- Shader filenames и описание bindings задаёт клиент. Backend сопоставляет их
  GPU API, не содержит имён shader-файлов эффектов или preset ID.

## Проверки

```powershell
cmake --build --preset debug --target candy candy_editor candy_tests
.\build\debug\bin\Debug\candy_tests.exe --selftest-rhi
.\build\debug\bin\Debug\candy_tests.exe --selftest-rhi-gpu --renderer=vulkan
.\build\debug\bin\Debug\candy_tests.exe --selftest-rhi-gpu --renderer=gl
.\build\debug\bin\Debug\candy_tests.exe --selftest --renderer=vulkan
.\build\debug\bin\Debug\candy_tests.exe --selftest --renderer=gl
```

CPU-набор проверяет немедленный отказ повторного импорта, остановку исполнения
на необъявленном ресурсе, RAW/WAW-зависимости,
параметры draw и работу сценового клиента через backend без GL/Vulkan.
Отдельно проверяется отсутствие pipeline при инициализации клиента и отсутствие
не запрошенных им pipeline после отрисовки. Полные GPU-наборы включают
независимый клиент произвольных pipeline, picking/highlight и прежние проверки.

## Источники решений

В Unreal взято разделение низкоуровневого RHI и построения проходов выше него;
зависимости ресурсов описывает отдельный граф. Здесь реализован только небольшой
ordered raster graph, а не весь RDG.
[Epic: Render Dependency Graph](https://dev.epicgames.com/documentation/en-us/unreal-engine/render-dependency-graph-in-unreal-engine).

Разделение данных объекта и конкретных GPU-команд соответствует идее подготовки
draw-команд перед отправкой в RHI; системы proxy/cache Unreal не копируются.
[Epic: Mesh Drawing Pipeline](https://dev.epicgames.com/documentation/en-us/unreal-engine/mesh-drawing-pipeline-in-unreal-engine).

В Godot ориентиром служит разделение RenderingDevice и клиентов, реализующих
рендеринг. У Godot OpenGL Compatibility отдельный; Candy сохраняет обе реализации
одного общего raster API и общий набор шейдеров.
[Godot: Internal rendering architecture](https://docs.godotengine.org/en/stable/engine_details/architecture/internal_rendering_architecture.html).
