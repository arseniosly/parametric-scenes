# Порт Well Sanctuary в UE — задачи

Порядок сверху вниз. «UE» — задача работает в редакторе/уровне: одновременно только одна такая.
После каждой задачи — ue-checker, затем коммит в `ue-port-mcp`. Статусы: ☐ ждёт, ◐ в работе, ☑ принята.

| # | Задача | Кто | Зависит | UE | Готово, когда |
|---|---|---|---|---|---|
| T0 ☑ (эталоны из JS в браузере, Node нет) | **Эталоны.** Скрипт `adapters/unreal/test/dump_expected.ts` (Node, `--experimental-strip-types`): для 3 случаев checksum, parts, счёт по группам, `info`, свет, луч, земля; `hashKeys` и 8 значений `Rng.of("Tree",12)`; `CF.angles(0.3,−1.1,2.0)`, `CF.lookAt`, один `sector`; 9 видов при дефолтах; список шагов превью. Пишет `test/expected.json` | ue-helper | Node | — | json в репо, checksum совпал с README |
| T1 ☑ | **Скелет плагина.** `ParametricScenes.uplugin`, модули Runtime + Editor (пустые), `scripts/link_plugin.ps1`, junction в проект, сборка проходит, плагин виден в редакторе | ue-builder | — | да | сборка без ошибок, плагин включён |
| T2 ☑ | **Порт core.** `PSCFrame`, `PSRng` (+`hashKeys`), `PSScene` (типы `FPSPrimitive`, `FPSLight`, `FPSBeam`, `FPSGroundRing`, `FPSSceneOutput`, `FPSParamDef`, `FPSPreviewStep`, `FPSViewDef`), `PSEmitter` (`S`, `mix`, `dim`, `part`, `box`, `cyl`, `ball`, `seg`, `sector`, `template`, `polar`, `ang`, `adiff`). Тесты `Parity.Rng`, `Parity.CFrame` | ue-builder | T0, T1 | сборка | тесты зелёные |
| T3 ☑ | **Порт scene-well, часть 1:** константы, палитра, `groundHeight`, `build` до конца группы Gates (Floor, Walls, Gates) | ue-builder | T2 | сборка | компилируется, счёт Floor/Walls/Gates = expected |
| T4 ☑ | **Порт scene-well, часть 2:** Forest, Well, Hoist, Walkway, Rubble, Roots, Plants, Trees, Figures, свет, луч, земля, `info`, `constrain`, виды, превью. Тесты `Parity.Checksum`, `Parity.Groups`, `Parity.Views` | ue-builder | T3 | сборка | все 3 случая: parts точно, sum ±1e-3 |
| T5 ☑ | **Конвертация** `PSConvert` (§3 spec) + тест `Parity.Convert` (round-trip и углы боксов, цилиндр, шар, шаблон, свет, камера) | ue-builder | T2 | сборка | тест зелёный |
| T6 ☑ | **Ассеты** commandlet `PSMakeAssets` (`-run=PSMakeAssets`, при закрытом редакторе): `SM_PS_Cube/Cylinder/Sphere` (габарит 100 см, проверка bounds), `SM_PS_ArchBlock/Transom` (по web-демо, через M·K, обход НЕ разворачивается (тест Assets сверяет с движковым кубом)), `SM_PS_BeamCone`, `SM_PS_GroundRing`, `M_PS_Base` + 9 `MI_PS_*`, `M_PS_Neon`, `M_PS_Beam` | ue-builder | T5 | да | ассеты есть, bounds сверены числами |
| T7 ☑ | **APSSceneActor:** `Rebuild(P)` → корзины ISM (группа×форма×материал×декор×тень), цвет в CustomData, коллизия/тени по правилам, свет, луч, земля по высоте. Уровень `L_WellSanctuary`, актор `PS_WellSanctuary`. Проверка в уровне п. 6 spec | ue-builder | T4, T6 | да | инстансов 2720 при дефолтах, NaN 0, bounds 100 см |
| T8 ☑ | **Камера и клавиши:** `PS_Camera` (CineCamera, сенсор 16:9), `APSViewController`: `ShotOf`, `FlyTo` (ease cubic, lerp/slerp, lerp fov), spin, P → DefaultPawn, Enhanced Input 1/2/3/T/P/V/R. CineCamera по умолчанию держит горизонтальный угол — включить bConstrainAspectRatio 16:9 (или пересчёт под окно), иначе вертикальный fov разъедется. KSpot/KPoint — UPROPERTY в APSSceneActor (T7) | ue-builder | T7 | да | 9 видов совпадают с expected (тест + числа из уровня) |
| T9 ☑ (UI строится в C++, WBP — пустой дочерний; ассеты пересоздаются по штампу ps_assets.stamp) | **Панель UMG:** `UPSPanelWidget` + `WBP_PS_Panel`: заголовок, статистика «N parts · X ms[ · PREVIEW]», на параметр — подпись, значение, Slider, − / + (шаг×4). Перестройка не чаще 0.12 с, замена сцены за один кадр | ue-builder | T8 | да | слайдеры меняют сцену, constrain режет W |
| T10 ☑ (проверка — `ps.Preview sim`, цикл 128 с за 0.77 с; физическое V в PIE не проверено) | **Авто-превью (V):** проигрывание `preview` по кругу, tween параметров, полёты со spin, выход с округлением параметров и полётом на overview, storm/strike пропущены | ue-builder | T9 | да | цикл проходит без ошибок в PIE (проверка — лог) |
| T11 ☑ (кнопки Bake/Unbake в Details, `ps.Bake`/`ps.Unbake`; цвет через CPD; неравномерный масштаб источника — warning) | **Bake** (редактор): текущая сцена → StaticMeshActor’ы в папках `ParametricScene/<Group>`, имена `<Group>_<NNNN>` | ue-builder | T7 | да | число акторов = числу деталей |
| T12 ☑ (README на английском, как образец; отчёт — `docs/ue-port/parity.md`) | **README** `adapters/unreal/README.md` (как в roblox: таблица файлов, сборка, junction, parity) и сводный отчёт parity | ue-helper | T10, T11 | — | README в репо |

Финальная проверка — ue-checker по всему `adapters/unreal` против spec и `adapters/roblox`.

Параллельность: T5 можно делать одновременно с T3–T4 (только C++), но сборку запускает тот, кто держит
редактор. T11 — после T7, независимо от T8–T10.
