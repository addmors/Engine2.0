# План перехода Candy на Vulkan

Статус: пункты 1–9 завершены. Vulkan используется по умолчанию; GL доступен явно.

## Правила
- «Выполни пункт N» разрешает только этот этап и проверки. Следующий этап требует отдельной команды.
- Проверять зависимости. Не выполнять предыдущие этапы автоматически.
- Не создавать коммиты, не трогать чужие изменения. Соблюдать AGENTS.md и .codexignore.
- Субагенты разрешены внутри одобренного этапа; общий контракт и интеграция — ответственность основного агента.
- После этапа записать изменения, проверки, артефакты и ограничения в журнал. При невыполненных критериях указать частичный статус.
- Нумерацию сохранять. GL остаётся эталоном до пункта 9.

## Архитектура
Windows x64 / VS2022 / C++23. Vulkan 1.4, проверка features, dynamic rendering, Synchronization2, два кадра в полёте, обычные descriptor sets. Vulkan-Hpp из SDK и vk-bootstrap обязательны вместо ручного boilerplate Vulkan C API; VMA используется для GPU-памяти с пункта 4. Новые зависимости закрепляются в cmake/Dependencies.cmake, Vulkan SDK подключается через CMake.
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
Статус: завершён. Зависимости: 2.
- Vulkan SDK/CMake, pinned-зависимости без посторонних обновлений.
- Window с GLFW_NO_API; GL context/swapBuffers только для GL.
- Instance, debug messenger, surface, device, queues; проверка версии/features/форматов/present.
- Swapchain, views, commands, synchronization, треугольник и сборка SPIR-V.
- Resize, OUT_OF_DATE/SUBOPTIMAL, нулевой framebuffer, minimize/restore, частичная инициализация.
- Различать frame/image indices; present wait semaphores по изображениям.
- Debug validation/debug names. Пока отдельный smoke test вместо неподдерживаемой полной сцены.
Готово: треугольник, resize и выход без validation errors; GL работает.

## 4. GPU-ресурсы и время жизни
Статус: завершён. Зависимости: 3.
- VMA, buffers/images/views/samplers, staging; uploadMesh и sRGB/linear textures с mipmaps.
- Vertex layout через offsetof/sizeof, integer bone IDs.
- Frame contexts, отдельные изменяемые данные кадров, UBO/SSBO alignment, descriptors.
- Отложенное уничтожение после GPU, порядок shutdown.
- Depth, barriers/layouts, безопасность attachments между кадрами.
- Текстурированный меш; без deviceWaitIdle каждый кадр.
Готово: два кадра в полёте и resize без ошибок validation/времени жизни.

## 5. Статические меши, instancing, terrain
Статус: завершён. Зависимости: 4.
- shaders/vk и SPIR-V CMake с include dependencies; сохранить shaders/gl.
- Descriptor/CPU/GLSL layouts, освещённые меши, instancing, terrain с пятью текстурами.
- Согласовать depth/Y/winding, явные backend-проекции без ломающих GL глобальных настроек.
- Согласовать camera/frustum, clipping; сохранить общие батчи/материалы.
Готово: геометрия, материалы, depth и culling соответствуют эталону; GL без регрессий.

## 6. Skinned meshes и анимация
Статус: завершён. Зависимости: 5.
- Skinned pipeline и три карты материала; палитра на объект/draw с корректным временем жизни.
- Проверки bone IDs, лимитов и границ буферов.
- Подключить Animator/IK/ragdoll без переписывания алгоритмов.
- Проверить bind pose, движение, IK/ragdoll и две разные палитры одновременно.
Готово: позы/масштаб как в GL, палитры независимы, validation чист.

## 7. Тени, небо, overlays
Статус: завершён. Зависимости: 6.
- Shadow pass для terrain/static/instanced/skinned.
- Безопасные shadow attachments, depth-write -> shader-read; projection/UV/comparison/bias.
- Процедурное небо, collider x-ray blending/depth/write.
- Wireframe: проверить fillModeNonSolid, альтернатива линиями.
- Проверить порядок проходов и pipeline states.
Готово: все проходы соответствуют эталону с описанными допустимыми различиями.

## 8. ImGui и проверка паритета
Статус: завершён. Зависимости: 7.
- Vulkan backend закреплённой ImGui с проверкой API; общие панели/docking, fonts и resize.
- UI записывается до submit/present.
- Screenshot readback: layouts, ожидание GPU, каналы/ориентация.
- Общие CPU и backend-render тесты; сохранить --selftest, документировать команды.
- Сравнить кадры с допуском: геометрия/позы/тени/sRGB/overlays; не требовать побайтового равенства.
- Synchronization validation, повторные resize/minimize/restore, запуск/выход и ошибки init.
- Release при одинаковых настройках; различать CPU/GPU/vsync.
Готово: оба backend проходят проверки, необъяснённых отличий/validation errors нет, ограничения записаны.

## 9. Vulkan по умолчанию
Статус: завершён. Зависимости: 8.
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

### Пункт 3 / 2026-12-17 — завершён
- Статус: завершён; пункт 4 не начат.
- Изменения: Vulkan SDK 1.4 через CMake, Vulkan-Hpp из SDK, vk-bootstrap v1.4.341, VMA v3.3.0 как зависимость для пункта 4. GLFW_NO_API и отдельный triangle smoke; GL остаётся по умолчанию. vk-bootstrap создаёт instance/device/queues/swapchain, Vulkan-Hpp управляет командами и объектами. Dynamic rendering, Synchronization2, два frame context; per-image present semaphores/fences, maintenance1 для ожидания presentation перед освобождением. Обработаны resize, OUT_OF_DATE/SUBOPTIMAL, iconify/restore, нулевой framebuffer и частичная инициализация. SPIR-V собирается glslc. Добавлены validation, synchronization validation, debug names и fault injection. Предпочтение пользователя делегировать независимые задачи и требование обёрток сохранены в AGENTS.md; ревью, GL-регрессия и документация выполнялись с субагентами.
- Проверки/результаты: cmake --preset debug -DFETCHCONTENT_UPDATES_DISCONNECTED=ON и сборка --target candy debug — exit 0; новый Vulkan-код без предупреждений. --selftest --renderer=gl — exit 0, четыре SHA-256 совпали с BASELINE.md. --selftest --renderer=vulkan на RTX 4080 — exit 0: 181 кадр, 5 swapchain, 20 приостановленных/minimized итераций, 2 восстановления, 0 validation errors. Ошибки после instance/device/swapchain — ожидаемый exit 1, 0 validation errors, без зависаний. Некорректный CLI и запрос полной Vulkan-сцены — exit 1 до окна. Обычное закрытие и закрытие свёрнутого GLFW-окна завершились с result passed и 0 validation errors. Независимое ревью исправило ожидание несигнализируемого present fence при ошибках выделения памяти.
- Артефакты: artifacts/vulkan-stage3/{gl-selftest,vulkan-selftest,vulkan-fail-*,vulkan-close-*}.log; локальные, ignored. Документация: RENDERER.md, BASELINE.md. Коммиты не создавались.
- Ограничения: требуются VK_EXT_surface_maintenance1, VK_KHR_get_surface_capabilities2 и VK_EXT_swapchain_maintenance1 со включённой feature. Два предупреждения внешних VK_LAYER_OW_OVERLAY / VK_LAYER_OW_OBS_HOOK об API 1.2 вместо 1.4 сохранены, настройки системы не менялись. На Windows iconify сохраняет ненулевой framebuffer; реальный размер 0x0 не наблюдался. OUT_OF_DATE/SUBOPTIMAL обработаны кодом, конкретные возвраты зависят от драйвера и отдельно не инжектировались. Smoke не реализует полную сцену, ImGui, readback и GPU allocations; они остаются в следующих пунктах. Снимок Vulkan-кадра не сохранён.

### Пункт 4 / 2026-12-17 — завершён
- Статус: завершён; пункт 5 не начат.
- Изменения: VMA allocator и move-only buffers/images/views; reusable uploadMesh общего Mesh через staging в device-local vertex/index buffers, offsetof/sizeof общего Vertex и integer bone IDs. Загрузка RGBA sRGB/linear с полной CPU mip-chain: RGB усредняется в linear space, alpha остаётся linear. Текстурированный indexed mesh, sampler и обычные descriptor sets. Два frame context с отдельными UBO/SSBO и depth attachments; offset 0 удовлетворяет UBO/SSBO alignment, диапазоны std140/std430 по 16 байт. Изменяемые ресурсы обновляются после frame fence; заменённые буферы сохраняются до fence последнего использовавшего кадра. Upload staging также переживает GPU и исключения ожидания. Shutdown освобождает descriptors/views/allocations перед allocator/device. Device wait idle используется при resize/shutdown, не каждый кадр. В AGENTS.md делегирование ограничено сложными многофайловыми подзадачами.
- Проверки/результаты: cmake --preset debug -DFETCHCONTENT_UPDATES_DISCONNECTED=ON и --build --preset debug --target candy — exit 0; итоговая компиляция нового кода без предупреждений. --selftest --renderer=vulkan на RTX 4080 — exit 0, synchronization validation включён: 181 кадр, 5 swapchain, 20 suspended/minimized итераций, 2 восстановления, 2 отложенных освобождения, 0 validation errors, включая shutdown. Fault injection после allocator/resources/swapchain — ожидаемый exit 1, 0 validation errors, без зависаний. --selftest --renderer=gl — exit 0; четыре baseline SHA-256 совпали с BASELINE.md.
- Артефакты: artifacts/vulkan-stage4/{configure,build,gl-selftest,vulkan-selftest,vulkan-fail-allocator,vulkan-fail-resources,vulkan-fail-swapchain}.log; локальные ignored. Документация: RENDERER.md, BASELINE.md. Коммиты не создавались.
- Ограничения: smoke остаётся отдельным тестом ресурсов; полный Vulkan Renderer/scene, ImGui и readback относятся к следующим пунктам. Mipmaps генерируются на CPU; загрузки инициализации синхронно ожидают отдельный fence. Smoke требует D32_SFLOAT depth и linear filtering RGBA8 sRGB/UNORM; требования WSI пункта 3 сохранены. Два прежних предупреждения внешних VK_LAYER_OW_OVERLAY / VK_LAYER_OW_OBS_HOOK сохранены. Windows iconify не даёт реальный framebuffer 0x0; OUT_OF_DATE/SUBOPTIMAL не инжектировались отдельно. Vulkan screenshot не сохранялся, визуальный паритет полной сцены на этом этапе не заявляется.

### Пункт 5 / 2026-12-17 — завершён
- Статус: завершён; пункт 6 не начат.
- Изменения: VulkanBackend реализует общий Renderer для MeshDraw/InstancedDraw/TerrainDraw; createVulkanRenderer(window) привязывает backend к окну. Общие owning CPU-пакеты и handles сохранены. Добавлены static GLSL/SPIR-V, include dependencies в CMake, std140 UBO 128 байт, std430 instance matrices и push constants 96 байт с проверками CPU offsets. Terrain использует пять исходных текстур blend/base/R/G/B и прежнее освещение без теней. Instance batches имеют отдельные firstInstance ranges; изменяемые UBO/SSBO и descriptor pools принадлежат frame context и обновляются после fence. SSBO ограничен maxStorageBufferRange, число draw — 1024. GPU-проекция локально переводит GL depth [-w,w] в Vulkan [0,w] и инвертирует Y; общие camera/frustum и настройки GLM сохранены. CCW/back-face culling, less-depth, UNORM swapchain и максимальная anisotropy согласованы с GL. Добавлен --static-scene для обоих backend и общий fixture с terrain, статическими мешами, двумя instance batches, non-uniform scale, перекрытием по depth, front/back triangles и near/far clipping. Для проверки этапа добавлен один автоматический GPU readback кадра; публичный screenshot API остаётся в пункте 8.
- Проверки/результаты: debug --target candy — exit 0, новый код без compiler warnings; сохранены прежние LNK4098/LNK4099. --selftest --renderer=gl — exit 0, все четыре SHA-256 совпали с BASELINE.md. --selftest --renderer=vulkan на RTX 4080 — exit 0: 181 кадр, 5 swapchain, 20 suspended/minimized итераций, 2 восстановления, 2 отложенных освобождения, 0 validation errors включая shutdown; synchronization validation включён. --selftest --static-scene для GL и Vulkan — exit 0; Vulkan factory path создаёт один swapchain за 120 кадров. Fault injection после resources/swapchain — ожидаемый exit 1 и 0 validation errors. Кадры GL/Vulkan 960x540 просмотрены: геометрия, материалы, depth, winding и clipping согласованы. Средняя абсолютная ошибка RGB = 0.2963/0.3031/0.0785 из 255; 1.3137% пикселей имеют ошибку канала >8 (terrain filtering), максимум 51. Маска плоских цветов примитивов в центральной области имеет IoU 0.999927; в 13777 общих пикселях ошибка 0. Независимое ревью не выявило значимых lifetime/sync/layout ошибок. git diff --check — без ошибок пробелов.
- Артефакты: artifacts/vulkan-stage5/{build,gl-selftest,vulkan-selftest,static-gl,static-vulkan,vulkan-fail-resources,vulkan-fail-swapchain}.log; static-gl.png, static-vulkan.png, static-diff-x4.png, comparison.json и compare.py (локальные, ignored). Документация: RENDERER.md. Коммиты не создавались.
- Ограничения: это статическая сцена; Game целиком, skinning, тени, небо, overlays, ImGui и общий screenshot API остаются в пунктах 6–8. Небольшие отличия terrain filtering обусловлены CPU mipmaps Vulkan и GL driver mipmaps; побайтовое совпадение всего кадра не требуется. Требуются UNORM swapchain и samplerAnisotropy; автоматический контрольный кадр требует transfer-source swapchain usage. Сохранены два предупреждения внешних VK_LAYER_OW_OVERLAY / VK_LAYER_OW_OBS_HOOK об API 1.2 вместо 1.4. Windows iconify не даёт фактический framebuffer 0x0; OUT_OF_DATE/SUBOPTIMAL не инжектировались отдельно. Desktop capture недоступен в этой сессии; сравнение выполнено через GPU readback.

### Пункт 6 / 2026-12-18 — завершён
- Статус: завершён; пункт 7 не начат.
- Изменения: Vulkan graphics pipeline поддерживает skinning и три карты материала (albedo sRGB, normal/specular linear), integer bone IDs, GL-совместимые normal/tangent transforms и освещение без теней. Каждый SkinnedDraw владеет копией палитры; отдельный диапазон матриц на draw в SSBO текущего frame context обновляется после fence. Push constants skinned/boneOffset имеют offsets 88/92 с CPU static_assert. Проверяются лимит 128 костей, активные IDs, границы палитры, веса/матрицы и maxStorageBufferRange. Нулевые веса не индексируют sentinel -1; unweighted vertices используют identity. Animator/IK/ragdoll подключены через общий CPU-контракт без изменения алгоритмов. Общая --skinned-scene использует реальную модель, два независимых Animator, bind/walking/IK/ragdoll и перезапись исходной палитры после draw для проверки владения данными.
- Проверки/результаты: debug --target candy и отдельная сборка engine — exit 0; новый код без compiler warnings, сохраняются внешние Bullet C4127 и прежние linker warnings. Полные --selftest --renderer=gl и --renderer=vulkan — exit 0; четыре baseline SHA-256 совпадают с BASELINE.md. Vulkan WSI smoke: 181 кадр, 5 swapchain, 20 suspended/minimized, 2 restore, 2 deferred retirement, 0 validation errors. --selftest --skinned-scene для GL/Vulkan — exit 0, 160 кадров, resize/minimize/restore; Vulkan synchronization validation и shutdown — 0 errors. Негативные проверки empty/129 palette, IDs -1/128, выход ID за фактическую палитру, negative/NaN weights и NaN matrix прошли. Кадры четырёх фаз просмотрены и сравнены: silhouette IoU 1.0 во всех, максимальная средняя ошибка канала 0.0391/255, доля пикселей с ошибкой >8 не более 0.077%, максимум 78 (редкие различия фильтрации текстур). compare.py с допусками прошёл; git diff --check — без ошибок пробелов.
- Артефакты: artifacts/vulkan-stage6/{build,backend-build,gl-selftest,vulkan-selftest,skinned-gl,skinned-vulkan}.log; skin-{gl,vulkan}-{10,40,70,100}.png, diff-*-x4.png, comparison.json, compare.py, poses.png — локальные ignored, бинарники в git не добавлялись. Документация: RENDERER.md. Коммиты не создавались.
- Ограничения: полная Game-сцена, тени, небо, overlays, UI и публичный Vulkan screenshot API остаются в пунктах 7–8. Проверочная сцена использует фиксированный шаг и раннюю ragdoll-позу; длительная физика проверяется существующими CPU selftests. Сохраняются два предупреждения внешних VK_LAYER_OW_OVERLAY / VK_LAYER_OW_OBS_HOOK об API 1.2. Допуски учитывают прежнее различие CPU mipmaps Vulkan / GL driver mipmaps; побайтовый паритет не требуется. Windows iconify не гарантирует framebuffer 0x0, OUT_OF_DATE/SUBOPTIMAL отдельно не инжектировались.


### Пункт 7 / 2026-12-18 — завершён
- Статус: завершён; пункт 8 не начат.
- Изменения: shadow pass для terrain/static/instanced/skinned; отдельные D32 2048x2048 attachments каждого frame context с повторным использованием после fence и depth-write → shader-read barriers. Локальная конверсия light projection Y/depth, front culling, linear sampling с white border, PCF 3x3 и bias 0.0015 согласованы с GL. Процедурное небо; collider x-ray с alpha blending без depth test/write; wireframe с less-depth без записи глубины. fillModeNonSolid проверяется и включается при поддержке, иначе indexed line list; CANDY_VK_FORCE_LINES=1 проверяет fallback. UBO 272 байта с CPU/GLSL offsets. Общая --passes-scene: terrain, static, два instance batches, две палитры bind/walk/IK/ragdoll, overlays; shadow/main используют одну позу без двойного обновления анимации.
- Проверки/результаты: debug --target candy — exit 0, новый код без compiler warnings; прежние внешние Bullet C4127 и linker warnings сохранены. Полные --selftest --renderer=gl и --renderer=vulkan — exit 0; четыре baseline SHA-256 совпали с BASELINE.md. Vulkan smoke: 181 кадр, 5 swapchain, 20 suspended/minimized, 2 restore, 2 deferred retirement, 0 validation errors. --selftest --passes-scene для GL/Vulkan и forced-line Vulkan — exit 0, по 160 кадров с resize/minimize/restore; synchronization validation и shutdown — 0 errors. Fault injection после resources/swapchain — ожидаемый exit 1, 0 validation errors. Четыре пары кадров просмотрены: максимальная средняя ошибка канала 1.574/255, доля пикселей с ошибкой >8 не более 1.468%, средняя ошибка неба <0.001/255; compare.py с допусками из RENDERER.md прошёл. Независимое ревью lifetime/features/barriers/sky descriptors не выявило существенных ошибок. git diff --check — без ошибок пробелов.
- Артефакты: artifacts/vulkan-stage7/{build,passes-gl,passes-vulkan,passes-lines,gl-selftest,vulkan-selftest,fail-resources,fail-swapchain}.log; passes-{gl,vulkan,lines}-{10,40,70,100}.png, diff-*-x4.png, comparison.json, compare.py — локальные ignored. Документация: RENDERER.md. Бинарники в git не добавлялись, коммиты не создавались.
- Ограничения/допустимые отличия: GL drawMesh отвязывает shadow texture unit 8 в main, поэтому обычные MeshDraw теряют прямое освещение; Vulkan использует реальную карту, освещённые грани намеренно ярче. GL-эталон не менялся. Сохраняются различия terrain mipmaps CPU/driver и покрытия линий/depth precision (редкие максимумы ошибки 228/255 на рёбрах). Line fallback показывает обратные рёбра и может повторно смешивать общие рёбра. Требуется linear sampling D32, отсутствие поддержки даёт явную ошибку. Два прежних предупреждения внешних overlay layers API 1.2/1.4 сохранены. Windows iconify не гарантирует framebuffer 0x0; OUT_OF_DATE/SUBOPTIMAL отдельно не инжектировались. UI, публичный Vulkan screenshot API и интеграция полной Game остаются в пункте 8.

### Пункт 8 / 2026-12-18 — завершён
- Статус: завершён; пункт 9 не начат, GL остаётся по умолчанию.
- Изменения: подключён Vulkan backend закреплённой ImGui v1.93.0-docking с проверенным upstream API PipelineInfoMain и dynamic fonts. Общие docking/панели Game, GLFW callbacks, клонирование UI draw lists, ожидание frame fences перед обновлениями font atlas, запись UI после overlays до submit/present. Полная Game и общие CPU/render selftests работают с обоими backend. Общий synchronous saveScreenshot включает UI, ожидает GPU, выполняет transfer/host barriers, invalidate и BGRA→RGBA; повторные captures до/после overlays используют один acquired image и один явный present. Добавлены --ui-scene и --frames=N; Vulkan captures не перезаписывают GL baseline. Описаны команды в RENDERER.md; локальные артефакты stage8 исключены из git.
- Проверки/результаты: debug/release --target candy — exit 0, новых предупреждений в изменённом коде нет; существующие Bullet/SelfTest/linker warnings сохранены. Полные --selftest для GL/Vulkan в Debug и Release — exit 0; palette ownership/reset/distinct poses проверены обоими backend. Game с Vulkan Debug и обоими backend Release завершает ограниченное число кадров штатно. Debug UI fixture обоих backend: 160 кадров, synthetic checkbox click с проверкой результата, четыре resize, два minimize/restore, кадры 800x600/960x540, позднее увеличение шрифта и обновление atlas. Release Vulkan UI fixture также прошёл. Vulkan synchronization validation и shutdown: 0 errors. Отдельный WSI smoke: 181 кадр, 5 swapchain, 20 suspended/minimized, 2 restore, 2 deferred retirements, 0 validation errors. Fault injection после resources/swapchain/UI: ожидаемый exit 1, 0 validation errors. Шесть пар UI-кадров сравнены с допуском и просмотрены репрезентативные кадры: UI region совпадает точно; максимальная средняя ошибка канала сцены 1.473/255, доля пикселей с ошибкой >8 менее 2%. Общие baseline captures: максимум средней ошибки 1.334/255, доля >8 не более 1.264%. Четыре исходных GL SHA-256 сохранены. git diff --check — без ошибок пробелов.
- Артефакты: artifacts/vulkan-stage8/{build,build-release,configure-release,gl-selftest,vulkan-selftest,ui-gl,ui-vulkan,smoke,game-vulkan,release-*,fail-*}.log; ui-{gl,vulkan}-{10,40,70,100,122,150}.png; selftest_*.png, contract_*.png, diff-*-x4.png, comparison.json, selftest-comparison.json, compare.py — локальные ignored. Документация: RENDERER.md. Бинарники в git не добавлялись, коммиты не создавались.
- Ограничения: сохранены описанные в пункте 7 различия GL MeshDraw shadow sampler, mip filtering и line coverage; новых необъяснённых отличий нет. Release проверен при одинаковой сцене/окне и 120 кадрах с GL vsync=1 / Vulkan FIFO; wall time включает загрузку и ожидания, не является отдельным CPU/GPU timing. GPU timestamps не добавлялись, сравнительная GPU-производительность не заявляется. Два внешних overlay layer API-version warnings сохраняются в Debug; Release validation отключён штатной конфигурацией. Фактический framebuffer 0x0 и принудительные OUT_OF_DATE/SUBOPTIMAL не подтверждены; Windows minimize может сохранять ненулевой размер. Смена формата swapchain при активном UI даёт явную ошибку; изменение extent поддержано. Multi-viewport не включён.


### Пункт 9 / 2026-12-18 — завершён
- Статус: завершён; все пункты плана выполнены.
- Изменения: Vulkan выбран по умолчанию для Game, fixtures и --selftest; --renderer=gl/opengl сохранён. README/AGENTS обновлены: SDK 1.4, драйвер, SPIR-V, структура, сборка, запуск и тесты; RENDERER.md уточняет текущий статус и исторические этапы. Удалены неиспользуемые triangle.vert/frag и их сборка; WSI/resource smoke сохранён как полезная независимая проверка. Блокеров пункта 8 не выявлено.
- Проверки/результаты: сборки debug/release --target candy — exit 0. В обоих preset полный --selftest без выбора backend (Vulkan) и с --renderer=gl — exit 0; Game --frames=120 с default и явным GL — все четыре запуска exit 0. Debug Vulkan selftest и Game: 0 validation errors; два прежних external overlay warnings сохранены. Новых compiler warnings в изменённом коде нет; существующие Bullet/SelfTest/Game/linker warnings остаются. git diff --check пройден.
- Артефакты: artifacts/vulkan-stage9/{build-debug,build-release,debug-*,release-*}.log — локальные ignored; captures selftest остаются в каталогах stage8/baseline. Бинарники в git не добавлялись, коммиты не создавались.
- Ограничения: прежние допустимые визуальные различия и ограничения пункта 8 сохраняются; новых блокеров default нет. Проверка Game ограничена 120 кадрами. GL/GLEW/GL-шейдеры сохранены. Дополнительных этапов план не содержит.
