# Контракт данных Candy

Все авторские сериализуемые данные используют YAML и yaml-cpp 0.8.0
(версия закреплена в `cmake/Dependencies.cmake`). JSON не используется.
Будущая запись должна иметь устойчивый порядок полей и UTF-8/LF.

## Проект, версия 1

Пример: [examples/minimal/project.candy.yaml](examples/minimal/project.candy.yaml).
Все поля примера обязательны. `version` — целое 1; `name` и `window.title`
непустые; размеры окна — целые от 1 до 16384; `resizable` — bool.
Пути — непустые относительные пути от каталога файла проекта, включая
`startup_scene` (он не разрешается от `asset_root`). Абсолютные пути,
Windows drive-relative пути и выход через `..` за каталог проекта запрещены.
`ProjectContext` хранит разрешённые абсолютные пути только в памяти.
Это правило переносимости, а не файловая sandbox: symlink/junction не проверяются.

Относительный путь самого файла проекта задаётся от cwd вызывающего процесса;
после открытия проекта его внутренние пути от cwd не зависят. Загрузка ничего
не создаёт, не меняет cwd и не проверяет наличие ресурсов/сцены: их загрузка
появится в последующих пунктах. Производные каталоги создаются их потребителями.

Неизвестные поля версии 1 игнорируются для совместимых расширений.
Отсутствующие обязательные поля, неверные типы, синтаксис, недопустимые значения
и неподдерживаемая версия приводят к ошибке с именем файла; приложение возвращает 1.
Загрузка возвращает новый контекст только после полной проверки. Миграций пока
нет: неподдерживаемые версии не угадываются и не перезаписываются.

## Постоянные идентификаторы

AssetId реализован в пункте 2; EntityId появится в пункте 3 как отдельный тип.
Оба используют одинаковое текстовое представление:
128 бит, 32 строчные шестнадцатеричные цифры без дефисов, записанные как YAML-строка
в кавычках. Нулевое значение зарезервировано для отсутствующей ссылки; ID объекта
или ресурса должен быть ненулевым. ID не выводится из пути, адреса, ECS или GPU handle.
Создание и копирование создают новые ID; перемещение сохраняет ID. Дубликаты —
ошибка загрузки, внутренние ссылки копии переназначаются. Реализация AssetId
относится к пункту 2, EntityId — к пункту 3.

## Ресурсы, метаданные версии 1

`AssetRegistry` открывается для `ProjectContext::assetRoot`; `scan()` читает
только существующие sidecar-файлы `имя_исходника.candy-meta.yaml`. Ничего
не импортируется автоматически. Исходник должен существовать. Реестр хранит
AssetId → относительный путь/тип/настройки; абсолютный путь вычисляется от
корня ресурсов и не зависит от cwd. Корень должен существовать. Как и пути
проекта, это правило переносимости, не sandbox для symlink/junction.

```yaml
version: 1
id: "10000000000000000000000000000002"
type: texture
srgb: true
```

Все четыре поля обязательны. `type` принимает `texture`, `model`, `mesh`, `skeleton`, `animation`, `keyframes`, `terrain`
и `material`. Флаг `srgb` может быть `true` только для текстур.
Нулевой ID запрещён. Неизвестные поля игнорируются;
неподдерживаемая версия, неверный ID/тип, повреждённый YAML, потерянный исходник
и повтор ID диагностируются с контекстом файла. Дубликат сообщает оба пути.
`scan()` заменяет реестр только после успешной проверки всего набора.
Редактор и демо допускают sidecar без исходника через `scan(true)`, чтобы
сохранить ссылки и показать заглушки. Метаданные
не хранят путь, поэтому перемещение исходника вместе с sidecar сохраняет ID.

`import(relativePath, type, srgb)` явно регистрирует исходник в корне ресурсов.
Абсолютные пути и выход за корень запрещены. При отсутствии sidecar создаётся
случайный ненулевой 128-битный ID (с проверкой коллизий в реестре), запись
идёт через временный файл без перезаписи существующего sidecar. Повторный
импорт с теми же настройками сохраняет ID, другие настройки отклоняются.
Импорт регистрирует источник; декодирование и диагностика его содержимого
выполняются загрузчиком при первом запросе.

Правила операций с файлами:

- Перемещение: перенести исходник и sidecar, вызвать `scan()`. Ссылки по ID сохраняются.
- Копирование: копировать исходник без sidecar и вызвать `import()` — новый ID.
  Копирование sidecar создаёт конфликт, автоматического выбора победителя нет.
- Удаление: освободить ресурс, удалить исходник и sidecar, вызвать `scan()`.
  Старый ID станет неизвестным; оставленный sidecar диагностирует потерю исходника.
- Изменение исходника: явно `release(id)` перед повторным запросом.
  Автоматический reimport и наблюдение за файлами относятся к пункту 9.

`AssetStore` — владелец ресурсов проекта, создаваемый после реестра и renderer.
`texture(id)` возвращает `AssetRef<TextureAsset>`, `model(id)` —
`AssetRef<ModelAsset>`, `terrain(id)` — `AssetRef<TerrainAsset>`, `material(id)` —
`AssetRef<MaterialAsset>`. Ссылки не владеют ресурсом и проверяют срок жизни;
две ссылки одного типа и ID получают один объект. Состояния — `Unloaded`,
`Loading`, `Ready`, `Failed`; синхронный запрос завершает загрузку до возврата.
Ошибка доступна через `error()` и кэшируется до явного `release(id)`.
Запрос неверного типа и неизвестный ID возвращают `Failed`, не подменяют ресурс.

Модели загружаются из `.model.yaml` версии 3. AssetStore разрешает ID геометрии,
скелета, материалов, карт и клипов `.animation.yaml` версии 2 через реестр.
[Описание бинарных файлов](ARCHITECTURE.md#бинарный-формат-v1). Изображения декодирует
`loadImage(..., 4)`. Без renderer создаются только CPU-данные. При наличии
renderer хранилище также владеет GPU-мешами и картами материалов модели.
Обменные форматы и рецепты версии 1 принимает импортёр. См. ARCHITECTURE.md.

`release(id)` освобождает CPU/GPU-данные, переводит существующие ссылки в
`Unloaded`; следующий запрос загружает заново. `close()` и деструктор
освобождают все ресурсы и навсегда инвалидируют прежние ссылки; хранилище
можно использовать повторно. Полученный через `get()` указатель доступен
до release/close/уничтожения владельца; сохранять его через эти операции нельзя.
После изменения реестра уже загруженные данные остаются снимком до release.

Реестр, renderer и его контекст должны жить дольше хранилища. Все операции
выполняются в потоке рендера, освобождение — между кадрами после `present()`.
При закрытии проекта сначала уничтожается хранилище, затем реестр/renderer.
Vulkan ждёт завершения GPU, OpenGL использует безопасное отложенное удаление
объектов драйвером. Повторное освобождение handles безопасно; их числовые
значения не переиспользуются в течение жизни renderer. Пустые слоты таблиц
handles остаются до уничтожения renderer, GPU-память освобождается сразу
после завершения использовавшей её работы. При потере устройства явный
`close()` сообщает исключение; деструктор освобождает CPU-данные без исключений,
оставшиеся GPU-объекты освобождаются владельцем renderer.

Минимальные ресурсы — `assets/tests/checker.png` (2×2), `triangle/triangle.model.yaml` (один
треугольник) и их sidecar. `--selftest-assets` запускает только новые CPU-тесты;
они также входят в `--selftest-cpu` и обычный `--selftest`. GPU-проверка обычного
`--selftest` выполняет три цикла upload → draw → close на выбранном backend.

## Границы приложения и проверка

`main.cpp` вызывает общий `application::run`; `Application.cpp` владеет запуском,
платформой, выбором renderer и тестовыми режимами. `Game.cpp` и `UiPanels.cpp`
относятся к demo. `ProjectContext` не зависит от ImGui, платформы или renderer.
Реализован `--mode=demo` (по умолчанию). `editor` и `player` явно
сообщают об отсутствии реализации; отдельные targets появятся с их функциями.
`--project` загружает указанный проект и его стартовую сцену; без аргумента
демо использует `demo.candy.yaml` из каталога исходного проекта, независимо от cwd.
Размеры, заголовок и resizable окна берутся из ProjectContext.

```powershell
.\build\debug\bin\Debug\candy.exe --check-project --project examples/minimal/project.candy.yaml
.\build\debug\bin\Debug\candy_tests.exe --selftest-project
.\build\debug\bin\Debug\candy_tests.exe --selftest-cpu
```

Последние две команды не создают окно и не требуют GPU. Обычный `--selftest`
сохраняет CPU/renderer проверки и дополнительно проверяет проектный контракт.
Проектные проверки используют временный каталог и два разных cwd, проверяют
неверную версию, отсутствующий файл, повреждённый YAML, обязательные поля,
недопустимые пути и размеры окна. Демонстрация запускается прежней командой
без `--project`, ограниченный smoke — `--frames=120`.

## Component descriptions (stage 3)

`engine/scene/Descriptions.hpp` defines independent authoring values.
`componentSpecs()` lists stable type/field names, units and defaults;
`describe(type)` creates a complete version-1 component. `property()` reads
values; `setProperty()` validates a complete candidate before replacing the
original. Failed edits leave all original properties intact. Public structures
may also be filled directly, but must pass `validate()` before use.
Unknown types/fields, missing fields, wrong value types and versions other than
1 are rejected. No implicit conversion or migration is performed. The future
scene loader must use the same rules.

| Type | Fields and defaults | Constraints |
|---|---|---|
| Name | value = Object | UTF-8 by convention; at most 1024 bytes |
| Transform | position = (0,0,0) m; rotation = (0,0,0) XYZ degrees; scale = (1,1,1) | positive scale |
| Camera | fov = 60 vertical degrees; near = 0.1 m; far = 1000 m | 1 < fov < 179; 0 < near < far |
| Mesh | model = zero AssetId | Model reference |
| Terrain | asset = zero AssetId | Required Terrain reference on an identity root; exclusive with Mesh/Primitive/Material/SharedMaterial/Collider/Rigidbody |
| Material | color = (1,1,1) linear RGB; texture = zero AssetId; metallic = 0; roughness = 0.5 | color and coefficients in [0,1]; Texture reference |
| SharedMaterial | asset = zero AssetId | Material resource; takes precedence over inline Material when loaded |
| Light | color = (1,1,1) linear RGB; intensity = 1 relative | color in [0,1], intensity >= 0; directional |
| Environment | ambient = (0.40,0.42,0.48) linear RGB | nonnegative ambient radiance |
| Rigidbody | mass = 1 kg; velocity = (0,0,0) m/s | mass >= 0; zero means static |
| Collider | shape = box; extents = (0.5,0.5,0.5) m | box/sphere/cylinder; positive used extents; unused coordinates >= 0 |

All numeric values must be finite. Extents mean box XYZ half extents, sphere
X radius, or cylinder X radius/Y half height (unused coordinates are retained).
Material and SharedMaterial require Mesh or Primitive. Rigidbody requires
Collider. Collider without Rigidbody creates a static body. Zero asset
references mean unassigned. Known asset IDs are type-checked against the
registry. Terrain also requires a present, valid source. Authoring data contains
no GPU handles.

`EntityId` is a separate 128-bit ID type, not assignable to AssetId. Entity IDs
must be nonzero and unique. The `parent` EntityId reference may be zero for a
root; otherwise its target must exist in the supplied set. Self references and
all hierarchy cycles are rejected. Descriptions without Transform use identity.
Physics entities and Terrain require Transform. Physics
entities must currently be roots with unit scale and zero rotation: Collider
provides their dimensions. Stage 8 extends the physical contract; stage 10 adds
cross-scene dependencies.

`instantiate()` validates the entire set, then creates a separate Scene snapshot.
Name, Transform, hierarchy and physics use the existing subsystems. Mesh and
materials hold typed AssetRef values. Camera and Light use the world transform
with local forward on −Z. The scene renderer draws all static model submeshes.
The runtime selects the first Camera, Light and Environment of each type by
ascending EntityId. The editor previews the selected camera. On a fatal load
failure the temporary Scene and its physics bodies are released. Loaded assets remain
cached until release/close. Scene does not own AssetStore: destroy consumers
(Animator/Scene), then AssetStore, registry and renderer. Editing descriptions
does not update an existing snapshot. Scene serialization is described below.

Stage 3 introduced two basic demo objects through this contract and exercised
Transform/Mesh edits via `setProperty()`. Stage 4 loads these objects from the
startup scene; they continue to share one Model.
All five terrain textures belong to AssetStore. Existing prop spawning also
builds Name/Transform/Collider/Rigidbody descriptions and uses the common
`instantiateRoot()` path in the main Scene, with runtime EntityId collision
checks and rollback on failure. After the final present the
basic runtime is destroyed and AssetStore closes before renderer; member order
also guarantees this on exceptions. Stage 4 merges all supported objects into the main demo Scene.
Terrain now comes from a Terrain resource in the scene document. Remaining special
adapters include the demo floor for terrain-free projects and the animated avatar (13),
AvatarFit, AnimatorC, PlayerControllerC, locomotion, IK and ragdoll (8/13).
RenderAssets and debug overlays are runtime utilities, not authoring data.

`--selftest-cpu` checks schema defaults, rejected edits, infinity, dependencies,
asset types, IDs and cycles without a window/GPU. Three physics runtime cycles
leave bodyCount = 0 after entity destruction and preserve complete authoring
data. Model sharing, wrong Texture type and close invalidation are checked.
`--frames=120` on Vulkan/GL exercises the actual demo integration; log messages
`Demo descriptions` and `Demo AssetStore closed` confirm the path.

## Scene files and transactional loading (stage 4)

`SceneDocument` is an authoring document, independent of window, GPU and Jolt.
Version 1 contains exactly `version`, `name`, `entities`. Each entity contains
`id`, `parent`, `components`; a component maps its stable type name to exactly
`version` and `properties`. Properties use the names/types of `componentSpecs()`.
All fields are explicit, including zero IDs. Example: `examples/demo/main.scene.yaml`.
An empty scene is `version: 1`, a nonempty name, and `entities: []`.

Exactly one YAML document is accepted. Unknown/missing/duplicate keys,
unsupported document/component versions, malformed values, zero/duplicate
entity IDs, dangling/cyclic parents, known wrong-type resource references
and missing Terrain sources are errors with file context. Full validation
precedes publication. Static models, material resources and albedo textures
with missing IDs, missing sources or decode failures use render fallbacks and log diagnostics.
`SceneDocument::replaceFrom()` preserves the authoring document on failure.
`SceneInstance::open()` additionally builds a candidate runtime and publishes
both together after successful instantiation, including any visual fallbacks.
Assets loaded during a failed attempt
remain in the shared cache until release/close.

Saving validates first, sorts entities by EntityId and component/property keys
by their stable names, and emits floats with max_digits10 precision. Thus
save/load/save produces the same bytes and preserves IDs, references, hierarchy
and all supported property values. Entity sequence order carries no meaning.
The destination is never opened for truncation. A unique sibling temporary file
is created exclusively, written, flushed and closed; Windows MoveFileExW with
REPLACE_EXISTING/WRITE_THROUGH replaces the destination on the same volume.
Any failure cleans up the owned temporary file and preserves the last good file.
The containing directory must already exist. Concurrent writers use separate
temporary files; the last successful replacement wins. File-system/device
failure and external concurrent file changes are not a recovery journal.

`demo.candy.yaml` is the default demo project. Its supported objects are created
through SceneInstance from `examples/demo/main.scene.yaml` in the main Scene,
not generated in C++ bootstrap. Project-relative paths are resolved from the
absolute project filename. `--project` selects another project; the minimal
example now includes a valid empty startup scene. Temporary demo adapters remain
in the app: terrain fallback for terrain-free projects, animated
dragon setup, avatar/controller/IK/ragdoll (8/13), and
procedural prop/debug templates. Special terrain textures use AssetStore;
when a project has its own asset root, a separate built-in adapter store prevents
these demo-only resources from becoming requirements of that project's data.
Neither engine loaders nor project data depend on DemoSession. The avatar
uses assets/avatar/avatar.model.yaml and the registered clips and textures in assets/avatar/.
Missing model data retains the existing fallback capsule. Packaging remains stage 17.

```powershell
.\build\debug\bin\Debug\candy_tests.exe --selftest-scenes
.\build\debug\bin\Debug\candy.exe --project demo.candy.yaml --frames=120
.\build\debug\bin\Debug\candy.exe --project examples/minimal/project.candy.yaml --frames=120 --renderer=gl
```

Scene CPU tests are also included in --selftest-cpu and renderer --selftest.
They cover exact roundtrip, hierarchy/resource restoration, duplicate/unknown
fields, versions, missing sources and broken model decoding, preservation of
live state after failed loading, successful replacement, invalid saves, a
Windows file lock preventing replacement, cleanup of temporary files and
preservation of the old bytes. `artifacts/roadmap-4/saved.scene.yaml` records a
contract-edited demo Transform at (5,3,0). The integration fixture under
`artifacts/roadmap-4/demo-project` loads that saved scene from another cwd on
both backends; startup logs report the restored position. The fixture copies
only small supported model and terrain inputs, never the ignored model dumps.

## Terrain resource (version 1)

Metadata uses `type: terrain`, `srgb: false` and the existing persistent AssetId.
The source is a YAML document, for example `assets/terrain/demo.terrain.yaml`:

```yaml
version: 1
generator: hills
resolution: 256
world_size: 512
textures:
  - "a11c375335cca85e809b4060c9ddc34c"
  - "6ef2a9b58672ccea2ebfa3556fbff73d"
  - "08c16758fed9b7245b5814f8493ccdae"
  - "9829d85e7c69e901dd4f671311ead86c"
  - "1903126b5c88ba013b06bfa586ad7665"
```

The texture order is blend map, background, red, green, blue layers. All five
IDs are required and must resolve to Texture resources. See the actual demo
file for its current IDs. `version`, `generator`, `textures` are required;
unknown/duplicate fields, multiple YAML documents and malformed values fail.

Generators: `hills`, `ramp`, `heightmap`. Optional fields/defaults:
`resolution: 256` (4..4096), `world_size: 512` (>0),
`plateau_height: 25`, `ramp_start_z: -60`, `ramp_end_z: -200`
(end < start), `min_height: -40`, `max_height: 40` (min <= max).
All floating-point parameters must be finite. `heightmap` requires a nonzero
`heightmap` AssetId of a linear Texture; its square image resolution replaces
`resolution` and must be 4..4096. Procedural generators reject a heightmap ID.

A scene entity selects the resource through `Terrain`, version 1,
`properties: {asset: "<terrain AssetId>"}`. It requires a root Transform with
position/rotation zero and scale one. Mesh/Primitive/Material/SharedMaterial/Collider/Rigidbody cannot
be combined with Terrain: resource data supplies its visual and static shape.
Runtime creates a shared AssetRef and an independently owned TerrainCollider.
Deleting an entity releases its collider and IK sensor, preserving other
instances and the cached resource. Failed resource loading does not publish
a replacement scene.

Releasing a texture/heightmap also invalidates dependent terrain data. Render
submission resolves references on each pass and skips unloaded resources.
Existing physics keeps its snapshot until the instance is recreated; automatic
physics refresh and file watching remain future work. `ARCHITECTURE.md`
describes the module boundaries and the remaining demo adapters.

## Shared surface materials (stage 7)

Material resources use YAML and adjacent metadata with `type: material` and
`srgb: false`. Example:

```yaml
version: 1
color: [0.6, 0.8, 1]
metallic: 0.05
roughness: 0.72
albedo: "10000000000000000000000000000002"
normal: "00000000000000000000000000000000"
metallic_map: "00000000000000000000000000000000"
roughness_map: "00000000000000000000000000000000"
occlusion: "00000000000000000000000000000000"
```

`color` is linear RGB. The shader multiplies it by albedo sampled through
mesh UVs, with sRGB decoding controlled by the texture metadata. Map IDs are
optional and default to zero. Normal, metallic, roughness and occlusion maps
require linear textures. Normal uses tangent-space RGB with +Y. Metallic and
roughness factors multiply the corresponding map's red channel. The occlusion
map's red channel attenuates the ambient term. Missing scalar maps use white
and a missing normal map uses the mesh normal. A missing shared
material uses the inline Material when present and the default surface otherwise.
A missing assigned static model uses a pickable magenta box. An unassigned
model has no geometry. The stored IDs are kept in all these cases.

`AssetStore` owns the shared material and its typed texture references. Saving a material
replaces its YAML atomically, then publishes the new values to all instances using
that resource. Scene Save persists component values and assignments. Asset Save
persists the shared material independently of scene Undo.
