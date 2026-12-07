# Порт Well Sanctuary в Unreal Engine — спецификация

Цель: `adapters/unreal` с тем же поведением, что `adapters/roblox`: те же параметры (H, D, W), те же
ограничения (`constrain`), та же геометрия, панель со слайдерами, ракурсы камеры, авто-превью.
Движок: UE 5.8, проект `D:\Unreal Projects\Parametric\ParametricScene` (модуль `ParametricScene`).

Источник правды — `packages/core` и `packages/scene-well`. Их не меняем. Образец — `adapters/roblox`.

## 1. Как сцена попадает в Unreal — выбранный подход

**Генератор портируется на C++ один в один и работает в рантайме.** Адаптер вызывает `Build(P)` на каждое
изменение слайдера и перерисовывает сцену инстансами.

| Вариант | Почему нет / да |
| --- | --- |
| Предрасчёт JSON в Node, импорт в UE | Комбинаций 29×46×25 ≈ 33 000, живые слайдеры и превью невозможны |
| JS-движок в UE (Puerts / UnrealJS) | Сторонний плагин, сборка V8, риск на 5.8 |
| Python-скрипт редактора | Нет в рантайме (PIE / сборка), медленно на 3 000 деталей |
| **C++-порт ядра и сцены** | Живая перестройка за миллисекунды, работает и в редакторе, и в игре. Точность проверяется той же контрольной суммой, что у Roblox (README адаптера) |

Это тот же приём, что `sync.mjs` для Luau, только перевод ручной: TS → C++ построчно, с теми же именами
(в стиле UE: PascalCase, `CF.angles` → `FPSCFrame::Angles`, `e.sector` → `FPSEmitter::Sector`; Emitter возвращает индекс в `Prims`)
функций и порядком вызовов RNG. В шапке каждого файла — ссылка на исходный TS-файл. При правке сцены в TS
правится и C++ (parity-тест это ловит).

**Отрисовка — инстансы, не тысяча акторов.** 2 300–3 800 деталей и перестройка каждые 0.12 с — для
StaticMeshActor это слишком медленно. Один актор `APSSceneActor`, внутри по одному
`UInstancedStaticMeshComponent` на корзину (группа × форма × материал × декор), цвет — через
PerInstanceCustomData. Так же сделан веб-демо (`apps/web`, InstancedMesh по корзинам).

**Замер `Rebuild`** (автотест `ParametricScenes.Actor`, редактор без рендера, Development, повторная перестройка существующих корзин): до правок D120 (2720 деталей) 2.6 мс, D180 H64 W36 (3778) 3.5 мс; `DescribePart` на каждую деталь (строки имени корзины, меша, материала) занимал 1.2–1.7 мс, то есть 30–40 % этого времени. Теперь `DescribePart` вызывается один раз на корзину (ключ корзины определяет все строки), цвет считается на деталь (`PartColor`): 1.4 мс и 1.7 мс. Первая перестройка с созданием render-состояния (смена параметров, 12–23 мс) от этого почти не зависит. Генератор — около 1 мс.
Для того, кому нужны отдельные объекты, — редакторская команда **Bake**: превращает текущую сцену в
StaticMeshActor’ы (одна деталь = один актор). Маппинг «Part → StaticMeshActor» выполняется ею.

**Вся логика адаптера живёт в координатах Roblox.** Перевод в UE — одна функция на выходе (§3). Камера,
полёт, вращение, превью считаются в studs и Roblox-осях, как в `main.client.ts`, и конвертируются в
момент записи в компонент. Так поведение совпадает с образцом без пересчёта знаков углов.

## 2. Маппинг сущностей Roblox → Unreal

| Roblox (`adapter.ts`, `main.client.ts`) | Unreal |
| --- | --- |
| `Model "ParametricScene"` | `APSSceneActor` (метка `PS_WellSanctuary`) в уровне `L_WellSanctuary` |
| `Folder` на группу (Floor, Walls, Gates…) | Корзины ISM с префиксом группы; при Bake — папка Outliner `ParametricScene/<Group>` |
| `Part` block | инстанс `SM_PS_Cube` (единичный куб 100 см, пивот в центре) |
| `Part` cylinder (ось = локальная X) | инстанс `SM_PS_Cylinder` (100 см, ось вдоль локальной Y UE, см. §3) |
| `Part` ball / SpecialMesh Sphere (эллипсоид) | инстанс `SM_PS_Sphere` (диаметр 100 см), неравный масштаб = эллипсоид. Отличие: коллизия эллипсоида в UE — сфера со масштабом, в Roblox — блок (SpecialMesh); для decor не важно |
| template `arch-block`, `transom` (CSG Union) | `SM_PS_ArchBlock`, `SM_PS_Transom`, геометрия как в `apps/web/src/main.ts` (`archBlockGeometry`, `transomGeometry`), вершины уже в кадре ворот, масштаб 1 |
| `Part.Color` (sRGB) | PerInstanceCustomData[0..2] = цвет в **линейном** пространстве (sRGB → linear в C++) |
| `Enum.Material` (9 логических) | `MI_PS_<Material>` от `M_PS_Base`; `neon` → `M_PS_Neon` (unlit/emissive) |
| `decor` → CanCollide=false, без тени | корзина без коллизии, `CastShadow=false` |
| `CastShadow = !decor && max(size) > 2.5` | то же правило, порог 2.5 stud — отдельная корзина |
| `SpotLight` на невидимом якоре | `USpotLightComponent`: Outer = angle/2, AttenuationRadius = range×28, Intensity = brightness×`KSpot` (по умолчанию `KLightSpotDefault`) |
| `PointLight` | `UPointLightComponent`: AttenuationRadius = range×28, Intensity = brightness×`KLightPoint` |
| `Beam` (FaceCamera, прозрачность 1→0.8→0.74→0.92). **Расхождение:** в Roblox луч-плоскость всегда повёрнут к камере (FaceCamera), в UE — неподвижный конус, он выглядит одинаково с любой стороны | `SM_PS_BeamCone` (конус вдоль +X, длина 100 см, диаметр 100·0.3/0.92 у начала и 100 у конца: w0/w1 в сцене постоянно; актор: X = |to−from|·K/100, Y=Z = w1·K/100) + `M_PS_Beam` (additive, unlit, затухание по длине теми же ключами) |
| `Terrain` кольцо травы. Цвет (106, 127, 63) — **допущение** (в сцене цвета земли нет; это моё предположение о стандартном цвете травы Roblox Terrain, сверить со Studio; меняется в `GroundColor` актора) | `SM_PS_GroundRing` (кольцо inner..outer, глубина 12). inner = max(R, 90)+T+2.5 всегда 97.5, outer = 258 → меняется только высота `y`: двигаем компонент, не перестраиваем |
| `Workspace.CurrentCamera`, CameraType Scriptable | `ACineCameraActor` `PS_Camera`, им управляет `APSViewController` |
| `CameraType.Custom` (клавиша P) | `ASpectatorPawn` (создаётся при P, уничтожается при следующем полёте), стартует с текущей позиции камеры; вертикальный fov 70, горизонтальный пересчитывается из аспекта окна каждый тик |
| `ScreenGui` панель − / + | `WBP_PS_Panel` (UMG): заголовок, строка статистики, на каждый параметр — подпись, значение и **Slider** (min/max/step из `ParamDef`), кнопки − / + с шагом step×4 как в образце |
| `UserInputService` клавиши | Enhanced Input `IMC_PS`: 1 overview, 2 eye, 3 banner, T top, P свободная камера, V превью, R сброс, N гроза, L молния (T13) |
| `RenderStepped` | `Tick` контроллера |

Эффекты «storm» и «strike» в превью **выполняются** (T13, раздел 13): гроза включается/выключается, молнии бьют; в образце Roblox они пропускаются. Выход из превью возвращает грозу в состояние до превью.

## 3. Координаты

Roblox: правая система, Y вверх, единица stud. UE: левая, Z вверх, единица см. `K = 28` см/stud.

```
UE.X = −Rbx.Z · K      UE.Y = Rbx.X · K      UE.Z = Rbx.Y · K
```

Матрица `M = [[0,0,−1],[1,0,0],[0,1,0]]`, det = −1: это смена правой системы на левую, сцена **не**
зеркалится (взгляд Roblox вдоль −Z с правой рукой на +X = взгляд UE вдоль +X с правой рукой на +Y).

**Поворот детали.** Столбцы Roblox-поворота `c0 c1 c2` (Right, Up, Back; хранение row-major, `r[row*3+col]`).
Локальные оси UE берём так же, как мировые:
```
X_ue = M·(−c2)   Y_ue = M·c0   Z_ue = M·c1
```
(det = +1, настоящий поворот). `FMatrix(X_ue, Y_ue, Z_ue, Origin)` → `FQuat`.
**Масштаб** единичного меша 100 см: `(size.z, size.x, size.y) · K / 100`.
**Цилиндр:** ось Roblox — локальная X → в UE локальная Y. `SM_PS_Cylinder` делается с осью вдоль Y
(или к базовому мешу добавляется фиксированный поворот Z→Y — решает builder, итог проверяется тестом).
Диаметр = `min(size.y, size.z)` по обеим радиальным осям, длина = `size.x`.
**Шаблоны:** вершины из `archBlockGeometry/transomGeometry` переводятся той же `M·K`. Порядок обхода треугольников
**не разворачивается** (`bFlipTriangleWinding = false`): передняя грань UE — та, у которой нормаль движка `(v2−v0)×(v1−v0)`
смотрит наружу, а det(M) = −1 уже меняет ориентацию. Это измерено на `/Engine/BasicShapes/Cube` тестом `ParametricScenes.Assets`
(первоначальное предположение «развернуть» давало нормали внутрь).
**Свет:** направление `dir` → `M·dir`, `FRotationMatrix::MakeFromX`.
**Камера:** `eye/target/up` переводятся `M·K`. Roblox `FieldOfView` — **вертикальный** угол. CineCamera:
сенсор 16:9 (36 × 20.25 мм), `FocalLength = 20.25 / (2·tan(fov/2))` — вертикальный угол совпадает при любом окне, ЕСЛИ
камера держит соотношение 16:9 (`bConstrainAspectRatio`): по умолчанию CineCamera фиксирует горизонтальный угол. Компромисс: в окне не 16:9 будут поля (letterbox), а Roblox расширяет кадр по горизонтали. Вид `top`: up Roblox `(0,0,−1)` → UE `(1,0,0)`.

Всё это — в одном файле `PSConvert.h/.cpp` (`ToUE(Vec3)`, `ToUETransform(prim) → FTransform`,
`ToUEDir`, `FromUE` для обратной проверки). Другие файлы сами оси не переставляют.

## 4. Именование и структура папок

Префикс кода и ассетов — `PS` (Parametric Scenes). Имена латиницей, без `Part`, `Model`, `_1`, `.001`.

```
adapters/unreal/
  README.md                      — как собрать, связать с проектом, запустить, parity
  scripts/link_plugin.ps1        — junction <UE-проект>/Plugins/ParametricScenes → эта папка
  scripts/make_assets.ps1        — закрытый редактор → UnrealEditor-Cmd -run=PSMakeAssets (меши, материалы)
  test/expected.json             — эталоны из Node (checksum, счёт по группам, первые значения RNG, виды)
  Plugins/ParametricScenes/
    ParametricScenes.uplugin
    Source/ParametricScenesRuntime/
      Public|Private/Core/       — PSCFrame, PSRng, PSEmitter, PSScene (порт packages/core)
      Public|Private/Scenes/     — PSWellSanctuary (порт packages/scene-well)
      Public|Private/Adapter/    — PSConvert, APSSceneActor (ISM, свет, луч, земля); Public/Adapter/PSSceneActorChecks.h — проверки актора, общие для тестов Runtime и Editor
      Public|Private/View/       — APSViewController (виды, полёт, вращение, клавиши), FPSPreviewPlayer (PSPreview), APSGameMode / APSPlayerController (PSGameMode)
      Public|Private/UI/         — UPSPanelWidget (база для WBP_PS_Panel), FPSRebuildThrottle (PSRebuildThrottle.h)
      Public/Tests/              — PSTestUtil.h: поиск и разбор expected.json (общие для тестов обоих модулей)
      Private/Tests/             — Automation-тесты ParametricScenes.* (Parity.*, Actor, View, Preview, Panel, BakedGuard)
    Source/ParametricScenesEditor/ — только редакторное
      Private/Bake/              — PSBake: Bake / Unbake, консоль ps.Bake / ps.Unbake
      Private/Commandlets/       — PSMakeAssets: меши, материалы, WBP_PS_Panel, IA_PS_* / IMC_PS, уровень
      Private/Tests/             — Assets, Bake, BakeLevel, ActorLevel
    Content/Meshes  Materials  UI  Input  Maps  ps_assets.stamp
```

Плагин лежит в репозитории; в проект UE подключается junction’ом (`Plugins/ParametricScenes`). Модуль
проекта `ParametricScene` не трогаем.

Ассеты: `SM_PS_*`, `M_PS_*`, `MI_PS_<Material>`, `WBP_PS_Panel`, `IA_PS_*`, `IMC_PS`, `L_WellSanctuary`.
Компоненты ISM: `ISM_<Group>_<Shape>_<Material>[_Decor][_NoShadow]`. Акторы при Bake: `<Group>_<NNNN>`
(номер = индекс примитива в группе). C++: `FPSCFrame`, `FPSRng`, `FPSEmitter`, `FPSPrimitive`,
`FPSSceneOutput`, `APSSceneActor`, `APSViewController`, `UPSPanelWidget`.

Комментарий у каждой функции: что делает и какие значения в ней можно менять руками (порог тени,
`K`, `KSpot`/`KPoint`, задержка перестройки 0.12 с, шаг кнопок ×4 и т. п.). Константы-настройки адаптера (акторы,
камера, UI) — `UPROPERTY(EditAnywhere)`. Числа самой сцены (`PSWellSanctuary`) остаются `constexpr`, как в TS: их правка ломает parity.

## 5. Проверка parity с Roblox

Эталон — Node (`packages/core/test/checksum.ts`), он же сверяется с Luau. Уровни проверки:

1. **Контрольная сумма** (тест `ParametricScenes.Parity.Checksum`): те же 3 случая и та же формула,
   что в `checksum.ts`. Число деталей — точно; сумма — |Δ| ≤ 1e-3 (sin/cos C++ и V8 могут отличаться в
   последнем бите). Эталон из `adapters/roblox/README.md`:
   `D=120 H=44 W=22 parts=2720 sum=295610.598353`, `D=90 H=36 W=12 parts=2316 sum=248598.766116`,
   `D=180 H=64 W=36 parts=3778 sum=427865.105837`.
2. **Ядро** (`Parity.Rng`, `Parity.CFrame`): `hashKeys`, первые 8 значений `Rng.of("Tree",12)`,
   `CF.angles`, `CF.lookAt`, `Emitter.sector` против `test/expected.json`.
3. **По группам** (`Parity.Groups`): число деталей в каждой группе, `info`, свет, луч, земля — против `expected.json`.
   При расхождении суммы тест печатает первый отличающийся примитив (индекс, группа) — по нему и чинить.
4. **Конвертация** (`Parity.Convert`): для всех деталей `FromUE(ToUE(x)) == x` (1e-4) и для каждой
   формы мировые 8 углов бокса в UE = `M·K`·углы в Roblox. Так ловятся лишние смещения пивота — главная
   причина новых совпадающих граней.
5. **Виды и превью** (`Parity.Views`): 9 видов при параметрах по умолчанию дают eye/target/fov из
   `expected.json`; шаги превью — те же по числу и порядку.
6. **В уровне** (через unreal-mcp, делает builder): число инстансов = числу деталей; меши `SM_PS_*`
   имеют габарит ровно 100 см; нет инстансов с NaN. Визуальную сверку делает пользователь.

Совпадающие грани и пересечения: генератор уже разносит соседние грани (`altTop`, разная толщина
прутьев). Порт их не добавляет, если пройдены п. 1 и 4. Новые ассеты (шаблоны, кольцо земли, луч)
проверяются отдельно: грани шаблонов не совпадают с гранями соседних блоков ворот (сверка с web-демо).

Тесты запускает builder через `AutomationTestToolset` (unreal-mcp). ue-checker инструментов UE не имеет:
он проверяет код, отчёт builder’а и числа.

## 6. Сборка C++ и работа в уровне

- Новые классы/модули требуют полной сборки: `Build.bat ParametricSceneEditor Win64 Development` при
  закрытом редакторе, затем запуск редактора. Правки тел функций — Live Coding.
- В уровне и в редакторе UE одновременно работает **один** агент. Задачи без UE (порт C++) могут идти
  параллельно, но сборку запускает только тот, кто сейчас владеет редактором.
- Ассеты создаёт commandlet `PSMakeAssets` (модуль ParametricScenesEditor) при закрытом редакторе: повторяемо, из тех же
  формул, что PSConvert. Через unreal-mcp Python редактора не исполняется (только песочница), поэтому не скрипт `.py`.

## 7. Панель (T9) — принятые решения

- **Класс и ассет.** `UPSPanelWidget` (`Public|Private/UI/PSPanelWidget.*`) строит дерево UMG целиком в C++ (`BuildUI`: SizeBox > Border > CanvasPanel с абсолютными ячейками Roblox, числа в `PSPanelStyle`, см. §11;
  заголовок = `SceneDef.Title` капсом, строка «N parts · X ms[ · PREVIEW]», на параметр — подпись, значение, кнопки − / +, `UPSParamSlider`).
  `WBP_PS_Panel` создаёт командлет `PSMakeAssets` (`FKismetEditorUtilities::CreateBlueprint` + `UWidgetBlueprint`, родитель `UPSPanelWidget`, модуль
  Editor зависит от `UMGEditor`): это **пустой дочерний Blueprint**. Дерево не рисуется в дизайнере, зато цвета / ширина / `RebuildInterval` / `ButtonStepFactor`
  меняются в Class Defaults, а при желании UI можно доделать руками. Существующий ассет только перекомпилируется. Выбор класса (`APSPlayerController::ResolvePanelClass`): (1) **жёсткая ссылка**
  `APSViewController::PanelWidgetClass` (`TSubclassOf`, лежит в уровне; заполняет `PSMakeAssets` на шаге уровня только в пустое поле, ручной выбор не перезаписывается) — именно она тянет `WBP_PS_Panel` в cook,
  мягкий путь этого не делает; (2) мягкий `PanelClass` (`TSoftClassPtr`, грузится с диска: редактор / PIE); (3) нативный `UPSPanelWidget` с warning (UI тот же, но без Class Defaults Blueprint).
- **Значения.** Источник правды — сцена (`APSSceneActor::H/D/W`). Панель держит `Params`: клип в [min, max] -> `Constrain` сцены (W ≤ floor(2·(D/2 − 28.4)))
  **сразу при правке** (образец режет при перестройке; итог тот же, слайдеры не ждут 0.12 с) -> обновляются ВСЕ слайдеры и подписи. Кнопки: `Step × 4` (`ButtonStepFactor`).
  Слайдер: min/max/step из `ParamDef`, перетаскивание округляется до `Min + k·Step`. Во время превью правки пользователя игнорируются (как в образце); `SetParam`
  из кода (твин превью T10) не блокируется.
- **Троттлинг.** `FPSRebuildThrottle` (`UI/PSRebuildThrottle.h`): `dirty` + `lastBuild`, перестройка не чаще `RebuildInterval = PSPanel::DefaultRebuildInterval = 0.12 с`
  (строго `>`, как в образце), первая правка после паузы строится на следующем кадре, правки внутри интервала не теряются: перестройка берёт ТЕКУЩИЕ значения
  (leading + trailing). Время передаётся в `TickRebuild(Now)`, тест подставляет своё. Перестройка = `Scene->H/D/W = Params; Scene->Rebuild()`; внутри один вызов
  делает `ClearInstances + AddInstances` по корзинам (сцена заменяется за один кадр, пустого кадра нет). X ms = `Scene->LastRebuildMs` (Constrain + Build + корзины + свет).
- **R (Reset).** `APSViewController::ResetParams` после перестройки шлёт `OnParamsReset`; панель делает `SyncFromScene` (значения и слайдеры). Флаг PREVIEW — `Controller->bPreviewing`.
- **Показ и ввод.** `APSPlayerController::BeginPlay` -> `ShowPanel` (`AddToPlayerScreen`, позиция 16,16). Режим `FInputModeGameAndUI` (без блокировки мыши, курсор виден): мышь на
  слайдерах и клавиши 1/2/3/T/P/V/R работают одновременно. Слайдеры и кнопки **не фокусируемые** (`IsFocusable = false`), иначе после клика клавиши уходили бы в Slate.
- **Конфликт со свободной камерой (P).** Мышь крутит камеру, поэтому при P (`OnCameraMode(false)`) курсор скрывается, режим `GameOnly`, панель остаётся видимой, но не принимает
  клики (`HitTestInvisible`). Любой вид 1/2/3/T возвращает сценарную камеру, курсор и `GameAndUI` (`OnCameraMode(true)`).
- **Тесты.** `ParametricScenes.Panel` (вне PIE): слайдеры/min/max/step, Constrain W (36 -> 33 при D = 90), троттлинг на подставленном времени
  (1 немедленная + 1 отложенная на три правки, побеждает последнее значение), шаги кнопок, PREVIEW, R, текст статистики. Не проверено автоматически: клики мышью в PIE.
- **Ассеты и повторные запуски.** `PSMakeAssets` пересоздаёт меши и материалы только если изменились исходники генератора (MD5 командлета, `PSConvert`,
  `PSWellSanctuary` против `Content/ps_assets.stamp`) или файла нет; иначе повторный запуск не меняет бинарники. Ключи `make_assets.ps1`: `-ForceAssets` (всегда),
  `-WriteStamp` (только записать подпись после правки, не меняющей ассеты). Уровень сохраняется только при реальном добавлении акторов; ошибка компиляции WBP (`BS_Error`) считается ошибкой.
- **Эхо слайдера.** `USlider::SetValue` вызывает `OnValueChanged`; `RefreshWidgets` поднимает `bSyncing`, и `UserSetSlider` это эхо игнорирует (иначе программное значение снапилось бы и ставило dirty).
- **Осознанно оставлено.** R (`ResetParams`) делает одну перестройку на нажатие без троттла (это не поток слайдера), а `SetCastShadows` у прожектора берётся из сцены как есть (тени спота включены по данным сцены, не по бюджету).
- **Запечённая сцена.** При `bBaked` панель неактивна: слайдеры и кнопки `SetIsEnabled(false)`, правки (`StepParam`, `UserSetSlider`) игнорируются, `TickRebuild` не перестраивает и сбрасывает dirty, в статистике «N parts · X ms · BAKED» (вместо PREVIEW). После Unbake всё включается снова (см. §9).

## 8. Авто-превью (T10) — принятые решения

Образец: `runPreview` / `tweenParam` / `togglePreview` в `adapters/roblox/src/client/main.client.ts`. Скрипт — `FPSSceneDef::Preview` (то же, что `scene.preview`; сверен с expected.json тестом Parity.Views).

- **Классы.** `FPSPreviewPlayer` (`View/PSPreview.h/.cpp`) — чистая логика без движка и без часов: `Begin(steps, defaults)`, `Advance(Dt, OutActions)`, `Stop()`. Время передаётся параметром, тесты гонят цикл без ожидания.
  Контроллер `APSViewController` владеет плеером: `StartPreview / StopPreview / TogglePreview`, `Update(Dt)` = `AdvancePreview(Dt)` + `Step(Dt)` (Tick зовёт `Update`).
- **Шаги.** `view`: `FlyTo(view, dur)` и `Spin = spin ?? 0` (спин действует после полёта, как в образце); `param`: tween `P[key]` от текущего значения к `to` за `dur`, идёт параллельно скрипту, тот же ключ заменяет старый tween;
  `wait`: скрипт стоит `dur`; `toggle` (storm) и `strike` с T13 **выполняются**: без скриптового времени, но дают действие контроллеру (`PSPreviewConst::IsEffect`; `FPSPreviewAction.Kind/Key/bOn`), контроллер зовёт `APSStormActor::SetStorm(on)` / `Strike()` (кроме `ps.Preview sim`, см. ниже). После последнего шага цикл начинается заново сразу. Длина цикла = сумма `wait` (`LoopLength`).
- **Ease.** Тот же `APSViewController::Ease`, что у полётов: `t<0.5 ? 4t³ : 1-(-2t+2)³/2`; `tween = from + (to-from)*ease(clamp((now-t0)/dur,0,1))`, на `t>=1` tween снимается. Длительности — из скрипта, не пересчитываются.
- **Время шагов.** Шаг выполняется в точное скриптовое время (`WaitUntil` накапливает `dur`, дрейфа нет), tween-ы доводятся до этого момента; полёт стартует с запасом `Lead` (под-кадровая точность). Результат не зависит от dt.
- **Перестройка.** Значения tween → `H/D/W` сцены через `FPSRebuildThrottle` контроллера (`PreviewRebuildInterval = 0.12`, строго `>`, leading+trailing) → `Scene->Rebuild()` (constrain режет W) → обрезанное W пишется обратно в плеер (в образце `constrain(P)` меняет `P` на месте) → `OnParamsChanged` → панель делает `SyncFromScene` (слайдеры, подписи). Панель во время превью свой троттлинг гасит.
- **Старт.** Как в образце: если контроллер ещё не стартовал (нет игрока), `StartPreview` ничего не делает (warning), `bPreviewing` не ставится. `H/D/W = defaults` (также в свойствах сцены, чтобы первый `shotOf` видел значения по умолчанию), spin 0, `bPreviewing = true`, «PREVIEW» в статистике.
- **Выход (V; других клавиш, прерывающих превью, в образце нет — 1/2/3/T/P/R при превью игнорируются).** tween-ы сброшены, spin 0, каждый параметр `floor(v/step + 0.5)*step` (как Luau `math.round`) с шагом `PreviewRoundStep = 1` (образец: `math.round`, **не** шаг `ParamDef`; D при шаге 2 может стать нечётным — как в образце),
  затем `Constrain` сцены (в образце он срабатывает при перестройке; здесь сразу, итог тот же), значения → свойства сцены, перестройка через тот же троттлинг (не позже чем через 0.12 с), камера → `PreviewExitView = overview` (`DefaultFlyDuration`, цель считается по округлённым значениям), `bPreviewing = false`.
- **Блокировки.** Клавиши 1/2/3/T/P/R и правки панели (`StepParam`, `UserSetSlider`) игнорируются при `bPreviewing`; V работает всегда.
- **Консоль** (только game/PIE-мир, редакторный мир не трогается): `ps.Preview [on|off|toggle|status|sim <секунд> [dt]]`. Без аргументов = V. `sim` включает превью, гонит `Update(dt)` (по умолчанию 1/60) на `<секунд>` виртуального времени без ожидания, печатает шаги `индекс@время` (строками по 20), число шагов троттлинга и лимит, число реальных перестроек,
  выключает превью и печатает итог выхода и время выполнения. Без секунд = длина цикла + 1. Чтобы 128 с не значили сотни синхронных `Rebuild`, в sim реальную перестройку делает только каждый 8-й шаг троттлинга (`PreviewRebuildStride`);
  остальные шаги троттлинга (0.12 с, строго `>`, счёт тот же) только применяют constrain и пишут значения. Выход всегда делает реальную перестройку. Числа sim — именованные константы `kSim*`.
  Шаги `toggle storm` / `strike` в sim только попадают в журнал шагов (`bPreviewDrivesStorm = false`): виртуальное время не включает настоящую грозу и не тратит поток случайных чисел молний `PS_Storm`; на выходе sim состояние грозы не трогается.
- **Настройки (UPROPERTY, категория PS|Preview):** `PreviewRoundStep`, `PreviewRebuildInterval`, `PreviewExitView`. Числа образца — константы `PSPreviewConst` (`ExitRoundStep`, `IsEffect` — шаги-эффекты).
- **Тест** `ParametricScenes.Preview`: последовательность 2 циклов = expected.json (все шаги, storm/strike тоже) по индексам и временам, действия полёта (view, dur, spin) и эффектов (toggle key/on, strike — в свои времена), tween на контрольных t против формулы, замена tween, независимость от dt, замыкание цикла (параметры = defaults), выход (округление, constrain D 90.4/W 36.2 → 90/33, spin 0, overview, панель, нет PREVIEW),
  зазор между перестройками > 0.12 с и число ≤ floor(T/0.12)+1. Не проверено автоматически: нажатие V мышью/клавиатурой в PIE (проверяется `ps.Preview`).

## 9. Bake (T11) — принятые решения

Код: `Source/ParametricScenesEditor/Private/Bake/PSBake.h/.cpp` (редакторный модуль; Runtime не знает про Editor), тесты `Tests/PSBakeTests.cpp`.

- **Что делает.** `PSBake::Bake(Scene)`: заново строит сцену из `H/D/W` актора (Constrain → Build, как `Rebuild`), в одной транзакции (`FScopedTransaction`, один Ctrl+Z) удаляет прежние bake-акторы этого источника и создаёт новые.
  Одна деталь = один `AStaticMeshActor` (Static), порядок = порядок примитивов; ярлык (label) `<Group>_<NNNN>` (с 0001 внутри группы), папка Outliner `ParametricScene/<Group>`. Имя объекта запрашивается тем же; если его ещё держит удалённый (для undo) актор, движок добавляет суффикс. Эталон — label.
  Трансформ = `ToUETransform(prim) * Transform(исходного актора)`; меш/материал/тень/коллизия/цвет — из `APSSceneActor::DescribePart` (одна функция на ISM-корзины и Bake: тень `!decor && max(size) > ShadowMinSize`, decor = без коллизии и тени, остальное BlockAll + QueryAndPhysics). Тест сверяет КАЖДУЮ деталь с инстансом ISM.
- **Цвет.** `M_PS_Base`/`M_PS_Neon` читали цвет только из `PerInstanceCustomData`; у не-инстанса он = значению по умолчанию. Выбрано CustomPrimitiveData без MID на актор: узел `PerInstanceCustomData3Vector` получил вход `DefaultValue` = `VectorParameter "BakeColor"` (`bUseCustomPrimitiveData`, индекс 0, дефолт серый). Для ISM ничего не меняется (данные инстанса главнее); у bake-актора `SetDefaultCustomPrimitiveDataVector4(0, линейный RGB, 1)`.
  Правка в `PSMakeAssetsCommandlet.cpp` (`InstanceColor`) сменила штамп; перегенерированы только `M_PS_Base` и `M_PS_Neon` (родитель тот же путь, поэтому `MI_PS_*`, `M_PS_Beam`, меши и `WBP_PS_Panel` возвращены из git как неизменные по смыслу; штамп дописан `make_assets.ps1 -WriteStamp`). Индекс CPD — одна константа `APSSceneActor::BakeColorPrimitiveIndex` (commandlet, Bake, тест).
- **Свет, луч, земля.** Отдельные акторы в `ParametricScene/FX`: `Light_0001..` (`ASpotLight`/`APointLight`, значения как в `SyncLights`, Movable), `Beam_0001` (`AStaticMeshActor` + `SM_PS_BeamCone`, один `MID` от `M_PS_Beam` с `BeamColor`, без коллизии и тени), `Ground_0001` (`SM_PS_GroundRing` + `MI_PS_Grass`, цвет через CPD = `GroundColor`, коллизия как у ISM-кольца). Учитываются флаги `bShowLights/Beam/Ground`.
  Z-fighting: трансформ кольца равен ISM (верх = `ground.Y·K − kGroundSinkCm`, §10; внутренний радиус 97.5 > R+T); тест по углам ориентированных боксов проверяет, что Floor/Walls/Well/Hoist/Walkway не заходят в объём кольца и грани Gates не лежат в плоскости его верха.
- **Исходный актор.** Не удаляется: `bBaked = true`, `bAutoRebuild = false` (прежнее значение в `bAutoRebuildBeforeBake`), скрыт в игре (`bHidden`) и в редакторе (`SetIsTemporarilyHiddenInEditor`), коллизия актора выключена. ISM-компоненты transient: после сохранения и перезагрузки уровня у источника нет инстансов, дубля картинки нет. `Unbake` возвращает всё и перестраивает ISM БЕЗУСЛОВНО (также при `bAutoRebuild = false`, из текущих H/D/W; сам `bAutoRebuild` возвращается как был). Тест: Bake с `bAutoRebuild = false`, H/D/W поменяны при запекании, после Unbake инстансов столько, сколько деталей в новых H/D/W.
- **Запечённый источник (`bBaked`).** Картинка — bake-акторы, поэтому источник не рисуется заново: `Rebuild()` и `Rebuild(Params)` ранний return с warning (H/D/W, ISM, статистика не меняются); `OnConstruction` и `BeginPlay` при `bBaked` ничего не строят; клавиша R (`ResetParams`) и V / `ps.Preview` (`StartPreview`, `TogglePreview`) не запускаются и пишут warning; панель неактивна (§7). Тест `ParametricScenes.BakedGuard`.
- **Standalone / cooked.** В упакованной игре `OnConstruction` размещённого актора не выполняется, а ISM-компоненты transient, поэтому сцена строится ещё и в `APSSceneActor::BeginPlay`: если `!bBaked && bAutoRebuild` и корзин нет — один `Rebuild()`. В PIE / редакторе корзины уже есть, и ничего не происходит. Панель в cook попадает через жёсткую ссылку `APSViewController::PanelWidgetClass` (§7).
- **Повторный Bake.** Теги `PS_Baked` и `PS_BakeSrc:<имя актора-источника>`; новый Bake удаляет все с этим тегом (в той же транзакции) и создаёт заново, дублей нет.
- **Вызов.** (1) Кнопки `Bake` / `Unbake` в Details актора (`UFUNCTION(CallInEditor)` на `APSSceneActor`; тело вызывает статический делегат `BakeHook()/UnbakeHook()`, который связывает редакторный модуль при старте, поэтому Editor-код в Runtime не тянется). (2) Консоль `ps.Bake` / `ps.Unbake` (выбранный `APSSceneActor`, иначе единственный в мире редактора). У MCP нет вызова консоли или UFUNCTION, поэтому проверка идёт автотестом `ParametricScenes.BakeLevel` (`GEngine->Exec("ps.Bake")` на открытом L_WellSanctuary, уровень не сохраняется).
- **Тесты.** `ParametricScenes.Bake` (временный мир EditorPreview): 2720 акторов + 4 FX при умолчаниях; счёт по 12 группам = expected.json; ярлыки, папки, теги; трансформ, меш, материал, коллизия, тень, цвет каждой детали = ISM; свет/луч/земля = рантайм-компоненты; кольцо без клиппинга; повторный Bake при D180 H64 W36 (3778 + 4, заменено 2724, дублей нет) и ещё раз; undo/redo; Unbake; материалы читают CPD. `ParametricScenes.BakeLevel`: консоль в реальном уровне.
- **Время** (Editor, Development): Bake 2720 деталей + 4 FX ≈ 1.2 с в чистом мире, ≈ 2.2 с с заменой старых; 3778 деталей с заменой ≈ 2.8–3.2 с; Unbake ≈ 1–1.7 с.
- **Не проверено.** Цвет CPD в рендере глазами (проверены данные, граф материала, компиляция без ошибок); сохранение уровня с bake-актором и MID луча (не сохраняется по условию задачи); Ctrl+Z из интерфейса (undo проверен через `GEditor->UndoTransaction`).
- **Уточнения после ревью.**
  - Один источник правил: `APSSceneActor::Rebuild` (ISM) тоже берёт меш, материал, тень, имя корзины и цвет из `DescribePart`.
  - Ошибка спавна в середине Bake: `FScopedTransaction::Cancel` откатывает всё созданное и удалённое, `Bake` возвращает `bOk = false` и текст. Не найденный `M_PS_Beam` (при видимом луче) или любой ассет — ошибка до начала, ничего не меняется.
  - `Unbake` без `bBaked` ничего не делает (возвращает ошибку, warning в логе). Прежняя коллизия источника сохраняется в `bActorCollisionBeforeBake` и возвращается, как `bAutoRebuildBeforeBake`.
  - Источник с неравномерным масштабом: Bake работает, но пишет Warning (один `FTransform` не хранит перекос повёрнутой детали под неравномерным масштабом родителя, ISM его рисует). Поворот и равномерный масштаб проверены тестом (x1.5, допуск 1e-2 см), неравномерный — нет.
  - Папки: при одном `APSSceneActor` в мире `ParametricScene/<Group>` и `ParametricScene/FX`; при нескольких — `ParametricScene/<имя источника>/<Group>`. Метки `<Group>_<NNNN>` считаются на источник и между источниками могут повторяться, различает тег `PS_BakeSrc:<имя>`.
  - После перезагрузки уровня запечённый источник остаётся скрытым: `bHidden` и флаг коллизии сохраняются, а `OnConstruction` при `bBaked` снова ставит скрытие в редакторе (оно не сохраняется) и не перестраивает ISM.
  - `ParametricScenes.BakeLevel` не теряет работу пользователя: если открыт L_WellSanctuary, берётся текущий мир; если открыт любой уровень с несохранёнными правками (кроме одноразового `/Temp/Untitled*`), тест пропускается с warning и ничего не загружает. `Unbake` и исходный dirty-флаг восстанавливаются на любом выходе (`ON_SCOPE_EXIT`).
  - `FindExpectedJsonPath` / `LoadExpectedJson` теперь в `Public/Tests/PSTestUtil.h`; `PrivateIncludePaths` из Build.cs редактора убран. Числа тестов (2720, 3778, 4 FX, 12 групп) — константы `constexpr` в `PSBakeTests.cpp`; `CheckParts` проверяет, что сравнено ровно столько деталей, сколько в сцене.
  - Известное: после `Unbake` в Outliner остаются пустые папки `ParametricScene/...` (в уровень не сохраняются, пока в них нет акторов).

## 10. Z-fighting горизонтальных граней (после T12) — принятые решения

Код: `PSConvert.h` (`kGroundSinkCm`, `ToUEGroundRing`), `Adapter/PSLayers.h/.cpp`, тест `ParametricScenes.ZFight` (`Tests/PSZFightTests.cpp`).

- **Симптом.** Из PIE издалека (overview / top) мерцает полоса земли за внешней стеной по всему кольцу леса; вблизи мерцания нет.
- **Диагностика** (D = 90 / 120 / 180, H44 W22, мировые UE-координаты, пары видимых верхних граней блоков/вертикальных цилиндров, перекрывающихся в плане; «видимая» = центр перекрытия не под более высокой гранью):

  | Тип пары | зазор 0 см | зазор < 1 см | зазор < 2 см |
  | --- | --- | --- | --- |
  | `Forest` плита ~ кольцо травы `GroundRing` | 33 / 36 / 74 | 33 / 36 / 74 | +53 / +84 / +128 |
  | `Walls` ~ `Walls` | 0 / 0 / 0 | 0 / 1 / 0 (зазор 0.035 см, 564 см²) | 0 / 1 / 0 |
  | все пары вместе, включая закрытые сверху (`Gates`, `Walls`, `Well`, `Floor`~`Well`) | 215 / 234 / 313 (видимых 33 / 36 / 74) | 215 / 235 / 313 (видимых 33 / 37 / 74) | 1093 / 1513 / 2712 (видимых 799 / 1199 / 2353) |

  Все остальные точные совпадения лежат под более высокой деталью (не видны). Пары плит `Forest`~`Forest` и `Floor`~`Floor` с зазором 1.68 / 3.36 см (0.06 / 0.12 stud) — это умышленные «слои» генератора (`altTop`), на расстоянии, по оценке (глубина UE5 — float с reversed-Z, относительный шаг порядка 1e-7, то есть доли сантиметра на 100 м; глазами не проверено), не мерцают.
  Пары с противоположными нормалями (низ одной на верх другой): 599 / 767 / 798 — это стыки стопок стен (кладка), все материалы односторонние, back-face culling, мерцать нечему. Near clip: `GNearClippingPlane` = 10 см (дефолт движка), ни `PS_Camera` (CineCamera без `bOverride_CustomNearClippingPlane`), ни свободная камера его не меняют; точность глубины при этом достаточная, причина не в нём.
- **Причина.** Не ошибка масштаба/пивота: так задумано генератором. Каждая вторая плита леса имеет `altTop = 0` (`packages/scene-well/src/index.ts`, `Forest`: верх = `Ht + altTop`), т.е. верх ровно на `ground.y`. В Roblox земля — `Terrain` (`paintGround`, `FillCylinder`), у которого с частями нет Z-конфликта; в Unreal земля — меш `SM_PS_GroundRing` с верхом в `ground.Y·K`, и плиты лежат ровно в его плоскости (одинаковые Z у двух мешей из разных ISM/треугольников дают мерцание, заметное на расстоянии). Единственная пара внутри самой сцены (две верхушки стены с разницей 0.0013 stud) — случайность генератора.
- **Решение (только адаптер).**
  1. Кольцо травы опущено на `PSConvert::kGroundSinkCm = 11.2 см` (0.4 stud) под `ground.Y` (`SyncGround` и Bake через `PSConvert::ToUEGroundRing`). Это единственный слой, который лежал в плоскости других граней; плиты и детали не двигаются, поэтому не появляется ни одного нового пересечения по объёму и не «висит» ни одна деталь. Величина: ≥ 4.2 см (шаг слоёв пола 0.15 stud из правил Roblox-карт) и не совпадает с гранями рядом с плоскостью кольца: низ самой низкой плиты `ground.Y − 0.12 stud`, верх крыши тоннеля ворот `ground.Y − 0.25 stud` (ровно такая грань есть при D=180 H=64: вариант 7 см давал совпадение), низ его земляной шапки `ground.Y − 0.55 stud`; 0.4 stud — 4.2 см от двух последних и 7.8 см от первой. Самые низкие плиты, раньше спрятанные под кольцом, теперь видны (кольцо — только базовый цвет).
  2. `PSLayers::ComputeTopRaise` — страховка для видимых пар граней ближе `kMinGapCm = 1 см` (в сцене такая одна, при D=120): верхняя из пары растёт вверх до зазора `kLayerStepCm = 4.2 см` (низ детали остаётся, размер по вертикальной оси и центр меняются), пары под более высокой деталью не трогаются. `PSLayers::ToUETransforms` — единая функция для ISM (`Rebuild`) и Bake, поэтому Bake == ISM. Стоимость 1–3.5 мс на перестройку (поиск только среди граней с близкой высотой).
  - Не выбрано: поднимать плиты леса на шаг (пришлось бы поднимать всё, что стоит на них, иначе появляются пересечения по объёму и «утопленные» объекты); Pixel Depth Offset / WPO в материале (отдельный канал custom data и пересборка ассетов, цена на каждом пикселе).
- **Расхождение с Roblox.** Кольцо травы ниже `ground.y` на 11.2 см; у части деталей при D=120 верх выше на ≈ 4.2 см. Выход `Build(P)` и контрольные суммы (Roblox-оси) не меняются, parity-тесты зелёные.
- **Тест `ParametricScenes.ZFight`** (D = 90 / 120 / 180): видимых пар граней с зазором < 1 см после правки 0 (до правки > 0, детектор проверяет сам себя), новых пересечений блоков по объёму 0 (4744 / 5468 / 7838 до и после), кольцо на `kGroundSinkCm` ниже. В лог пишутся пары при 0.001 / 1 / 2 / 4.2 см, противоположные нормали, площадь пересечения поверхностей патчей-эллипсоидов и near clip.
- **Тесты `Ends` и `Touch`** (`Tests/PSTouchTests.cpp`): концы цилиндров и наклонных брусьев = Roblox-концы × M·K (1e-2 см), все касания ≤ 0.01 stud из Roblox сохраняются в UE. Висящие концы Hoist/Walkway (parity.md) — из генератора; опоры к ним добавляет адаптер, см. §12.
- **Не проверено.** Глазами в PIE (overview/top). Пересечения верхов эллипсоидов-патчей друг с другом — это пересечение поверхностей кривой (не копланарность), их суммарная площадь, где две поверхности ближе 1 см по высоте, 22–28 м² на сцену (грубая оценка с шагом 20 см, 135–155 пар), оставлено как есть: полностью убрать пересечения поверхностей нельзя.

## 11. Правки после проверки в PIE (панель, луч, рывки превью) — приняты решения

- **Панель как в Roblox.** Раскладка `UPSPanelWidget` теперь — `CanvasPanel` с абсолютными ячейками из `main.client.ts`: панель 300 x (64 + n·44) в (16, 16), фон (23,27,28) alpha 0.92,
  скругление 8; заголовок (14, 8) 24 высотой, статистика (14, 32) 20, строка i на y = 60 + 44·i: подпись (14, 150x32), значение (166, 50x32, слева), кнопки − / + (218 и 256, 32x32, скругление 8,
  без рамки). Все числа — в одном месте, `namespace PSPanelStyle` (`Public/UI/PSPanelWidget.h`), цвета — свойства виджета. **Расхождения:** (1) шрифт — Roboto Regular / Bold вместо Gotham / GothamBold
  (ближайший встроенный); (2) размеры шрифта: TextSize Roblox в пикселях, в Slate `Font.Size` — пункты при 96 dpi, поэтому `PSPanelStyle::FontSize(px) = px · 0.75` (раньше числа Roblox шли как
  есть — текст был на треть крупнее, отсюда налезание «Courtyard diameter» на значение); (3) слайдер — наше дополнение, тонкая линия 2 и кружок 8 в промежутке 12 между строками (шаг строк
  44 не меняется); (4) 1 пиксель Roblox = 1 единица Slate при DPI-масштабе 1 (на 1080p это так; UE масштабирует по DPI-кривой проекта). **Подпись и значение не налезают:** каждая подпись в
  ячейке с обрезкой (`ClipToBounds`), текст с `Ellipsis`, у значения своя колонка 50.
- **Луч.** Числа совпадают с образцом: from = spotPos + sd·0.3·slen, to = (0, 0.5, 0), длина 0.7·slen = 105.9 стад. при умолчаниях, w1 = (wr+5)·2·0.92, K = 28, пивот меша в начале, масштаб
  X = |to−from|·K/100 — ошибки длины / пивота / K / ground sink нет. Видимый обрыв давали две вещи: торец конуса — кольцо, перпендикулярное наклонному (~46°) лучу, и его верхняя половина
  висит в воздухе до ~10 стад. над полом (в Roblox лента FaceCamera к концу почти прозрачна, 0.92), плюс жёсткая кромка силуэта. **Сделано:**
  (1) Конус длиннее на `APSSceneActor::kBeamExtendFraction = 0.10` вдоль той же оси (начало на месте, конец уходит за `to`; одна константа для ISM и Bake; 0 = ровно как в Roblox).
  **Почему 0.10, а не 0.15:** конец оси при 0.15 уходит на ~11 стад. ниже `to` (z = −10.9 при H = 44, −14.9 при H = 64). При D = 120 он ещё внутри колодца, но при D = 180 (и W 18 / 22) выходит
  за стенку колодца и висит под плитой двора (низ плиты z = −0.6 стад.) — виден снизу. Тест `ParametricScenes.BeamTail` (сетка H 44/64 × D 90/120/180 × W 18/22/36, ось хвоста: точка скрыта в твёрдом,
  либо под ней что-то лежит, иначе «висит») бисекцией находит наибольшую допустимую долю на каждой точке; минимум по сетке 0.103 (D = 180, W = 18; при 0.15 — 18 висящих точек оси из 306), поэтому 0.10
  (конец оси на 7.6 стад. ниже `to` при H = 44, 10.3 при H = 64). Широкое торцевое кольцо (радиус 13–21 стад.) заходит под пол и при 0 (в Roblox лента тоже, но пол закрывает её сверху) — оно только
  считается и пишется в лог; сверху его не видно, снизу виден хвост со сходом в 0.
  (2) Кривая прозрачности `M_PS_Beam` — те же ключи Roblox, сжатые на длину хвоста: u' = u/1.10, непрозрачность 0 → 0.2 (u' .227) → 0.26 (u' .773) → **0.08 (u' .909, конец луча Roblox)**, дальше хвост
  гаснет от 0.08 до 0 в u' = 1 (ключи считаются из `kBeamExtendFraction` в командлете, после смены константы запустить `make_assets.ps1`). Участок, который есть в Roblox, получает ровно его
  непрозрачности; раньше на конце Roblox было 0.26 (ошибка, исправлено).
  (3) Мягкая кромка — вместо FaceCamera: opacity · |dot(PixelNormalWS, CameraVector)|^`EdgeFadePower` (параметр материала, по умолчанию 1.5; 0 = жёсткая кромка). Меш не менялся. Правка
  `PSMakeAssetsCommandlet.cpp` сменила штамп; `make_assets.ps1` (без `-ForceLevel`) перегенерировал всё, изменённым по смыслу оставлен только `M_PS_Beam`, остальное возвращено из git.
- **Рывки превью.** Замер `ps.Preview perf <секунд> [flight] [quit]` (реальное время кадров, перестроек и потоков; в `-game` без редактора). Причина — гипотеза (a): каждая перестройка (0.12 с) делала
  `ClearInstances` + `AddInstances` + `MarkRenderStateDirty` на каждой корзине, т. е. пересоздавала render state и физику 2700 инстансов (генератор — всего ~1.6 мс из ~24). Теперь существующая
  корзина обновляется на месте (`UpdateBucketInPlace`): первые min(старых, новых) инстансов получают новый transform / цвет только если они отличаются от записанных в прошлый раз (кэш
  `BucketCache`), подряд идущие изменённые — одним `BatchUpdateInstancesTransforms`, лишние в хвосте удаляются, недостающие добавляются; render state не пересоздаётся. Счётчики
  `LastInstancesMoved / Added / Removed`, `LastApplyMs`, `LastFxMs`. Результат равен полной перестройке (тест `ParametricScenes.Incremental`, 20055 инстансов). Гипотеза (b): контроллер и
  `PlayerController` оба в `TG_PrePhysics` без порядка → камера иногда на кадр позади; теперь `PC->AddTickPrerequisiteActor(this)` в Start (контроллер камеры тикает первым; группа тика остаётся по умолчанию `TG_PrePhysics`, отдельно её не задаём) и `RemoveTickPrerequisiteActor` в `EndPlay`. Гипотеза (c): в конфигах проекта нет `t.MaxFPS` / Smooth Frame Rate (в `BaseEngine.ini` `bSmoothFrameRate=false`), `FrameRateLimit=0`; «Use Less CPU when in
  Background» действует только у окна не в фокусе — настройки проекта не менялись. Заметно тяжёлое в проекте (не трогалось): Lumen GI, Virtual Shadow Maps, Ray Tracing, Substrate.
- **Допуски и границы обновления на месте.** Инстанс считается неизменным, если перенос отличается меньше чем на 1e-3 см (10 мкм), поворот — меньше чем на 1e-5 рад (угол между кватернионами),
  масштаб — меньше чем на 1e-5 (`kMoveToleranceCm / kRotToleranceRad / kScaleTolerance`, каждый в своих единицах). Кэш `BucketCache` обновляется только для реально записанных в движок инстансов,
  поэтому сдвиг ниже допуска не копится за много перестроек. `bMarkRenderStateDirty = false` в `BatchUpdateInstancesTransforms` / `SetCustomData` оставлен: физические тела инстансов движок
  обновляет сам (`UpdateInstanceBodyTransform`, проверено трассировкой в `ParametricScenes.ActorLevel` после трёх обновлений на месте), а вот хранимые bounds компонента остаются старыми (тест `Incremental`
  нашёл это: culling использовал бы размер до перестройки) — поэтому после обновления корзины вызываются `UpdateBounds()` + `MarkRenderTransformDirty()` (обновление трансформа примитива,
  не пересоздание render state). Цена: ~0.7 мс на перестройку.
- **Цифры (-game, 1280x720, 20 с превью, 2720 инстансов).** До: кадр avg 9.38 мс (107 fps), p99 36.9, max 55.1, кадров > 33 мс — 48, > 50 мс — 5; перестройка avg 23.6 / max 45.5 мс (133 шт.).
  После (с обновлением bounds): avg 6.01 мс (166 fps), p99 19.6, max 25.6, кадров > 33 мс — 0; перестройка avg 11.6 / max 20.3 (генератор 1.7, слой анти-z-fight 3.8, обновление инстансов 5.6).
  Без перестроек (только полёт): avg 4.87 мс (205 fps), p99 6.3, max 7.5.

## 12. Опоры к висящим деталям (`PSFixups`) — приняты решения

- **Что.** Генератор оставляет свободные концы: два цилиндра Hoist (низ в 1.25 stud от ближайшей детали, верх в 0.30 от перекладины) и две наклонные планки Walkway (верх в воздухе, 2.15 / 3.28 до стены; низ в 0.30 над перекладиной). Roblox и `packages/*` не меняются; адаптер UE после `Build` дописывает короткие деревянные детали (`Adapter/PSFixups.h/.cpp`).
- **Поиск по признакам, без индексов.** Брус = блок/цилиндр группы Hoist или Walkway, материал wood*, длинная сторона ≥ 3 stud и ≥ 3× следующей, ось наклонена на 20–76° от горизонтали (`kTiltMin/kTiltMax` 0.34 / 0.97 рад). Конец «висит», если точка оси дальше `kSeatTol` = 0.01 stud от бокса любой другой детали. Работает при любых H/D/W из `ParamDef`.
- **Опоры (группа та же, что у бруса; имена `Fixup*`).** Низ цилиндра Hoist — горизонтальная планка woodDark 0.6 × 0.6 до ближайшей вертикальной стойки (`FixupHoistBar`, врезка 0.12); верх цилиндра — пластина wood 1.3 × 0.7 на перекладине, оси по брусу (`FixupHoistCleat`); верх планки Walkway — стяжка woodDark 0.5 × 0.6 лучом назад к первому блоку Walls (`FixupWalkwayTie`, ≤ 10 stud, врезка 0.3); низ планки — пластина wood (`FixupWalkwayFoot`, тот же алгоритм, что у пластины Hoist). Все числа — именованные константы в `PSFixups.cpp`. На сетке тестов добавляется 8 деталей (2+2 Hoist, 2+2 Walkway); при H58 D160 W28 — 7 (одна нога уже стоит).
- **Куда вставляются.** В `Out.Prims` после `Build` и до `PSConvert` / `PSLayers` (`PSFixups::BuildScene`: одна точка для `APSSceneActor::Rebuild`, Bake и тестов), поэтому ISM, Bake, превью и панель видят их одинаково (Bake == ISM). Появляется одна новая корзина (35 → 36 в уровне).
- **Счётчик.** «N parts» в панели и `LastPartCount` **включают** опоры (это число инстансов на экране); отдельно `LastFixupCount`. D120 H44 W22: 2720 + 8 = 2728. Parity-тесты считают только генератор (эталоны не менялись); тесты счёта = генератор + `PSFixups::kTotalCount`.
- **Переключатель.** `APSSceneActor::bAddFixups` (PS|Show, по умолчанию true). false = ровно сцена Roblox (корзины, число деталей, Bake). Входит в ключ перестройки.
- **Не опирается (осознанно).** Верхние концы цилиндрических подкосов под настилом Walkway (≈ 0.37 stud под досками): не наклонные брусья, сверху не видны; детектор можно расширить.
- **Тест `ParametricScenes.Fixups`.** 27 наборов D 90/120/180 × H 36/44/64 × W 12/22/36 + 2 вне сетки (H50 D105 W18, H58 D160 W28): детектор находит Hoist > 0 и Walkway > 0, неопёртых 0; каждый висевший конец касается опоры (OBB ≤ 0.01 stud, брус и опора); после опор висящих концов 0; детали генератора не изменены, повторный `Apply` ничего не добавляет; копланарных граней с одной нормалью (1 см) 0; пересечения: со «своими» ≤ 1 stud, с чужими ≤ 0.15; опоры ниже уровня настила (8 stud) вне круга колодца и вне полос ворот (полуширина 5.2), стяжки ≥ 5 stud над досками; `PSLayers` опоры не двигает; актор: инстансов = генератор + 8, transform опор = `PSLayers`, `bAddFixups = false` = ровно генератор.

## 13. Гроза и мокрые поверхности (T13) — приняты решения

- **Только встроенный UE** (Niagara, объёмные облака, MPC, движковый шум `VT_PerlinWorley_Balanced`); ничего из Fab / Marketplace. Все ассеты делает `PSMakeAssets` (`PSWeatherAssets.cpp/.h`, штамп сменился): `Materials/MPC_PS_Weather`, `M_PS_StormClouds`, `M_PS_Rain`, `M_PS_Splash`, `M_PS_Bolt`, `FX/NS_PS_Rain`, `FX/NS_PS_Splash` (.uasset в репо), действия `IA_PS_Storm` (N) и `IA_PS_Strike` (L) в `IMC_PS` (9 привязок).
- **Актор.** `PS_Storm` (`APSStormActor`, `Weather/PSStorm.h/.cpp`; оба файла входят в штамп ассетов) в уровне рядом со сценой; связи Scene / Sun / SkyLight / Atmosphere, ссылка из `PS_ViewController.Storm` и из панели. Уровень без него (до T13) получает его при старте игры. Числа из web-демо / Roblox kit — `PSStormConst` (облака на H + 78, радиус (D/2 + 40)·1.15, капли 130 stud/s, удары каждые 6–12 с, молния 10 сегментов с разбросом 6, 1–2 ветки по 4, тайминг вспышки 0.08 / 0.15–0.4 / до 0.8 с, seed 777, расчётные радиусы систем дождя 115 / брызг 60 stud, кромка колодца 3.9, толщина облаков 60 — одно место для актора и `PSWeatherAssets`).
- **Сила грозы.** `amount += (target − amount)·min(1, dt·StormEaseRate)` (0.6 → ~2 с). Когда amount дошёл до 0, небо, свет, туман и дождь уже ясные (ровно исходные значения), а `Wetness` ещё сохнет ~100 с (тест: небо ясное через ~10 с, сухо через ~105 с); после этого актор полностью «ясный» и выключает свой тик (включают `SetStorm` / `Strike`). Всё смешивается между снятыми при старте ясными значениями (amount 0) и полной грозой: солнце ×`SunScale` 0.15, sky light ×0.8 (свет под тучами рассеянный), светимость неба, туман (`FogDensity` 0.03, `FogHeightFalloff` 0.3: у земли плотнее, облака сквозь него видны), пост-процесс (экспозиция −0.8, насыщенность 0.75), облака. При amount 0 (≤ `ClearEpsilon`) актор один раз пишет ясные значения обратно и прячет / гасит все свои компоненты: ясная погода совпадает с прежней (тест сравнивает уровень до и после побитово).
- **Мокрость.** `MPC_PS_Weather`: `StormAmount`, `Wetness`, `Flash`, `CloudBase`, `CloudThickness`, `CloudRadius`, `WellRadius`, `CourtRadius`, `CloudCenter`, `FlashPos` (верх последней молнии), `ViewPos` (камера игрока для облаков). `Wetness` идёт к цели медленнее грозы: намокает со скоростью 0.35, сохнет 0.06 (камни мокрые ~1.5 мин после дождя). `M_PS_Base` (все `MI_PS_*`, земля-кольцо и вывод Bake — один материал): альбедо × lerp(1, `WetDarken`, w), шероховатость → `WetRoughness`, лужи на гранях с нормалью Z > 0.78 по мировому 3D-шуму (`PuddleAmount` по материалу, `kWetLooks`), только под облаками (диск ×1.1 с мягким краем). Wetness 0 = ровно сухие значения (lerp с 0, умножение на 1). Цвет инстанса (CustomData) и Bake не тронуты. `M_PS_Neon` и `M_PS_Beam` не меняются.
- **Облака (`M_PS_StormClouds` + `VolumetricCloud` актора).** Сплошная пелена до горизонта, без диска: слой H + 78 … +60 stud (оболочка планеты), плотность гаснет плавно от 700 м до 2 км от сцены (`CloudFadeStart` / `CloudFadeEnd`), края нет — дальше небо и туман. Форма: крупный канал Perlin-Worley движкового шума (клубы ~45 м) × профиль по высоте (круглые низы ×3, мягкие верхи ×1.4) × покрытие lerp(0.30, 0.80, amount); мелкий канал Worley подъедает тонкие края (`CloudErosion` 0.55); снос ветром 90 см/с. Экстинкция 0.15 / м (оптическая толщина ~2.5, не «чёрный блин»). Цвета kit: альбедо `cloudMid` 122,132,148 внизу → `cloudTop` 186,194,205 наверху, подсветка низа `cloudBase` 72,80,94 × `CloudAmbient` 0.35 (эмиссия), тени и светлые края даёт солнце. Вспышка: вся пелена ×`FlashGlow` 1.5 плюс пятно вокруг верха молнии (`FlashPos`, ×`FlashLocal` 40 · 1/(1+(d/22 м)²)) — облако светится изнутри. Камера: облака исчезают в 5–17 м от камеры (вид overview внутри слоя) и когда камера выше слоя (вид top); позицию даёт актор через `ViewPos`, а не узел камеры, иначе карта облачных теней (вид от солнца) теряет облака. Качество (`PS|Storm|Clouds`): пока облака видны, актор ставит `r.VolumetricCloud.SampleMinCount` 24 и `r.VolumetricCloud.DistanceToSampleMaxCount` 1 км (движок рассчитан на слои в километры: на 17 м было 2 выборки на луч — зерно), в ясную погоду возвращает прежние значения; компонент: `TracingMaxDistance` 2.5 км, выборки вида ×1, теней ×1, отражений ×0.5, `ShadowTracingDistance` = 2 толщины, `SkyLightCloudBottomOcclusion` 0.3. Солнце на время грозы получает `bCastCloudShadows` (на поверхности 0.85, охват 1 км; прежнее — обратно). Временное сглаживание: в `-game` по умолчанию TSR, облака рисуются с репроекцией, отдельных настроек не нужно.
- **Дождь.** Лёгкие (stateless) системы Niagara из движкового шаблона `MinimalLightweight`, настроенные через отражение (модули в Internal): `NS_PS_Rain` — полосы 6×95 см вдоль скорости, цилиндр 115 stud под облаками, 4200 / с; `NS_PS_Splash` — плоские кольца на полу двора (спрайт смотрит вверх: модуль `SpriteFacingAndAlignment` (0, 0, 1) + `CustomFacingVector`, в пол не врезаются), 950 / с, 0.22–0.34 с. Плотность следует за грозой в материале (у частицы случайный ключ R, видна при ключ < StormAmount), при amount 0 обе системы выключены и скрыты. Брызги не появляются в шахте колодца (маска WellRadius) и за стеной (CourtRadius).
- **Молния.** Ломаная от облака до земли (двор или лес, не в колодце) — ISM-цилиндры `SM_PS_Cylinder` с аддитивным `M_PS_Bolt` (ядро + свечение на сегмент), точечный свет во вспышке, подсветка sky light ×`SkyFlashBoost` и облаков (`Flash`). Новая молния заменяет старую; через 0.85 с инстансы удаляются. Автоудары каждые 6–12 с при включённой грозе; ручной удар (L, `ps.Strike`, кнопка) — сразу, без грозы игнорируется (`bStrikeNeedsStorm`).
- **Управление.** Панель: строка `Storm: off/on` (акцент при on) и `Lightning` под слайдерами. Клавиши N / L работают и во время превью. Консоль `ps.Storm [on|off|toggle|status|full|clear]` (`full` / `clear` — сразу, без сглаживания), `ps.Strike` (PIE / игра; из `-ExecCmds` до загрузки уровня ждут актор). Для проверок: `ps.Preview view <имя>` (камера сразу в вид), `ps.Delay <секунд> <команда>` (команда позже, через контроллер игрока — работают `Shot`, `quit`). Превью: шаги `toggle storm` / `strike` выполняются (§8), выход возвращает состояние грозы до превью.
- **Клиппинг.** Новой геометрии в сцене нет. Молния аддитивная, без записи глубины — z-fighting с собой и сценой невозможен; цилиндры без коллизии и тени. Капли и брызги — полупрозрачные спрайты без записи глубины; брызги — плоские кольца на 0.25 stud над полом двора, параллельно ему (не в плоскости пола и не пересекают его). Лужи — только эффект материала (без декалей и плоскостей). Облака — объёмный слой над стенами (низ H + 78 stud ≈ 34 м над полом при H 44, на 22 м выше стен), сцену не пересекают; камеры overview (внутри слоя) и top (над ним) облака не закрывают (затухание у камеры).
- **Тесты (24).** + `StormEasing` (кривая сглаживания, мокрость медленнее, сушка), `StormWorld` (временный мир: ясно = уровень до старта побитово, включая облачные тени солнца и переменные `r.VolumetricCloud.*`, MPC, затемнение, вспышка и уборка молнии, 9–20 автоударов за 120 с, геометрия 400 молний, возврат к ясному после сушки), `StormPreview` (toggle / strike по времени скрипта, возврат на выходе в обе стороны, N / L, строка панели). В `-nullrhi` Niagara может не активироваться, поэтому тест проверяет запрос (видимость компонентов), активность — по логу пакета.
- **Цифры (-game, 1280x720, `ps.Preview perf 20`, 2723 инстанса, прогретые шейдеры).** Ясно: avg 5.90 мс, p99 18.9, max 22.0. Гроза (облака до горизонта, 24+ выборки, облачные тени): avg 7.48 / 7.44, p99 22.2 / 22.2, max 27.2 / 26.8, кадров > 33 мс — 0, GPU avg 6.36 (было с диском: avg 6.9, max 25.1; эталон §11: avg 6.01, max 25.6). Гроза стоит ~1.5 мс кадра. Первый запуск после генерации ассетов даёт разовый рывок ~100 мс (компиляция шейдеров).
- **Ограничения.** Дождь проходит сквозь крыши ворот (спрайты не знают о геометрии), брызг на приподнятых поверхностях нет. Мокрый вид добавляет несколько инструкций и одну выборку 3D-шума каждому освещённому материалу и в ясную погоду. Переменные `r.VolumetricCloud.*` глобальные: пока гроза видна, другие объёмные облака уровня (если появятся) тоже трассируются с этими числами. В редакторе без игрока `ViewPos` — точка на 1 км ниже сцены (облака у камеры не гаснут).

## 14. Камни и пучки травы вместо пятен подстилки (`PSPatches`, T14) — приняты решения

- **Что.** Генератор кладёт на лесную подстилку до 220 сплюснутых эллипсоидов `Patch` (shape ball, decor; размер [9..20, 1.4..2.0, 5..11], верх на Ht + 0.62): earth+moss (ground), grass+earth и grass2+mossLight (leafy). В UE они читались как «яйца» и в грозу блестели лужами на плоском верху. Адаптер UE заменяет их (`Adapter/PSPatches.h/.cpp`); `packages/*` и Roblox не меняются.
- **Earth → 2–4 камня.** Новые меши `SM_PS_Rock` (42 тр.) и `SM_PS_Rock2` (36 тр.): гранёный валун (плоское дно, пояс ниже середины, плечо, вершина со сдвигом), два варианта, единичный бокс −50..50 (`FitUnitBox`), шаблоны `rock` / `rock-2`, масштаб как у блока (`PSConvert::IsUnitTemplate`). Цвет — стили палитры stone / stoneWarm / stoneDamp (веса .5 / .3 / .2) с яркостью 0.82–1.04, материал Stone (`MI_PS_Stone`, мокнет как камень). Главный камень 2.4–4.2 + 0.22 × короткой полуоси пятна (≤ 5), остальные 0.40–0.75 от него, глубина 0.7–1.0, высота 1.0–1.15 ширины; утоплен на 0.33 высоты плюс перепад пола под ним. Все грани круче порога луж M_PS_Base (normal Z < 0.78, худшая 0.751), поэтому мокрые камни без зеркальных луж.
- **Grass → 3–6 пучков.** Меш `SM_PS_Tuft` (24 тр.): 8 трёхгранных лезвий из малого круга, наклонены наружу, разной высоты. Цвет пятна с разбросом 0.9–1.08, материал Leafy (матовый, без луж). Ширина 1.3–2.2, высота 0.8–1.5, низ на 0.12 под полом; число = площадь / 22, в пределах 3–6. Дёрн-плитки не выбраны: тонкий слой ≥ 0.15 над плитами леса давал бы новые почти-копланарные грани.
- **Размещение.** Якорь — transform исходного пятна (генератор уже держит пятна вне ворот и дорожек); центры внутри 0.78 полуосей эллипса, до 8 попыток на деталь. Пол = горизонтальные плиты с верхом в Ht ± 0.75 и сторонами ≥ 2; пол сэмплируется в центре, по 4 углам (±0.45 размера) и под каждой нижней вершиной меша (зеркально по знакам осей), низ детали ниже пола везде — ничего не висит, в том числе над щелью между плитами. Деталь отбрасывается при проникновении бокса > 1e-3 в любую другую деталь сцены или уже поставленную (у шаров — их бокс; шаблоны пропускаются).
- **Стабильность при слайдерах.** Поток RNG — `FPSRng::Of({"PatchUE", размер пятна×1000})`, размер пятна от H / D / W не зависит; на каждую деталь берётся фиксированное число чисел (размер, цвет, вариант и сразу все 8 кандидатов позиции, 8 × 3), поэтому число, размеры, цвета и кандидаты деталей пятна от слайдеров не меняются. Меняться может только выбор кандидата: берётся первый, под которым есть пол и который ничего не задевает, а пол и соседи зависят от сцены. Итог: при перетаскивании слайдера деталь может перескочить на другого своего кандидата, появиться или исчезнуть (малые камни идут за главным); остальные детали пятна не сдвигаются.
- **Куда вставляются.** `PSFixups::BuildScene`: Build → PSPatches → PSFixups, затем PSConvert / PSLayers; ISM, Bake, превью и панель видят одно и то же. Новые детали — decor (без коллизии, без тени), имена `PatchRock*` / `PatchTuft*`, группа пятна.
- **Цифры (D120 H44 W22).** 175 пятен (earth 73, grass 102) → 177 камней + 388 пучков = 565 деталей (отброшено: без пола 0, пересечения 28). Сцена 2728 → 3118 деталей (+390: −175 пятен, +565), корзин в уровне 36 → 37; пакет Win64 пишет `parts=3118 (fixups 8, patches 175 -> 565) buckets=37`.
- **Счётчик.** «N parts» в панели и `LastPartCount` — фактическое число инстансов (с камнями и пучками); отдельно `LastPatchesRemoved` и `LastPatchPartCount`.
- **Переключатель.** `APSSceneActor::bReplacePatches` (PS|Show, по умолчанию true; входит в ключ перестройки). false = исходные эллипсоиды. Parity-тесты сравнивают генератор и подмену не видят; тесты счёта используют `PSTest::DrawnParts` (то, что реально рисуется).
- **Тест `ParametricScenes.Patches`.** 5 наборов H/D/W: число пятен и деталей, порядок и детерминизм (два прогона совпадают), нет NaN, нет висящих (центр низа на плите пола), нет пересечений со сценой и между собой (OBB > 0.002), грани поставленных камней круче порога луж, прибавка ≤ 600. Независимая от Apply проверка (без SAT и боксов Roblox): в пространстве UE по финальным transform PSLayers и вершинам мешей — под каждой нижней вершиной камня / пучка прямо вниз есть верх плиты пола (луч), ни одна вершина не входит глубже 1 см в бокс меша другой детали (шаблоны генератора — арки и фронтоны ворот — по границам их ассета). Обещание про лужи — аналитический перебор углов диапазона (D/W 0.7 и 1.0 × H/W 1.0 и 1.15, оба меша; нормаль монотонна по каждому отношению); границы `kRockDepthMin/Max`, `kRockHeightMin/Max` — в `PSPatches.h`, тест берёт их оттуда. Меши и ассеты `SM_PS_Rock` / `Rock2` / `Tuft` заполняют единичный бокс; актор: флаг on/off/on (off = исходные эллипсоиды). Всего тестов 25.
- **Клиппинг.** ZFight и Touch прогоняются по сцене с подменой; новые детали не лежат гранью в плоскости пола (утоплены), между собой и со сценой не пересекаются.
- **Производительность (-game, 1280x720, гроза, `ps.Preview perf 20`, ~3100 инстансов, прогретые шейдеры).** avg 7.54–7.58 мс, p99 ~25, max 27.7–29.2, кадров > 33 мс 0 (до T14: avg ~7.5, max ~27). Пакет, гроза, 15 с: avg 7.65, max 30.4.
- **Что крутить.** Пропорции камней — `PSPatches.h`; имена шаблонов и ассетов (`kRockTemplates`, `kTuftTemplate`, `kRockMeshes`, `kTuftMesh`) — тоже там, одно место для PSConvert, commandlet и актора. Константы в начале `PSPatches.cpp` (число, размеры, утопление, стили и разброс цвета камней и пучков; размещение: `kInsideEllipse`, `kTries`, `kFloorBand`, `kOverlapTol`), форма мешей — таблицы `kRockRings` / `kRockJitter` / `kTuftBladesTable` (после правки — `make_assets.ps1`, штамп учитывает `PSPatches.*`).
