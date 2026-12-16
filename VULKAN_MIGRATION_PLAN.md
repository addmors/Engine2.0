# План перехода Candy на Vulkan

Статус: пункты 1 и 2 завершены. Пункт 3 не начат.

## Правила
- «Выполни пункт N» разрешает только этот этап и проверки. Следующий этап требует отдельной команды.
- Проверять зависимости. Не выполнять предыдущие этапы автоматически.
- Не создавать коммиты, не трогать чужие изменения. Соблюдать AGENTS.md и .codexignore.
- Субагенты разрешены внутри одобренного этапа; общий контракт и интеграция — ответственность основного агента.
- После этапа записать изменения, проверки, артефакты и ограничения в журнал. При невыполненных критериях указать частичный статус.
- Нумерацию сохранять. GL остаётся эталоном до пункта 9.

## Архитектура
Windows x64 / VS2022 / C++23. Vulkan 1.4, проверка features, dynamic rendering, Synchronization2, два кадра в полёте, обычные descriptor sets. VMA с pinned-версией в cmake/Dependencies.cmake, Vulkan SDK через CMake.
CPU-ресурсы, ECS, физика и анимация независимы от API. Небольшой общий интерфейс вместо преждевременного универсального RHI.
Render graph, bindless, async compute, GPU culling и многопоточная запись команд вне переноса.

## 1. Зафиксировать исходное состояние и регрессионные сцены
Статус: завершён. Зависимости: нет.
- Проверить запуск, SelfTest и сохранение кадров.
- Собрать только candy debug и запустить --selftest.
- Зафиксировать terrain, статику, instancing, skinned avatar, тени, ragdoll, overlays и wireframe.
- Зафиксировать camera/time/physics/seed для воспроизводимости; добавить минимальные средства при необходимости.
- Записать framebuffer, освещение, цветовое пространство; сохранить кадры вне запрещённых каталогов, без автоматического добавления бинарных файлов в git.
- Отдельно записать исходные дефекты. По возможности измерить Release без новой инфраструктуры; GPU-тайминги не подменять FPS с vsync.
Область: SelfTest, запуск, минимальные средства воспроизведения и документация.
Готово: проверки записаны, сцены воспроизводимы, исходные блокеры обозначены.

## 2. Отделить игровой код от OpenGL
Статус: завершён. Зависимости: 1.
- Общие Renderer/RenderBackend, Environment, MeshHandle/TextureHandle с invalid=0.
- Цикл: begin frame -> shadow -> main -> overlays -> UI -> submit/present.
- Draw-данные включают модель, материал, инстансы, палитру костей; определить время жизни.
- Убрать GL-заголовки из игрового кода, адаптировать GL и SelfTest; сбор видимости и батчей общий.
- Общие точки интеграции UI и screenshot. Выбор backend; до реализации Vulkan явная ошибка без скрытого fallback.
Готово: candy debug и селфтесты проходят, GL соответствует эталону.

## 3. Поднять Vulkan: окно, устройство, первый кадр
Статус: не начат. Зависимости: 2.
- Vulkan SDK/CMake, pinned-зависимости без посторонних обновлений.
- Window с GLFW_NO_API; GL context/swapBuffers только для GL.
- Instance, debug messenger, surface, device, queues; проверка версии/features/форматов/present.
- Swapchain, views, commands, synchronization, треугольник и сборка SPIR-V.
- Resize, OUT_OF_DATE/SUBOPTIMAL, нулевой framebuffer, minimize/restore, частичная инициализация.
- Различать frame/image indices; present wait semaphores по изображениям.
- Debug validation/debug names. Пока отдельный smoke test вместо неподдерживаемой полной сцены.
Готово: треугольник, resize и выход без validation errors; GL работает.

## 4. GPU-ресурсы и время жизни
Статус: не начат. Зависимости: 3.
- VMA, buffers/images/views/samplers, staging; uploadMesh и sRGB/linear textures с mipmaps.
- Vertex layout через offsetof/sizeof, integer bone IDs.
- Frame contexts, отдельные изменяемые данные кадров, UBO/SSBO alignment, descriptors.
- Отложенное уничтожение после GPU, порядок shutdown.
- Depth, barriers/layouts, безопасность attachments между кадрами.
- Текстурированный меш; без deviceWaitIdle каждый кадр.
Готово: два кадра в полёте и resize без ошибок validation/времени жизни.

## 5. Статические меши, instancing, terrain
Статус: не начат. Зависимости: 4.
- shaders/vk и SPIR-V CMake с include dependencies; сохранить shaders/gl.
- Descriptor/CPU/GLSL layouts, освещённые меши, instancing, terrain с пятью текстурами.
- Согласовать depth/Y/winding, явные backend-проекции без ломающих GL глобальных настроек.
- Согласовать camera/frustum, clipping; сохранить общие батчи/материалы.
Готово: геометрия, материалы, depth и culling соответствуют эталону; GL без регрессий.

## 6. Skinned meshes и анимация
Статус: не начат. Зависимости: 5.
- Skinned pipeline и три карты материала; палитра на объект/draw с корректным временем жизни.
- Проверки bone IDs, лимитов и границ буферов.
- Подключить Animator/IK/ragdoll без переписывания алгоритмов.
- Проверить bind pose, движение, IK/ragdoll и две разные палитры одновременно.
Готово: позы/масштаб как в GL, палитры независимы, validation чист.

## 7. Тени, небо, overlays
Статус: не начат. Зависимости: 6.
- Shadow pass для terrain/static/instanced/skinned.
- Безопасные shadow attachments, depth-write -> shader-read; projection/UV/comparison/bias.
- Процедурное небо, collider x-ray blending/depth/write.
- Wireframe: проверить fillModeNonSolid, альтернатива линиями.
- Проверить порядок проходов и pipeline states.
Готово: все проходы соответствуют эталону с описанными допустимыми различиями.

## 8. ImGui и проверка паритета
Статус: не начат. Зависимости: 7.
- Vulkan backend закреплённой ImGui с проверкой API; общие панели/docking, fonts и resize.
- UI записывается до submit/present.
- Screenshot readback: layouts, ожидание GPU, каналы/ориентация.
- Общие CPU и backend-render тесты; сохранить --selftest, документировать команды.
- Сравнить кадры с допуском: геометрия/позы/тени/sRGB/overlays; не требовать побайтового равенства.
- Synchronization validation, повторные resize/minimize/restore, запуск/выход и ошибки init.
- Release при одинаковых настройках; различать CPU/GPU/vsync.
Готово: оба backend проходят проверки, необъяснённых отличий/validation errors нет, ограничения записаны.

## 9. Vulkan по умолчанию
Статус: не начат. Зависимости: 8.
- Устранить блокеры пункта 8; Vulkan default, сохранить --renderer=gl.
- README/AGENTS: SDK/драйвер, шейдеры, сборка, запуск, тесты, структура.
- Проверить debug/release и штатный запуск; убрать ненужный smoke code.
- Удаление GL/GLEW/GL-шейдеров требует отдельного решения пользователя.
Готово: default работает, GL доступен явно, документация проверена.

## Журнал
Формат: пункт/дата; статус; изменения; проверки/результаты; артефакты; ограничения.

### Пункт 1 — завершён
Сборка candy debug и исходный/изменённый --selftest: exit 0. Повторные запуски дают одинаковые SHA-256 всех четырёх кадров на текущем GPU/драйвере. Проверены изображения terrain, bind/walking pose, wireframe/x-ray и ragdoll с примитивами. Артефакты: artifacts/vulkan-baseline/*.png (локальные, ignored). Настройки и ограничения: BASELINE.md. Существующие предупреждения C4127/C4457/C4834 сохранены. Release/GPU-метрики не снимались: нет готового таймера; это ограничение этапа. Исходное поведение sRGB сохранено, без исправлений при фиксации эталона. Пункт 2 не начат. Кодировка плана восстановлена в UTF-8.

### Пункт 2 — завершён
Реализованы общие Renderer/RenderTypes, GL-адаптер, типизированные хендлы ECS/RenderAssets, перевод Game/ArmReach/SelfTest и выбор backend в main. Данные draw владеют CPU-массивами, палитры независимы; raw GL ресурсы освобождаются, wireframe сбрасывает собственные transforms. Проверки родителя: debug candy собирается; --selftest --renderer=gl exit 0, четыре baseline SHA-256 совпали с пунктом 1. Контрактный тест A/B/A прошёл: A1=A2, B отличается; исходный vector освобождается после копирования packet. --renderer=vulkan, неизвестное значение и отсутствие значения: exit 1 до создания окна. Документация: RENDERER.md, BASELINE.md. Ограничение: в интерактивном Game capsule markers идут после props, depth-tested IK markers до overlay; это намеренное следствие нового порядка проходов. Эталонные кадры не изменились. Пункт 3 не начат, коммиты не создавались.
