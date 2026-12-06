# Parity: Unreal (C++) против эталона TypeScript / Roblox

Сводка по T0–T11 (`docs/ue-port/tasks.md`). Что проверяет каждый тест и с каким допуском, — ниже. Прогон тестов
в этом отчёте не делался (unreal-mcp был выключен). Статусы «принято» — из `tasks.md`.

## 1. Эталоны

- **Источник.** `adapters/unreal/test/expected.json`, поле `_source: browser-js`. Логика `packages/core` и
  `packages/scene-well` запущена как обычный JS (типы сняты) в браузере (V8). Node в окружении не установлен.
- **Node-прогон.** `adapters/unreal/test/dump_expected.ts` (Node 22.6+, `--experimental-strip-types`) печатает
  те же строки checksum и пишет `expected.json`. На Node пока не запускался: TODO, когда будет Node.
- **Совпадение с Roblox.** Три строки checksum совпадают с `adapters/roblox/README.md` (T0 принято).

## 2. Контрольная сумма (3 случая)

| Случай | D | H | W | parts | sum (эталон) | Тест |
| --- | --- | --- | --- | --- | --- | --- |
| 1 (дефолт) | 120 | 44 | 22 | 2720 | 295610.598353 | `ParametricScenes.Parity.Checksum` |
| 2 | 90 | 36 | 12 | 2316 | 248598.766116 | то же |
| 3 | 180 | 64 | 36 | 3778 | 427865.105837 | то же |

- Число деталей — точно.
- Сумма: |Δ| ≤ **1e-3** (`PSParityWellTests.cpp`, `kSumTol`). Формула как в `checksum.ts`.
- Поля примитива (cf, size, color) — 1e-9 (`kPrimTol`), только первые 5 деталей группы.
- Расхождение суммы: тест печатает первый отличающийся примитив (индекс, группа).
- Фактическая разница суммы C++ и эталона при приёмке T4 — не больше 3.3e-7 во всех трёх случаях (лог теста
  `Parity.Checksum`); допуск 1e-3 взят с запасом.

## 3. Ядро

- `ParametricScenes.Parity.Rng` (`PSParityCoreTests.cpp`): `hashKeys` (целые — точно), первые 8 значений
  `Rng.of("Tree",12)` — допуск 1e-12.
- `ParametricScenes.Parity.CFrame` (там же): `CF.angles(0.3, −1.1, 2.0)`, `CF.lookAt`, `Emitter.sector` — 1e-12.

## 4. Группы и свет

`ParametricScenes.Parity.Groups` (`PSParityWellTests.cpp`):
- число деталей в каждой из 12 групп: Floor, Walls, Gates, Forest, Well, Hoist, Walkway, Rubble, Roots, Plants, Trees, Figures;
- частичная сумма Floor + Walls + Gates (индексы глобальные) — 1e-3;
- `info` (все ключи), свет (тип, позиция, направление, цвет, яркость, радиус, угол, тени, группа, имя), луч, земля — из `expected.json`.

## 5. Виды камеры

`ParametricScenes.Parity.Views` (`PSParityWellTests.cpp`) и `ParametricScenes.View` (`PSViewTests.cpp`):
9 видов при дефолтах: overview, eye, banner, top, court, well, wellLow, walkway, storm. Для каждого eye / target / fov — 1e-9.
Конвертация камеры: позиция = `ToUE(eye)` (1e-6), направление (1e-9), фокусное расстояние по сенсору 20.25 мм (`PSParityConvertTests.cpp`).

## 6. Превью

- Сценарий `preview` в `expected.json`: 50 записей — 10 `view`, 24 `wait`, 9 `param`, 2 `toggle` и 5 `strike`.
  С T13 `toggle` и `strike` выполняются (гроза и молния, без скриптового времени), активны все 50 шагов (в образце Roblox они пропускаются — 43). В `ps.Preview sim` эти шаги только пишутся в журнал.
- Длина цикла = сумма `wait` = **127 с**. `ps.Preview sim` по умолчанию идёт 128 с (цикл + 1).
- `ParametricScenes.Preview` (`PSPreviewTests.cpp`): 2 цикла и начало третьего — по индексам и временам из
  `expected.json`; tween на контрольных t по формуле ease; замена tween; независимость от dt (1/60 и один шаг);
  замыкание цикла (параметры = defaults); выход (округление, constrain D 90.4 / W 36.2 → 90 / 33, spin 0, overview, без PREVIEW);
  зазор между перестройками > 0.12 с, число перестроек ≤ floor(T/0.12)+1.
- Замер (T10, `tasks.md`): `ps.Preview sim` цикла 128 с — 0.77 с реального времени. Не перепроверено в этом отчёте.

## 7. Конвертация (`ParametricScenes.Parity.Convert`, `PSParityConvertTests.cpp`)

- Round-trip `FromUE(ToUE(x)) == x` для всех деталей: позиция, матрица поворота, размер — 1e-4.
- Мировые 8 углов бокса в UE равны `M·K` от углов в Roblox: допуск 1e-3 см. Ловит смещения пивота.
- Определитель каждого поворота в UE = +1 (1e-9).
- Цилиндр, шар, шаблоны (`arch-block`, `transom`): нормали шаблонов 1e-9.
- Свет: позиция 1e-9, радиус `range·K`, яркость `brightness·KLightPointDefault`, sRGB 0.5 → linear 0.21404 (1e-6).
- Направление прожектора = `ToUEDir(dir)` (1e-9).

## 8. Bake против ISM (`ParametricScenes.Bake`, `PSBakeTests.cpp`)

- 2720 деталей + 4 FX-актора при дефолтах; 12 групп = `expected.json`; ярлыки `<Group>_<NNNN>`, папки, теги `PS_Baked`, `PS_BakeSrc:<имя>`.
- Для каждой детали: трансформ, меш, материал, коллизия, тень, цвет = ISM (тест проверяет каждую деталь, не выборку).
- Повторный Bake при D180 H64 W36: 3778 + 4, дублей нет; снова — то же число.
- Undo / redo (`GEditor->UndoTransaction`), Unbake.
- Кольцо земли без клиппинга: углы боксов Floor, Walls, Well, Hoist, Walkway не заходят в объём кольца, грани Gates не в плоскости его верха.
- `ParametricScenes.BakeLevel`: `ps.Bake` / `ps.Unbake` через `GEngine->Exec` в открытом `L_WellSanctuary`, уровень не сохраняется.
- Время (замер builder, `spec.md` §9): Bake 2720 ≈ 1.2 с в чистом мире, ≈ 2.2 с с заменой; 3778 с заменой ≈ 2.8–3.2 с; Unbake ≈ 1–1.7 с.

## 9. Ассеты и уровень

- `ParametricScenes.Assets` (`PSAssetsTests.cpp`): габарит `SM_PS_*` в см (Cube/Sphere/Cylinder ±50, шаблоны — `ToUEMeshVertex`), обход треугольников не разворачивается (сверка с движковым кубом).
- `ParametricScenes.Actor` (`PSActorTests.cpp`): 2720 и 3778 деталей, без NaN, bounds 100 см.
- `ParametricScenes.ActorLevel` (`PSLevelTests.cpp`): актор `PS_WellSanctuary` в уровне — 36 ISM-компонентов (35 корзин + кольцо), без дублей; правки H/D/KSpot не растят число компонентов; после сохранения и перезагрузки счёт тот же; пакет уровня ссылается на все `SM_PS_*` и `MI_PS_*`.
- `ParametricScenes.Panel` (`PSPanelTests.cpp`): слайдеры и их min / max / step из `ParamDef`, Constrain W 36 → 33 при D = 90, троттлинг 0.12 с на подставленном времени (немедленная + отложенная перестройка, побеждает последнее значение), шаги кнопок, PREVIEW, R, текст статистики. Клики мышью не проверены автоматически.
- `ParametricScenes.BakedGuard` (`PSBakedGuardTests.cpp`): при `bBaked` отказ `Rebuild()` / `Rebuild(Params)`, неактивная панель (правки, `TickRebuild`, BAKED в статистике, `SetIsEnabled(false)`), R и V не работают, после снятия флага всё возвращается; страховка `BeginPlay` (строит без корзин, не строит при `bAutoRebuild = false` и при `bBaked`).
- `ParametricScenes.Bake`: Unbake при `bAutoRebuild = false` всё равно перестраивает ISM из текущих H/D/W.

## 10. Осознанные расхождения с Roblox (из `spec.md`)

| Тема | Roblox | Unreal | Почему |
| --- | --- | --- | --- |
| Соотношение сторон | `FieldOfView` расширяет кадр по горизонтали | CineCamera 16:9: в другом окне будут поля | Вертикальный угол совпадает только при 16:9 (§3) |
| Constrain | при перестройке | сразу при правке панели | Слайдеры не ждут 0.12 с; итог тот же (§7) |
| Выход из превью | `math.round` с шагом ParamDef | шаг `PreviewRoundStep = 1` | Образец округляет до целого; D при шаге 2 может стать нечётным (§8) |
| Коллизия эллипсоида | SpecialMesh (блок) | сфера с масштабом | Только декор, не важно (§2) |
| Storm и strike в превью | пропускаются | выполняются (T13), кроме `ps.Preview sim` | В UE есть гроза (spec §8, §13); выход из превью возвращает её состояние |
| Свет | Brightness | `KSpot` / `KPoint` (кд на единицу) | Калибруется глазами, не parity-критично (§3) |
| Bake с неравномерным масштабом | — | работает, пишет Warning | Один `FTransform` не хранит перекос (§9) |
| Панель | ScreenGui, Gotham | UMG: UI строится в C++ (раскладка Roblox в `PSPanelStyle`), Roboto, плюс тонкий слайдер | Шрифт ближайший встроенный; размеры px * 0.75 в пункты Slate (§7, §11) |
| Луч (Beam) | плоскость, всегда лицом к камере (`FaceCamera`) | неподвижный конус `SM_PS_BeamCone`, длиннее на 10 % за `to` (предел из теста `BeamTail`), непрозрачность Roblox, мягкая кромка в `M_PS_Beam` | Заменитель FaceCamera; конец уходит в пол, чтобы не висеть в воздухе (§11) |
| Цвет земли | цвет травы Terrain (не задан в сцене) | `GroundColor` = (106, 127, 63) | **Допущение**: нужно сверить со Studio (§2) |
| Запечённая сцена (`bBaked`) | — | `Rebuild`, R, V отказываются (warning), панель неактивна | Картинка — bake-акторы; Unbake перестраивает безусловно (§9) |
| Кольцо травы по высоте | Terrain, верх = `ground.y` | `SM_PS_GroundRing` ниже на `kGroundSinkCm` = 11.2 см (0.4 stud) | Плиты леса с `altTop = 0` лежат ровно в плоскости верха кольца и мерцают издалека; Terrain в Roblox с частями не конфликтует (spec §10) |
| Верх одной из двух видимых граней ближе 1 см | как сгенерировано (случайность генератора, 0.0013 stud) | выше на ≈ 4.2 см (`PSLayers`, при D=120 одна деталь стены) | Z-fighting; низ и вывод `Build(P)` не меняются, контрольные суммы те же (spec §10) |
| R без троттла, тени спота | — | одна перестройка на нажатие; тени из данных сцены | Осознанно оставлено (§7) |

## 11. Что проверяет какой тест (сводка)

| Тест | Файл | Модуль |
| --- | --- | --- |
| `Parity.Checksum` | `PSParityWellTests.cpp` | Runtime |
| `Parity.Groups` | `PSParityWellTests.cpp` | Runtime |
| `Parity.Views` | `PSParityWellTests.cpp` | Runtime |
| `Parity.Rng`, `Parity.CFrame` | `PSParityCoreTests.cpp` | Runtime |
| `Parity.Convert` | `PSParityConvertTests.cpp` | Runtime |
| `Actor` | `PSActorTests.cpp` | Runtime |
| `View` | `PSViewTests.cpp` | Runtime |
| `Preview` | `PSPreviewTests.cpp` | Runtime |
| `Panel` | `PSPanelTests.cpp` | Runtime |
| `Incremental` | `PSIncrementalTests.cpp` | Runtime |
| `BeamTail` | `PSBeamTailTests.cpp` | Runtime |
| `BakedGuard` | `PSBakedGuardTests.cpp` | Runtime |
| `ZFight` | `PSZFightTests.cpp` | Runtime |
| `Ends` | `PSTouchTests.cpp` | Runtime |
| `Touch` | `PSTouchTests.cpp` | Runtime |
| `Fixups` | `PSFixupsTests.cpp` | Runtime |
| `Assets` | `ParametricScenesEditor/.../PSAssetsTests.cpp` | Editor |
| `Bake`, `BakeLevel` | `ParametricScenesEditor/.../PSBakeTests.cpp` | Editor |
| `ActorLevel` | `ParametricScenesEditor/.../PSLevelTests.cpp` | Editor |

## 12. Не проверено и TODO

- Прогон тестов: 21 из 21 зелёные (добавлены `ZFight`, `Ends`, `Touch`, `Fixups`) (командная строка, без рендера); в открытом редакторе через MCP прогон не повторялся.
- Node-прогон `dump_expected.ts` (сейчас эталон из браузерного JS).
- Фактическая разница суммы (≤ 3.3e-7) записана только здесь, тест её не утверждает — лишь допуск 1e-3.
- Клики мышью по панели в PIE; клавиша `V` в PIE (проверен только `ps.Preview sim`).
- Цвет запечённых деталей в рендере (проверены данные, граф материала, компиляция).
- Калибровка света (`KSpot`, `KPoint`).
- Командная строка `UnrealEditor-Cmd.exe <uproject> -ExecCmds="Automation RunTests ParametricScenes; Quit" -nullrhi` проверена (16 из 16); `ActorLevel` при этом пересохраняет `L_WellSanctuary`.
- Cooked-сборка не делалась: страховка `BeginPlay` проверена тестом `BakedGuard`, а не упакованной игрой; отдельный запуск `-game` без cook строит сцену уже в `OnConstruction`.
- Z-fighting (spec §10): мерцание исправлено числами (`ParametricScenes.ZFight`), глазами в PIE (overview / top, полоса леса за стеной) не проверено.

## Висящие детали: концы и касания (`Ends`, `Touch`)

Проверка «висит ли деталь в UE так же, как в Roblox» (D 90/120/180 и ещё два набора H/D/W). Концы длинной оси всех цилиндров и наклонных брусьев в UE совпадают с Roblox-концами × M·K с ошибкой 0.00000 см (допуск 1e-2); пар блоков/цилиндров с расстоянием ≤ 0.01 stud в Roblox, потерявших касание в UE, 0 (6878 / 8011 / 11021 пар); свободных концов только в UE нет.
Два «висящих» объекта из PIE — особенность генератора, в Roblox они висят так же (D120 H44 W22); **в UE добавлены опоры, в Roblox их нет** (`PSFixups`, spec §12, `bAddFixups`):
- Hoist, цилиндры #1615 / #1616 (`seg` woodDark r 0.3, z = ±0.8): нижний конец (−18.015, 10.836, ±0.8), ближайшая деталь в 1.25 stud; верхний (−12.785, 18.264, ±0.8), до перекладины 0.30 stud. До барабана (x = −8.5) не доходят. В UE: на каждый цилиндр горизонтальная планка woodDark 0.6 к стойке (`FixupHoistBar`) и пластина wood 1.3 × 0.7 на перекладине (`FixupHoistCleat`) — 4 детали.
- Walkway, наклонные планки #1726 / #1727 (woodGrey, 6.8 × 0.35 × 1.2, поворот −1.05 рад): нижний конец у настила (58.096, 13.800, 13.747), верхний (54.803, 19.698, 12.968) — до стены 2.15 stud (#1727: 3.28), торчит в воздухе. В UE: на каждый верх стяжка woodDark 0.5 × 0.6 до первого блока стены (`FixupWalkwayTie`, ≈ 4.3 stud) и пластина под каждый низ, висящий на 0.3 над перекладиной (`FixupWalkwayFoot`) — 4 детали.
Не опирается и оставлено: верхние концы цилиндрических подкосов под настилом Walkway (≈ 0.37 stud под досками; не наклонные брусья, детектор их не берёт).
Генератор и `Parity.*` не менялись (опоры их не видят); тесты `Ends` / `Touch` охраняют конвертацию (опоры в них — обычные детали, потерянных касаний 0), тест `Fixups` — опоры (spec §12). В лог `Ends` пишутся концы наклонных деталей Hoist и Walkway и расстояние до ближайшей детали.
