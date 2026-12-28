# Ikigai Engine

<p align="center">
  <img src="screenshots/logo.png" width="512" alt="Ikigai Engine">
</p>

Ikigai — кроссплатформенный игровой движок на C++20. Создавайте 2D- и 3D-сцены, пишите игровую логику на Lua или IkigaiScript и проверяйте изменения прямо в редакторе. Граф рендеринга и отладчик кадров помогут увидеть, как каждый проход влияет на итоговое изображение.

[Быстрый старт](#быстрый-старт) · [Демосцены](#как-открыть-сцены-из-галереи) · [Возможности](#возможности) · [Платформы](#платформы) · [Структура репозитория](#структура-репозитория) · [English](README.md)

![Summer Meadow в редакторе Ikigai с иерархией сцены, настройками окружения и браузером ресурсов](screenshots/readme/editor-meadow.jpg)

<table>
  <tr>
    <td width="33%" align="center"><img src="screenshots/readme/lantern-terrace.gif" alt="Фонари над каменной террасой на закате" width="100%"><br><strong>Lantern Terrace</strong></td>
    <td width="33%" align="center"><img src="screenshots/readme/drifting-boat.gif" alt="Лодка покачивается на волнах" width="100%"><br><strong>Drifting Boat</strong></td>
    <td width="33%" align="center"><img src="screenshots/readme/particles.gif" alt="Огонь, дым, взрыв и ветвящаяся молния" width="100%"><br><strong>Система частиц</strong></td>
  </tr>
  <tr>
    <td width="33%" align="center"><a href="screenshots/readme/ue-motion-matching.jpg"><img src="screenshots/readme/motion-matching.gif" alt="Манекен разгоняется, разворачивается и бежит обратно по тренировочной площадке" width="100%"></a><br><strong>Motion Matching</strong></td>
    <td width="33%" align="center"><a href="screenshots/readme/ue-active-ragdoll.jpg"><img src="screenshots/readme/ue-active-ragdoll.gif" alt="Толчок в прыжке сбивает манекен с ног. Он падает и снова встаёт" width="100%"></a><br><strong>Active Ragdoll</strong></td>
    <td width="33%" align="center"><a href="screenshots/knockdown-combat.png"><img src="screenshots/readme/knockdown.gif" alt="Игрок поднимает биту и одним ударом сбивает с ног фиолетового Ростка" width="100%"></a><br><strong>Knockdown</strong></td>
  </tr>
  <tr>
    <td width="33%" align="center"><a href="screenshots/readme/adam-airlock.jpg"><img src="screenshots/readme/adam-airlock.gif" alt="Шлюз открывается, и ADAM проходит между двумя охранниками" width="100%"></a><br><strong>ADAM · Airlock</strong></td>
    <td width="33%" align="center"><a href="screenshots/readme/time-ghost-journey.jpg"><img src="screenshots/readme/time-ghost-journey.gif" alt="Путник идёт по полю под линиями электропередачи. Камера приближается к его маске" width="100%"></a><br><strong>Time Ghost · Journey</strong></td>
    <td width="33%" align="center"><a href="screenshots/readme/time-ghost-battle.jpg"><img src="screenshots/readme/time-ghost-battle.gif" alt="Рядом с солдатами, идущими по задымлённому полю, разрывается снаряд" width="100%"></a><br><strong>Time Ghost · Battle</strong></td>
  </tr>
</table>

Все кадры сняты в Ikigai. Манекен в **Motion Matching** и **Active Ragdoll** взят из набора Game Animation Sample для Unreal Engine. На том же скелете анимирован Персонаж из **Knockdown**. Для кат-сцен **ADAM** и **Time Ghost** использованы ассеты из демо Unity.

**F10** переключает режим отображения сцены, а **F5** запускает её временную копию.

## CI

[![Renderer production checks](https://github.com/J-CITY/IkigaiEngine/actions/workflows/renderer-core.yml/badge.svg?branch=ecs)](https://github.com/J-CITY/IkigaiEngine/actions/workflows/renderer-core.yml?query=branch%3Aecs)
[![Additional platform builds](https://github.com/J-CITY/IkigaiEngine/actions/workflows/additional-platforms.yml/badge.svg?branch=ecs)](https://github.com/J-CITY/IkigaiEngine/actions/workflows/additional-platforms.yml?query=branch%3Aecs)

Дополнительные платформенные сборки запускаются вручную.

## Быстрый старт

Понадобятся Git, CMake 3.22+, компилятор с поддержкой C++20 и интернет для первоначальной загрузки зависимостей и ресурсов. На Windows установите Visual Studio 2022 с рабочей нагрузкой **«Разработка классических приложений на C++»**.

```sh
git clone https://github.com/J-CITY/IkigaiEngine.git
cd IkigaiEngine
```

Чтобы получить документацию и общие навыки агентов в версиях, закреплённых в этой копии движка, выполните `git submodule update --init -- docs .agents`. Повторите команду после обновления любого из этих подмодулей.

Codex читает навыки из `.agents/skills/`. Для Claude Code запустите `python utils/link_claude_skills.py` (на Linux и macOS используйте `python3`). Скрипт создаёт локальные ссылки в `.claude/skills/`. Повторный запуск добавит новые навыки. Если путь уже занят другим файлом, каталогом или ссылкой, скрипт остановится.

Эти команды из корня репозитория собирают версию с OpenGL и открывают стартовую сцену с кубом.

```powershell
.\run.cmd run_vs.py -p win -g opengl --build -t Release
.\out\windows\Release\IkigaiEngine.exe --render-backend=opengl
```

Для запуска достаточно `assets/`. Команда `run.cmd utils/assets/sync_packs.py init` подключает шейдеры и описания демо. Команда `run.cmd utils/assets/sync_packs.py install demo_sponza` скачивает опубликованный архив демо, а `install --all` — все архивы. [Подготовка контента](utils/README.md#контент)

На Linux используйте `sh ./run.sh run_vs.py -p linux -g opengl --build -t Release`. На macOS используйте `sh ./run.sh run_vs.py -p mac -g metal --build -t Release`. Скрипты запуска подготавливают Python-окружение с зафиксированными версиями пакетов, платформенные зависимости и ресурсы.

Для переключения между демо откройте **Menu → Scenes** в редакторе. Запустите движок с `--help`, чтобы увидеть параметры запуска, или передайте скрипту запуска `run_vs.py --help`, чтобы увидеть параметры сборки.

### Как открыть сцены из галереи

После установки нужных паков передайте путь к сцене при запуске. Например, добавьте `--scene=scenes/lantern-terrace.json` к команде запуска выше. Галерея снята в Windows. Для главного кадра редактора использован OpenGL, для первого ряда GIF-анимаций — Vulkan.

| Сцена | Пак для настольных платформ | Что попробовать |
| --- | --- | --- |
| `summer-meadow.json` · `alpine-river.json` | `demo_meadow` | Переместите солнце в **Environment** и проследите за тенями на тропе. |
| `lantern-terrace.json` | `demo_render2d` | Заполните разрыв в мостовой через **Window → Tile painter**. |
| `drifting-boat.json` | `demo_boat` | Посмотрите, как меняется наклон лодки на гребне волны. Нужна 3D-физика. |
| `vfx-demo.json` | `demo_vfx` | Откройте **Window → Render Graph Editor → Active** и найдите проход частиц. |

Для двух нижних рядов галереи нужны локальные ассеты, которые команда `install --all` пропускает. Нажмите на любую из этих GIF-анимаций, чтобы открыть скриншот в полном разрешении.

- **UE Motion Matching**, **Active Ragdoll** и **Knockdown** используют пак `demo_third_person`. Передайте `--scene=third-person/game-animation-sample/mannequin/preview.json` или замените `preview.json` на `active-ragdoll.json` или `knockdown.json`.
- **ADAM** (`demo_adam`) и **Time Ghost** (`demo_time_ghost`) сняты с Vulkan. Укажите `--render-backend=vulkan` и передайте в `--scene` путь `scenes/adam-airlock.json`, `scenes/time-ghost-journey.json` или `scenes/time-ghost-battle.json`.

Проверьте доступность паков командой `run.cmd utils/assets/sync_packs.py status`. Для паков со статусом `local` нужен отдельный ZIP-архив. Для Alpine River нужны обновлённые файлы сцен `demo_meadow` и архив версии 7. См. [каталог сцен](assets/game/scenes/README.md) и [подготовку контента](utils/README.md#контент).

<details>
<summary><strong>Параметры сборки и пресеты CMake</strong></summary>

Когда платформенные зависимости подготовлены, проект можно настроить и собрать напрямую через CMake. В этом примере для Windows включены Vulkan и 2D-физика.

```powershell
cmake --preset windows -DUSE_OPENGL=OFF -DUSE_VULKAN=ON -DUSE_PHYSICS_2D=ON
cmake --build --preset windows-release --target IkigaiEngine
```

По умолчанию файлы сборки находятся в `build/<platform>/`, а её результаты — в `out/<platform>/<configuration>/`. Используйте `--list-presets` для просмотра доступных пресетов, `-DNAME=VALUE` для изменения параметров CMake и `--skip-setup` для работы с уже подготовленным окружением. Пресеты `core-windows`, `core-linux` и `core-mac` собирают самостоятельные библиотеки без графического SDK.

Редактор и читы включаются независимо. Для сборки Release с читами без редактора передайте лаунчеру `--use-editor off --use-cheats on` или задайте в CMake `-DUSE_EDITOR=OFF -DUSE_CHEATS=ON`. По умолчанию `USE_CHEATS=AUTO` включает читы в Debug на поддерживаемых платформах. CMake вычисляет `USE_IMGUI` по [этим двум флагам](src/engine/editorModule/EDITOR_EXTENSIONS_PLAN.md). Чтобы собрать игру без ImGui, отключите обе функции. На Quest редактор и читы недоступны.

**F2** открывает [панель читов](src/engine/cheatModule/CHEATS.md) в Edit, Play и самостоятельной игре. **F7** переключает атаки охраны на арене. Виджеты Lua и IkigaiScript добавляются через **Script Editor → New UI → cheats → Embed in Cheats panel**. Нативные команды работают и при отключённых скриптовых языках.

[Пресеты CMake](CMakePresets.json) · [Параметры по умолчанию](cmake/EngineOptions.cmake)

</details>

## Внешние игры для настольных платформ

Укажите `-DIKIGAI_GAME_PROJECT=/абсолютный/путь/к/игре` при настройке отдельного каталога сборки. CMake передаст проекту игры цель `IKIGAI_GAME_TARGET`. Игра добавляет свою точку входа, библиотеки и ресурсы. Без этого параметра собирается обычный редактор.

Передайте `CORE::PlatformContext` в `RunApplication`. Поле `game.initialScene` задаёт стартовую сцену, `game.mountContent` подключает ресурсы до выбора конвейера, а `game.update` получает текущую сцену и время кадра в секундах в главном потоке.

## Возможности

[Рендеринг](#рендеринг) · [Симуляция и игровой процесс](#симуляция-и-игровой-процесс) · [Движок и инструменты](#движок-и-инструменты)

Раскройте раздел, чтобы увидеть демо и ссылки на код. Доступность функций зависит от параметров сборки, графического API и оборудования.

### Рендеринг

<details>
<summary><strong>Настраиваемые конвейеры и граф рендеринга</strong></summary>

Для каждой сцены можно выбрать конвейер в JSON или переопределить его через `--pipeline`. Граф рендеринга вычисляет зависимости проходов и время жизни ресурсов, поддерживая переиспользование памяти временных ресурсов.

[Пример конвейера](assets/engine/renderPipeline/migrated.json) · [Компилятор графа](src/engine/renderModule/renderGraph/renderGraphCompiler.h)

В **Window → Render Graph Editor** выберите **Active → Arrange → Fit**. В [конвейере частиц](assets/game/renderPipeline/particles-demo.json) проследите путь `VectorColor` от `WorldParticles` через проход интерфейса до `Present`. Под графом виден порядок выполнения всех четырёх проходов.

![Граф проходов частиц, связи текстур и план выполнения в Render Graph Editor](screenshots/readme/render-graph.png)

</details>

<details>
<summary><strong>Прямой и отложенный рендеринг, PBR-материалы и тени</strong></summary>

Прямой и отложенный рендеринг поддерживают физически обоснованные материалы, освещение от окружения и карты теней. Материалы и шейдеры задаются ресурсами, поэтому для сцены можно настроить собственное затенение.

Выберите [кластерное освещение](src/engine/renderModule/renderGraph/clusteredLighting.cpp) в сцене или передайте `--pipeline /renderPipeline/clustered.json`. Пресет расширяет `migrated.json`. В настольном OpenGL, Vulkan, DirectX 12 и Metal compute-шейдер строит маски света для отложенного прохода и прозрачных поверхностей. Пакет шейдеров доступен на Windows, Linux, macOS и iOS. Для перспективной камеры вклад точечных источников и прожекторов плавно уменьшается до нуля на последних 10% конечного радиуса. По умолчанию режим выключен.

[Дескриптор PBR-материала](src/engine/renderModule/materials/pbrMaterialDescriptor.h)

[Инструменты освещения](assets/engine/renderPipeline/lighting-demo.json) поддерживают каскадные тени, мягкие тени PCSS и фоновое затенение GTAO. В **Layered Materials - Weathered Car** поверх бирюзовой краски проступает ржавчина. Сравните блики на капоте и потёртых кромках дверей.

![Слои краски и ржавчины на кузове бирюзового спорткара](screenshots/readme/weathered-car.jpg)

</details>

<details>
<summary><strong>Гибридная трассировка лучей</strong></summary>

На совместимых устройствах с Vulkan и DirectX 12 растеризация сочетается с аппаратной трассировкой теней, фонового затенения, отражений и диффузного глобального освещения. Для полной версии демо Pica Pica нужны настольный пакет ресурсов и GPU с поддержкой трассировки лучей в Vulkan.

[Описание демо Pica Pica](assets/game/scenes/pica-pica-demo.md) · [Реализация трассировки](src/engine/renderModule/gameRayTracing.cpp)

![Диорама Pica Pica с гибридным физически обоснованным рендерингом](screenshots/2.png)

</details>

<details>
<summary><strong>Глобальное освещение на экранных зондах</strong></summary>

Диффузное непрямое освещение рассчитывается по зондам в экранном пространстве с временной фильтрацией. В зависимости от конвейера экспериментальные режимы используют запросы трассировки лучей, зонды освещённости или подготовленные поля расстояний со знаком.

[Настройки экранных зондов](src/engine/renderModule/renderGraph/screenProbeSettings.h)

Откройте `scenes/screen-probe-room.json` с Vulkan, переключите **Indirect lighting** и сравните цвет пола у красной и зелёной стен.

![Сцена для проверки экранных зондов с красной и зелёной стенами, Vulkan](screenshots/readme/probe-room.jpg)

</details>

<details>
<summary><strong>GPU-driven рендеринг</strong></summary>

В сборках Windows с Vulkan или DirectX 12 GPU отбирает видимые объекты и формирует косвенные команды отрисовки обычных мешей.

[GPU-сцена](src/engine/renderModule/gpuScene.h)

</details>

<details>
<summary><strong>Виртуальная геометрия</strong></summary>

Модуль разбивает меши на кластеры в формате `.vmesh` и позволяет экспериментировать с выбором LOD по экранной ошибке, отсечением перекрытой геометрии и потоковой загрузкой страниц.

[Модуль виртуальной геометрии](src/engine/virtualGeometryModule)

Откройте `scenes/virtual-geometry-gallery.json` в Vulkan или DirectX 12. Выберите ракурс **Near** и режим **Color by → LOD level**. Подвигайте ползунок **LOD error** и проследите, как смещаются границы цветных участков на центральном кольце и меняется число треугольников. Остальные бэкенды выводят упрощённые меши.

![На центральном кольце видны зелёные и синие кластеры, на дальнем левом — синие и жёлтые](screenshots/readme/virtual-geometry.jpg)

**Зелёный** — LOD 0 (максимальная детализация), **синий** — LOD 1, **жёлтый** — LOD 2. Кадр снят в Vulkan при пороге ошибки 7,6 пикселя. На одном кольце одновременно видны несколько уровней детализации.

</details>

<details>
<summary><strong>Постобработка</strong></summary>

Среди проходов постобработки есть тональная компрессия HDR, bloom, SSAO, размытие в движении, световые лучи и сглаживание. В конвейере `/renderPipeline/post-volumes.json` камера смешивает экспозицию, цветовые LUT и виньетку при переходе между объёмами.

Подробнее о [зонах постобработки и цветокоррекции](src/engine/coreModule/ecs/systems/postProcessVolumeSystem.cpp), [проецируемых декалях](src/engine/renderModule/renderGraph/projectedDecals.cpp), [масштабе рендеринга, динамическом разрешении и TAAU](src/engine/renderModule/renderGraph/renderScale.h).

[Конвейер постобработки](assets/engine/renderPipeline/migrated-all-post.json)

</details>

<details>
<summary><strong>Масштабирование и генерация кадров</strong></summary>

В сборках Windows с Vulkan или DirectX 12 можно включить NVIDIA DLSS и AMD FSR при наличии соответствующих SDK и оборудования. В скрипте сборки есть независимые параметры `--dlss-sr`, `--fsr-sr`, `--dlss-fg` и `--fsr-fg`.

[Интеграция масштабирования](cmake/Upscalers.cmake)

</details>

<details>
<summary><strong>Ландшафт, атмосфера и погода</strong></summary>

В **Menu → Scenes → Alpine River** из пака `demo_meadow` русло и берега заданы слоями правок рельефа. Высота и крутизна склонов определяют, где лежит снег и где видны скалы.

![Излучина реки среди елей у подножия заснеженного хребта](screenshots/alpine-river.png)

Ландшафт делится на участки с разными уровнями детализации, а трава рисуется инстансами. В демо окружения есть водоём, небо, облака и дождь. Время суток, ветер и погоду можно менять прямо во время работы сцены.

[Демо окружения](assets/game/scenes/environment-demo.json) · [Модуль поверхностей](src/engine/surfaceModule)

![Рельеф, атмосфера и погода](screenshots/8.png)

Для больших миров **Scene Hierarchy → Streaming grid** загружает префабы по ячейкам и может [генерировать участки рельефа](src/engine/sceneModule/sceneStreaming.cpp) при перемещении камеры.

</details>

<details>
<summary><strong>2D-освещение, параллакс и тайловые карты</strong></summary>

В **Lantern Terrace** небо, горы и лес движутся на отдельных слоях параллакса. Фонари освещают дорожку, а столб отбрасывает тень. Откройте **Window → Tile painter**, выберите слой **Stone terrace** и кистью **1** закройте разрыв в мостовой. [2D-рендерер](src/engine/render2dModule/README.md) поддерживает анимированные спрайты, автотайлинг и коллизии тайлов при подключённой 2D-физике.

![Фонари, цветущая вишня и разрыв в каменной террасе](screenshots/readme/lantern-terrace.png)

</details>

<details>
<summary><strong>Послойный мех и симуляция волос</strong></summary>

В **Fur - Rabbit** измените **Fur length**, **Density** и **Shells**. На контурах ушей хорошо видно, как слои создают объём меха. Для длинных прядей откройте `scenes/hair-cards.json` из пака `hair`. [Система волос](src/engine/coreModule/ecs/systems/hairSolver.cpp) моделирует порывы ветра и контакт прядей с головой и плечами манекена.

![Послойный мех на ушах и спине кролика](screenshots/readme/shell-fur.jpg)

</details>

<details>
<summary><strong>Векторная графика и игровой интерфейс</strong></summary>

Интерфейс собирается из компонентов сцены и поддерживает масштабируемый SDF-текст, кривые Безье, градиенты, обводки и иерархическое отсечение.

В **Menu → Scenes → GUI - Responsive Settings** можно проверить [адаптивную раскладку Flex](src/engine/guiModule/ROADMAP.md#как-собрать-адаптивную-форму) из пакета `gui`. Измените ширину окна, включите контрастную тему или отрегулируйте громкость. [Привязки виджетов](src/engine/guiModule/ROADMAP.md#привязка-данных) меняют громкость шин Master, Music и SFX на время текущего сеанса.

В **Menu → Scenes → GUI - Inventory Grid** выберите предмет и измените ширину окна. [Сетка](src/engine/guiModule/ROADMAP.md#сетка-инвентаря) сохраняет выбор при изменении числа колонок. В обеих сценах кнопка в заголовке переключает [язык интерфейса](src/engine/guiModule/ROADMAP.md#локализация-игрового-ui) между русским и английским.

В **Menu → Scenes → GUI - World and Masks** попробуйте нажать на флажок наклонённой панели мышью или триггером контроллера Quest. Слева можно сравнить [маски ClipComponent](src/engine/guiModule/ROADMAP.md#фигурное-отсечение-и-ввод-в-3d), включая вогнутый контур и альфа-канал PNG.

[Демо векторного интерфейса](assets/game/scenes/gui-demo.json) · [Модуль векторной графики](src/engine/vectorGraphicsModule)

![Демо интерфейса с латиницей и кириллицей, SDF-текстом, кривыми, градиентами и отсечением](screenshots/3.png)

![Сетка инвентаря с выбранной картой и переключателем языка](screenshots/readme/inventory.png)

</details>

### Симуляция и игровой процесс

<details>
<summary><strong>Скелетная анимация, motion matching и перемещение персонажа</strong></summary>

В **Third Person - UE Motion Matching** движок подбирает анимации из набора Unreal Engine Game Animation Sample по текущей позе и намеченной траектории персонажа. Обратите внимание, как бегун ставит ноги при развороте и торможении.

![Манекен UE разгоняется, меняет направление и останавливается](screenshots/readme/motion-matching.gif)

[Модуль скелетной анимации](src/engine/skeletalModule) также поддерживает смешивание клипов в blend spaces и графы состояний. [Motion warping](src/engine/skeletalModule/motionWarping.cpp) корректирует движение корня, чтобы персонаж мог, например, сесть точно на стул. В **Facial Expressions** морфинг отвечает за мимику и артикуляцию.

[Настройка motion matching](src/engine/skeletalModule/MOTION_PROFILE.md) · [Демо перемещения](assets/game/third-person-traversal-demo.json) · [Подъём на уступ (GIF)](screenshots/4.gif)

</details>

<details>
<summary><strong>Анимация Spine и спрайты для разных направлений</strong></summary>

В [Directional Spine](screenshots/readme/directional-spine.jpg) сравните один и тот же цикл ходьбы с трёх сторон. Клипы можно смешивать и переключать через граф состояний. В **Layered Spine** можно поочерёдно скрывать части робота в восьми ракурсах. В **Directional Rig** вращайте отдельные кости и сравнивайте позы.

![Шагающий робот из Directional Spine синхронно показан с трёх сторон](screenshots/readme/directional-spine.gif)

</details>

<details>
<summary><strong>Двумерная физика</strong></summary>

Модуль 2D-физики рассчитывает контакты и ограничения твёрдых тел, а также поддерживает симуляцию мягких тел, ткани и жидкостей на частицах. Включите `-DUSE_PHYSICS_2D=ON`, чтобы открыть демо со стопкой тел в ортографической проекции.

[Демо 2D-физики](assets/game/scenes/physics-2d-demo.json) · [Модуль 2D-физики](src/engine/physics2dModule)

![Цветные двумерные тела падают и сталкиваются в ортографической проекции](screenshots/5.gif)

</details>

<details>
<summary><strong>Трёхмерная физика</strong></summary>

Модуль 3D-физики рассчитывает контакты и ограничения твёрдых тел и поддерживает симуляцию мягких тел, ткани и жидкостей на частицах. По умолчанию он включён через `USE_PHYSICS_3D`.

[Демо 3D-физики](assets/game/scenes/physics-3d-demo.json) · [Модуль 3D-физики](src/engine/physicsModule)

![Цветные кубы сталкиваются и разлетаются по платформе](screenshots/6.gif)

</details>

<details>
<summary><strong>Автомобили, волны и плавучесть</strong></summary>

Выберите **Menu → Scenes → Riviera Rush** и нажмите **F5**. В [гонке на время](assets_packs/demo_riviera/README.md) спуститесь к морю через шесть ворот и попробуйте обогнать призрака своего лучшего заезда. Зажмите **RT** или **W** для старта. Нажмите **Y** или **R**, чтобы начать заново. Рекорд, отсечки и призрак сохраняются между запусками для выбранного профиля.

Редактор читает [каталог демо](assets_packs/editor_ui/ui/demo-scenes.json) при открытии **Menu → Scenes**. Чтобы добавить сцену, задайте уникальное название `Label` и виртуальный путь `Scene`. Необязательные поля `RequiredAsset`, `Feature` и `RtPipeline` задают условия доступности. Чтобы увидеть изменения, откройте меню заново.

![Жёлтый автомобиль в заносе на прибрежной трассе Riviera Rush](screenshots/readme/riviera-rush.gif)

Чтобы опробовать настройки для спуска в редакторе, откройте [Vehicle proving ground](screenshots/readme/proving-ground.jpg) и выберите **Window → Vehicle workshop → Handling preset → Riviera Rush / downhill**. Измените настройки трансмиссии, подвески и сцепления шин, затем пройдите тот же поворот ещё раз.

В **Drifting Boat** лодка — твёрдое тело с включённым `FloatOnWater`. Проследите за наклоном носа, когда под корпусом проходит [волна](src/engine/coreModule/ecs/systems/waterSystem.cpp).

![Деревянная лодка на волнах](screenshots/readme/drifting-boat.gif)

</details>

<details>
<summary><strong>Активный ragdoll</strong></summary>

В **Knockdown - First Person** подойдите к «Ростку» и нажмите **F**, чтобы толкнуть его. Активный ragdoll старается удержать позу. При сильном толчке персонаж теряет равновесие, и физический движок рассчитывает падение.

![После толчка сиреневый «Росток» падает, перекатывается и встаёт](screenshots/readme/active-ragdoll.gif)

В **Third Person - Active Ragdoll** можно проверить удержание равновесия и подъём после падения на манекене UE.

[Управление в Knockdown](src/engine/skeletalModule/BODY_DYNAMICS.md) · [Система ragdoll](src/engine/coreModule/ecs/systems/ragdollSystem.cpp) · [Базовое демо](assets/game/scenes/ragdoll-demo.json) · [Пассивный ragdoll (GIF)](screenshots/7.gif)

</details>

<details>
<summary><strong>Разрушаемые меши</strong></summary>

Поддерживаемые меши можно разрезать во время работы сцены, превращая отделившиеся фрагменты в физические тела. Система поддерживает плоские срезы, подготовленные вогнутые меши и точки опоры.

[Модуль разрушения](src/engine/destructionModule)

Для первых разрезов откройте **Destruction Playground**. В [Destruction City](screenshots/readme/destruction-city.jpg) ракета выбивает часть кирпичного фасада. Проследите, как секции над витринами теряют опору и обрушиваются на улицу.

![Кирпичный фасад разрушается, секции верхних этажей падают на улицу](screenshots/readme/destruction-city.gif)

</details>

<details>
<summary><strong>Частицы</strong></summary>

Эмиттеры в мировом пространстве создают билборды или частицы с мешами, а эмиттеры в экранном пространстве подходят для двумерных эффектов.

[Демо частиц](assets/game/scenes/particles-demo.json) · [Модуль частиц](src/engine/particleModule)

В `vfx-demo.json` сравните непрерывный поток частиц с короткими выбросами, из которых складываются вспышка, ударная волна, огненный шар и осколки. В [редакторе частиц](src/engine/editorModule/particleEditor.cpp) настраиваются кривые, коллизии и обработка событий.

![Огонь, дым, повторяющийся взрыв и разряды молнии](screenshots/readme/particles.gif)

</details>

<details>
<summary><strong>Навигация, восприятие, деревья поведения и действия ввода</strong></summary>

Поведение ИИ задаётся через задачи, декораторы, сервисы и общую доску данных (blackboard). Клавиши и другие элементы управления привязываются к именованным действиям через ресурс настроек ввода.

[Модуль ИИ](src/engine/aiModule) · [Привязки ввода по умолчанию](assets/engine/Configs/input.input)

В **AI - Dynamic NavMesh** синий агент слышит маяк, ждёт открытия двери и огибает препятствия. В **AI - 3D Flight** поиск идёт по воксельной сетке, и агент может перелететь через стену. Во время игры откройте **Behavior Tree Editor → Live instance**, чтобы проследить за выполнением дерева. [Навигация и восприятие](src/engine/aiModule/README.md)

![Синий агент проходит через открывшуюся дверь к оранжевому маяку](screenshots/readme/navigation-gate.gif)

</details>

### Движок и инструменты

<details>
<summary><strong>ECS, сцены, префабы и рефлексия</strong></summary>

Логика движка организована в сущности, компоненты и системы. Иерархии сцен сериализуются, поддеревья можно сохранять как переиспользуемые префабы, а рефлексия открывает свойства компонентов для инструментов.

[Менеджер сцен](src/engine/sceneModule/sceneManager.h) · [Пример ECS](src/EcsDemo.h) · [Пример рефлексии](src/ReflectionDemo.h)

</details>

<details>
<summary><strong>Встроенный редактор</strong></summary>

В редакторе на ImGui есть иерархия сцены, инспектор компонентов, манипуляторы трансформаций, редактор материалов и работа с префабами с поддержкой отмены и повтора действий.

[Модуль редактора](src/engine/editorModule)

- **Animation Editor** объединяет ключевые кадры, скелетные клипы, звук и переключения камер на одной временной шкале.
- **Shader Graph Editor** позволяет собирать материалы из узлов, а **Procedural Content Graph** — задавать правила генерации.
- **[Visual Scripting Editor](src/engine/editorModule/VISUAL_SCRIPTING.md)** проверяет связи и типы, затем генерирует код на IkigaiScript.
- **Render Pass Inspector** и **Frame Debugger** позволяют изучать отдельные проходы и их результаты.

</details>

<details>
<summary><strong>Shader Editor · Правка GLSL в работающей сцене</strong></summary>

Откройте **Window → Shader Editor** или нажмите **Edit GLSL** в редакторе материалов. Для первой пробы в сцене `scenes/scene.json` откройте `/shaders/render/portable/startup.shader`. Выберите **FRAGMENT** и добавьте `Color.rgb = Color.bgr;` в конце `main`.

| Сочетание клавиш | Что изменится |
| --- | --- |
| **Ctrl+Enter** · Compile | Редактор проверит программу с несохранёнными правками, включая вложенные `#include`. Для совместимых программ доступен предпросмотр на сфере или плоскости. |
| **Ctrl+Shift+Enter** · Compile & Apply | В Edit и Play обновятся загруженные варианты программы и зависящие от них материалы. Цвет поменяется сразу у всех объектов с общим материалом. |
| **Ctrl+S** · Save | Редактор запишет активную вкладку на диск. Сохраните каждый изменённый файл, чтобы правки остались после перезапуска. |

Если компиляция завершится ошибкой или изменится структура uniform-буфера, сцена продолжит работать с прежними шейдерами. Нажмите на сообщение компилятора, чтобы перейти к строке с ошибкой. Чтобы вернуть прежний вид сцены, отмените правку в тексте и примените код повторно.

![Shader Editor с примером фрагментного шейдера, предпросмотром полосатой сферы и результатом Compile & Apply](screenshots/readme/shader-editor.png)

[Редактирование GLSL и применение к сцене](src/engine/editorModule/SHADER_EDITOR.md)

</details>

<details>
<summary><strong>Lighting Bake · Запекание освещения текущей сцены в Blender Cycles</strong></summary>

1. В режиме Edit откройте **Window → Lighting Bake**. Укажите Blender и доступный для записи пак. В расчёт попадут и несохранённые изменения сцены.
2. На вкладке **Scene** выберите статическую геометрию. Для движущихся объектов настройте сетку через **Probes → Fit selected geometry**, для статических поверхностей включите **Lightmaps**, для локальных отражений выберите пробы в **Reflections**. Параметр **Generate UV2 in derived models** создаёт развёртку в копиях моделей.
3. Нажмите **Validate**. Если граф рендеринга несовместим, включите **Use compatible deferred profile** и повторите проверку. Запустите **Bake**.
4. Сравните **Original** и **Baked** с одной камеры. В стандартном профиле режим **Indirect only** показывает отдельно непрямой диффузный свет. **Apply to scene** добавит одну команду в историю отмены. Сохраните сцену отдельно.

![Предпросмотр запечённого освещения двора и границы сетки из 6 × 3 × 6 проб в Lighting Bake](screenshots/readme/lighting-probes.png)

Включите в поставку весь каталог созданной версии и её зависимости, в том числе пак `baked_lighting`. Игра загружает результат без Blender и редактора.

[Настройки запекания, предпросмотр и поставка](src/engine/editorModule/LIGHTING_BAKE.md)

</details>

<details>
<summary><strong>Подключение ИИ-агента к редактору через MCP</strong></summary>

Попросите агента прочитать интенсивность выделенной лампы, измените значение в инспекторе и повторите запрос. В настольном редакторе есть локальный сервер Model Context Protocol (MCP). Через него агент видит изменения в открытой сцене ещё до сохранения.

Выберите профиль рядом с **Start MCP** и запустите сервер. **Read Only** позволяет исследовать сцену. **Edit Scene** добавляет изменение интенсивности точечных источников света и Undo/Redo для команд агента. **Extended** открывает создание и удаление объектов, правки трансформаций, логи, профилирование и снимки сцены. Перед сменой профиля отключите клиентов кнопкой **Stop MCP**.

![Выбор профиля MCP в верхней строке меню Ikigai Editor](screenshots/readme/editor-mcp.png)

[Подключить Codex, Claude Code или локальную модель через Ollama или LM Studio](src/engine/editorModule/mcp/CONNECT.md) · [Справочник инструментов](src/engine/editorModule/mcp/README.md)

</details>

<details>
<summary><strong>Cheats · Самостоятельное меню с виджетами на Lua и IkigaiScript</strong></summary>

Нажмите **F2**, чтобы увидеть команды текущей сцены. Пока панель принимает ввод с клавиатуры и мыши, игра продолжается. Ищите команды по имени, категории или ID. Запрос `Scripts` оставит только встроенные виджеты. Повторное нажатие **F2** закроет панель.

Панель, горячие клавиши и скрипты используют общий реестр команд. В примере кнопки на Lua меняют покрытие автомобиля, а IkigaiScript читает те же значения и рисует три индикатора. Штатные элементы управления работают и при отключённых языках и `USE_JSON_VIEWS`.

![Самостоятельная игра с панелью F2, штатными настройками покрытия автомобиля, кнопками на Lua и индикаторами на IkigaiScript](screenshots/readme/cheats.png)

[Команды читов и примеры скриптов](src/engine/cheatModule/CHEATS.md)

</details>

<details>
<summary><strong>Lua, IkigaiScript и окна инструментов в JSON</strong></summary>

Включите `USE_JSON_VIEWS` и хотя бы один язык через `USE_LUA` или `USE_IKIGAI_SCRIPT`. Откройте **Window → Script Editor → New UI**, задайте уникальный ID и выберите область действия. Окна `editor` работают в Edit, для `cheats` нужны читы, а `shared` доступны в Edit и в игре с читами.

Выберите `cheats` и **Embed in Cheats panel (F2)**, чтобы создать шаблон с `UI.RegisterCheat`. Сохраните его по **Ctrl+S** в `/scripts/ui/windows/cheats/`. Для доступа к реестру передайте `"cheats"` четвёртым аргументом. Можно также открыть отдельное окно через `UI.RegisterWindow` или [встроить свой виджет в JSON](src/engine/imguiViewsModule/SCRIPT_WIDGETS.md).

![В Script Editor открыт код на Lua, который рисует кнопки раздела Finish presets на соседней панели читов](screenshots/readme/script-widgets.png)

Чтобы вернуть закрытое окно или посмотреть ошибки скрипта, откройте **UI Views** по **F8** в Edit или **F6** в Play и самостоятельной игре с читами. В игре **F8** остаётся доступной для управления ареной.

[Модуль скриптов](src/engine/scriptModule) · [Модуль JSON-окон](src/engine/imguiViewsModule)

Откройте **Window → Script Editor** или дважды щёлкните по файлу `.lua` или `.ik` в Asset Browser. **Ctrl+S** сохраняет изменения, **Ctrl+Shift+S** создаёт копию в `/scripts/`. Файлы `.generated.ik` доступны только для чтения.

При `USE_IKIGAI_SCRIPT=ON` клавиша **F9** ставит точку останова в открытом файле `.ik`. **Debug** запускает буфер отдельно от сцены. **F11** выполняет шаг с заходом в вызов, **F10** — с обходом, **Shift+F11** — с выходом. Выберите кадр стека, чтобы проверить переменные и выражения.

В **Play** отладчик работает с экземплярами скриптов в сцене. Сохраните исходник и оставьте его открытым. Отладчик запомнит значения перед выполнением строки, а сцена остановится в конце кадра. На панели сцены можно продолжить выполнение или сделать один шаг по кадрам.

**Предварительная компиляция IkigaiScript (AOT)** создаёт байткод для виртуальной машины. При `USE_IKIGAI_SCRIPT=ON` компилятор доступен как отдельная цель в нативной сборке. Пример для Windows из корня проекта

```powershell
cmake --build build/windows --config Release --target IkigaiScriptCompiler
./build/windows/tools/Release/IkigaiScriptCompiler.exe assets/game/scripts/Controller.ik build/windows/stage/scripts/Controller.ikbc
```

Включите полученный файл в ресурсы игры или соответствующий пак по виртуальному пути `/scripts/Controller.ikbc`. Каталог `stage` автоматически не монтируется. Укажите `"Path": "Controller.ikbc"` в `IkigaiScriptComponent`. Для предиката укажите полный виртуальный путь в `Path`, для JSON-окна с `backend: "ikigai"` — в `controller.path`.

Формат выбирается явно. Для компонента имена `Controller` и `Controller.ik` по-прежнему загружают исходник. При выборе `.ikbc` исходник не нужен, а при ошибке загрузки движок сообщит о ней без переключения на `.ik`. Для горячей перезагрузки пересоберите сам `.ikbc`. Используйте доверенные файлы, собранные компилятором той же версии движка. При обновлении виртуальной машины пересоберите байткод. Компилятор записывает IKBC v6 для блоков с картой исходного кода и v5 для остальных. Загрузчик принимает версии с 1 по 6. Компилятору нужны имена нативных модулей, чтобы отличать их функции от методов объектов. При добавлении модуля в движок зарегистрируйте его имя также в `utils/tools/ikigaiScriptCompiler.cpp`. Импортируемые модули поставляются отдельно.

</details>

<details>
<summary><strong>Пространственный звук</strong></summary>

SoLoud обеспечивает двумерный и позиционный 3D-звук, потоковое воспроизведение и шины микширования.

[Аудиомодуль](src/engine/audioModule)

</details>

<details>
<summary><strong>Виртуальная файловая система, пакеты ресурсов и профили игроков</strong></summary>

Виртуальная файловая система монтирует базовые ресурсы и пакеты возможностей под общими путями. Сервис доставки контента работает с ZIP-пакетами и обновлениями, а профили игроков хранят изменяемые данные отдельно от смонтированных ресурсов.

[Сервис доставки контента](src/engine/resourceModule/contentService.h) · [Профили игроков](src/engine/resourceModule/playerProfile.h) · [Синхронизация ресурсов](utils/assets/sync_packs.py)

</details>

<details>
<summary><strong>Сеть</strong></summary>

На нативных платформах доступны TCP и UDP, а поддерживаемые нативные и браузерные сборки могут работать с HTTP и WebSocket. Для HTTPS и WSS в нативных сборках используется опциональная интеграция с OpenSSL.

[Игровая сеть](src/engine/networkModule/README.md) поддерживает авторитетный UDP-сервер, репликацию позы и скорости, интерполяцию удалённых игроков, локальное предсказание и сверку с сервером. Сервер делает 50 шагов симуляции и отправляет 25 полных снимков в секунду.

[Сетевой модуль](src/engine/networkModule) · [Параметры сборки сетевого модуля](cmake/Networking.cmake)

</details>

<details>
<summary><strong>Meta Quest и OpenXR</strong></summary>

Версия для Quest использует OpenXR для VR-рендеринга и ввода с контроллеров. В каждый APK входит один графический бэкенд. Для отладочной сборки Vulkan под автономный Quest 3 без сетевых зависимостей выполните

```sh
python run_vs.py -p quest -g vulkan -t Debug -D USE_NETWORK=OFF -o out/quest-vulkan --build
```

Отладочный APK собран с NDK 28.2.13676358 и CMake 3.31.6. По умолчанию версии выбирает Gradle, их можно задать в сгенерированном проекте.

Для GLES укажите `-g opengl`. Версия Vulkan требует API 1.3, dynamic rendering, synchronization2 и `XR_KHR_vulkan_enable2`. GPU выбирает среда OpenXR. По умолчанию каждый глаз рисуется отдельным проходом. В `/Configs/render.json` можно задать `xrSamples` равным 1 (по умолчанию), 2 или 4. Режим `xrMultiview` по умолчанию выключен. Его можно пробовать со стартовым forward-шейдером и GUI. Остальным вершинным шейдерам нужен выбор матриц по `gl_ViewIndex`. Для фиксированной фовеации (`foveation` со значением `Low`, `Medium` или `High`) нужна поддержка OpenXR и карт плотности фрагментов. Перед совместным включением этих опций проверьте стерео, время кадра и расход памяти на шлеме.

[Сборка для Quest](cmake/quest/CMakeLists.txt) · [Ввод через OpenXR](src/engine/windowModule/window/oxrInput.cpp)

</details>

<details>
<summary><strong>Профилирование, журнал и захват кадра</strong></summary>

В редакторе можно смотреть тайминги кадра и журнал. Сервис захвата сохраняет кадр или именованную цель рендеринга в PNG. Для Windows есть отдельная опциональная утилита сбора отчётов о сбоях.

[Профилировщик](src/engine/profilerModule) · [Сервис захвата](src/engine/captureModule) · [Утилита сбора отчётов](testModule/tools/crashReporter)

</details>

## Платформы

| Платформа | OpenGL | Vulkan | DirectX 12 | Metal | OpenGL ES | WebGL 2 | `-p` |
| --- | :---: | :---: | :---: | :---: | :---: | :---: | --- |
| Windows | ✅ | ✅ | ✅ | — | — | — | `win` |
| Linux | ✅ | ✅ | — | — | — | — | `linux` |
| macOS | ✅ | ✅ | — | ✅ | — | — | `mac` |
| iOS | — | — | — | ✅ | ✅ | — | `ios` |
| Android | — | — | — | — | ✅ | — | `android` |
| Meta Quest | — | ✅ | — | — | ✅ | — | `quest` |
| Web | — | — | — | — | — | ✅ | `web` |

- **macOS** поддерживает Vulkan через MoltenVK.
- **Android** поддерживает OpenGL ES 3.0, 3.1 и 3.2. Для выбора версии передайте в `--esVer` значение `3`, `3.1` или `3.2`.
- **Meta Quest** использует OpenXR с OpenGL ES 3.2 или Vulkan 1.3+.
- Для **Web** Emscripten компилирует движок в WebAssembly. За отрисовку отвечает WebGL 2.

Vulkan, DirectX 12 и Metal по умолчанию используют `--render-executor=pipelined` с двумя кадрами в работе. Для OpenGL выбран `immediate`. Явный выбор режима в CLI или `render.json` имеет приоритет. Конвейер позволяет CPU готовить кадр, пока GPU выполняет предыдущий. За подготовку отрисовки сцены на GPU в Windows отвечает отдельная опция `USE_GPU_DRIVEN` для Vulkan и DirectX 12.

Параметр `-p` задаёт платформу сборки, а `-g` выбирает графические бэкенды, которые войдут в неё. При запуске `--render-backend=<backend>` выбирает один из собранных бэкендов и переопределяет настройку из `/Configs/render.json`. Для Android и Quest можно задать `--abi`. Для Web параметр `--run` открывает готовую сборку через локальный инструмент Emscripten.

## Структура репозитория

| Путь | Что здесь находится |
| --- | --- |
| [`src/engine/`](src/engine) | Модули движка, включая рендеринг, ECS, физику и инструменты |
| [`assets/game/scenes/`](assets/game/scenes) | Демо-сцены, которые можно открыть в редакторе или через `--scene` |
| [`assets/`](assets) и [`assets_packs/`](assets_packs) | Базовые и игровые ресурсы, платформенные пакеты возможностей и демо |
| [`cmake/modules/`](cmake/modules) | Явные списки исходников модулей и графических бэкендов |
| [`testModule/`](testModule) | Опциональные тесты и инструменты, включая отдельную утилиту сбора отчётов о сбоях на Windows |

В отчёте об ошибке укажите платформу, графический бэкенд и сцену или шаги воспроизведения. Форматируйте изменения в C++ по [`.clang-format`](.clang-format) и добавляйте новые файлы движка в список исходников соответствующего CMake-модуля.

## Благодарности

Спасибо авторам этих проектов:

- [diharaw/animation-system](https://github.com/diharaw/animation-system)
- [diharaw/hybrid-rendering](https://github.com/diharaw/hybrid-rendering)
- [MxEngine](https://github.com/asc-community/MxEngine)
- [im-neo-sequencer](https://gitlab.com/GroGy/im-neo-sequencer)
- [Overload](https://github.com/Overload-Technologies/Overload)
- [skygfx](https://github.com/okhmanyuk-ev/skygfx)
- [mtrebi/memory-allocators](https://github.com/mtrebi/memory-allocators) — реализации аллокаторов памяти.
- [GLM](https://github.com/g-truc/glm), [webgl-noise](https://github.com/ashima/webgl-noise) — основа реализации симплексного шума.

## Лицензия

Ikigai Engine распространяется по [лицензии MIT](LICENSE).
