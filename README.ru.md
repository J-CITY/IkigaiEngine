<p align="center">
  <img src="screenshots/logo.png" width="300" alt="Логотип Ikigai Engine">
</p>

# Ikigai Engine

Ikigai Engine — кроссплатформенный игровой движок на C++20 и учебный проект по графике реального времени, симуляции и архитектуре движков. Можно изучить реализацию, открыть демонстрационную сцену во встроенном редакторе или сменить конвейер рендеринга и посмотреть, как изменится кадр.

[Быстрый старт](#быстрый-старт) · [Возможности](#возможности) · [Платформы](#платформы) · [Структура репозитория](#структура-репозитория) · [English](README.md)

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

Эти команды из корня репозитория собирают версию с OpenGL и открывают стартовую сцену с кубом.

```powershell
.\run.cmd run_vs.py -p win -g opengl --build -t Release
.\out\windows\Release\IkigaiEngine.exe --render-backend=opengl
```

Для запуска достаточно `assets/`. Команда `run.cmd utils/assets/sync_packs.py init` подключает шейдеры и описания демо. Команда `run.cmd utils/assets/sync_packs.py install demo_sponza` скачивает опубликованный архив демо, а `install --all` — все архивы. [Подготовка контента](utils/README.md#контент)

На Linux используйте `sh ./run.sh run_vs.py -p linux -g opengl --build -t Release`. На macOS используйте `sh ./run.sh run_vs.py -p mac -g metal --build -t Release`. Скрипты запуска подготавливают Python-окружение с зафиксированными версиями пакетов, платформенные зависимости и ресурсы.

Для переключения между демо откройте **Menu → Scenes** в редакторе. Запустите движок с `--help`, чтобы увидеть параметры запуска, или передайте скрипту запуска `run_vs.py --help`, чтобы увидеть параметры сборки.

<details>
<summary><strong>Параметры сборки и пресеты CMake</strong></summary>

Когда платформенные зависимости подготовлены, проект можно настроить и собрать напрямую через CMake. В этом примере для Windows включены Vulkan и 2D-физика.

```powershell
cmake --preset windows -DUSE_OPENGL=OFF -DUSE_VULKAN=ON -DUSE_PHYSICS_2D=ON
cmake --build --preset windows-release --target IkigaiEngine
```

По умолчанию файлы сборки находятся в `build/<platform>/`, а её результаты — в `out/<platform>/<configuration>/`. Используйте `--list-presets` для просмотра доступных пресетов, `-DNAME=VALUE` для изменения параметров CMake и `--skip-setup` для работы с уже подготовленным окружением. Пресеты `core-windows`, `core-linux` и `core-mac` собирают самостоятельные библиотеки без графического SDK.

[Пресеты CMake](CMakePresets.json) · [Параметры по умолчанию](cmake/EngineOptions.cmake)

</details>

## Возможности

Раскройте нужный раздел, чтобы прочитать описание, перейти к исходникам или демо и посмотреть кадры, если они есть. Доступность функций зависит от параметров сборки, графического бэкенда и возможностей устройства.

### Рендеринг

<details>
<summary><strong>Настраиваемые конвейеры и граф рендеринга</strong></summary>

Для каждой сцены можно выбрать конвейер в JSON или переопределить его через `--pipeline`. Граф рендеринга вычисляет зависимости проходов и время жизни ресурсов, поддерживая переиспользование памяти временных ресурсов.

[Пример конвейера](assets/engine/renderPipeline/migrated.json) · [Компилятор графа](src/engine/renderModule/renderGraph/renderGraphCompiler.h)

![Демо конвейера рендеринга с тремя затенёнными кубами и панелью движка](screenshots/1.png)

</details>

<details>
<summary><strong>Прямой и отложенный рендеринг, PBR-материалы и тени</strong></summary>

Прямой и отложенный рендеринг поддерживают физически обоснованные материалы, освещение от окружения и карты теней. Материалы и шейдеры задаются ресурсами, поэтому для сцены можно настроить собственное затенение.

Выберите [кластерное освещение](assets_packs/clustered_lighting/renderPipeline/clustered.json) в сцене или передайте `--pipeline /renderPipeline/clustered.json`. Пресет расширяет `migrated.json`. В настольном OpenGL, Vulkan, DirectX 12 и Metal compute-шейдер строит маски света для отложенного прохода и прозрачных поверхностей. Пакет шейдеров доступен на Windows, Linux, macOS и iOS. Для перспективной камеры вклад точечных источников и прожекторов плавно уменьшается до нуля на последних 10% конечного радиуса. По умолчанию режим выключен.

[Дескриптор PBR-материала](src/engine/renderModule/materials/pbrMaterialDescriptor.h) · [Конвейер освещения](assets/engine/renderPipeline/lighting-demo.json)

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

</details>

<details>
<summary><strong>Постобработка</strong></summary>

Среди проходов постобработки есть тональная компрессия HDR, bloom, SSAO, размытие в движении, световые лучи и сглаживание. В конвейере `/renderPipeline/post-volumes.json` камера смешивает экспозицию, цветовые LUT и виньетку при переходе между объёмами.

На настольных платформах запустите `--scene=scenes/material-studio.json`, чтобы сравнить [материалы, декали и профили постобработки](docs/post-process-volumes.md). Для регулировки нагрузки на GPU доступны [внутренний масштаб, динамическое разрешение и TAAU](docs/render-scale.md).

[Конвейер постобработки](assets/engine/renderPipeline/migrated-all-post.json)

</details>

<details>
<summary><strong>Масштабирование и генерация кадров</strong></summary>

В сборках Windows с Vulkan или DirectX 12 можно включить NVIDIA DLSS и AMD FSR при наличии соответствующих SDK и оборудования. В скрипте сборки есть независимые параметры `--dlss-sr`, `--fsr-sr`, `--dlss-fg` и `--fsr-fg`.

[Интеграция масштабирования](cmake/Upscalers.cmake)

</details>

<details>
<summary><strong>Ландшафт, атмосфера и погода</strong></summary>

Ландшафт делится на участки с разными уровнями детализации, а трава рисуется инстансами. В демо окружения есть водоём, небо, облака и дождь. Время суток, ветер и погоду можно менять прямо во время работы сцены.

[Демо окружения](assets/game/scenes/environment-demo.json) · [Модуль поверхностей](src/engine/surfaceModule)

![Terrain, atmosphere, and weather](screenshots/8.png)

</details>

<details>
<summary><strong>Векторная графика и игровой интерфейс</strong></summary>

Интерфейс собирается из компонентов сцены и поддерживает масштабируемый SDF-текст, кривые Безье, градиенты, обводки и иерархическое отсечение.

В **Menu → Scenes → GUI - Responsive Settings** можно проверить [адаптивную раскладку Flex](src/engine/guiModule/ROADMAP.md#как-собрать-адаптивную-форму) из пакета `gui`. Измените ширину окна, включите контрастную тему или отрегулируйте громкость. [Привязки виджетов](src/engine/guiModule/ROADMAP.md#привязка-данных) меняют громкость шин Master, Music и SFX на время текущего сеанса.

В **Menu → Scenes → GUI - Inventory Grid** выберите предмет и измените ширину окна. [Сетка](src/engine/guiModule/ROADMAP.md#сетка-инвентаря) сохраняет выбор при изменении числа колонок. В обеих сценах кнопка в заголовке переключает [язык интерфейса](src/engine/guiModule/ROADMAP.md#локализация-игрового-ui) между русским и английским.

В **Menu → Scenes → GUI - World and Masks** попробуйте нажать на флажок наклонённой панели мышью или триггером контроллера Quest. Слева можно сравнить [маски ClipComponent](src/engine/guiModule/ROADMAP.md#фигурное-отсечение-и-ввод-в-3d), включая вогнутый контур и альфа-канал PNG.

[Демо векторного интерфейса](assets/game/scenes/gui-demo.json) · [Модуль векторной графики](src/engine/vectorGraphicsModule)

![Демо интерфейса с латиницей и кириллицей, SDF-текстом, кривыми, градиентами и отсечением](screenshots/3.png)

</details>

### Симуляция и игровой процесс

<details>
<summary><strong>Скелетная анимация и перемещение персонажа</strong></summary>

[Симуляция волос](docs/hair.md) управляет карточками волос и цепочками костей. В [сцене с манекеном](assets_packs/hair/scenes/hair-cards.json) пряди реагируют на порывы ветра и огибают голову и плечи.

Клипы скелетной анимации смешиваются в blend spaces и переключаются графами состояний. Настольное демо от третьего лица использует контроллер персонажа и систему анимации для передвижения, перепрыгивания препятствий и подтягивания на уступы.

[Модуль скелетной анимации](src/engine/skeletalModule) · [Демо-сцена от третьего лица](assets/game/third-person-traversal-demo.json)

![Персонаж от третьего лица хватается за уступ и забирается наверх](screenshots/4.gif)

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
<summary><strong>Ragdoll-физика</strong></summary>

Движение скелета персонажа рассчитывается набором связанных трёхмерных тел. Компонент ragdoll позволяет переключить персонажа с анимации на физическую симуляцию.

[Демо ragdoll](assets/game/scenes/ragdoll-demo.json) · [Система ragdoll](src/engine/coreModule/ecs/systems/ragdollSystem.cpp)

![Два шарнирных манекена падают рядом со ступенчатой платформой](screenshots/7.gif)

</details>

<details>
<summary><strong>Разрушаемые меши</strong></summary>

Поддерживаемые меши можно разрезать во время работы сцены, превращая отделившиеся фрагменты в физические тела. Система поддерживает плоские срезы, подготовленные вогнутые меши и точки опоры.

[Модуль разрушения](src/engine/destructionModule)

</details>

<details>
<summary><strong>Частицы</strong></summary>

Эмиттеры в мировом пространстве создают билборды или частицы с мешами, а эмиттеры в экранном пространстве подходят для двумерных эффектов.

[Демо частиц](assets/game/scenes/particles-demo.json) · [Модуль частиц](src/engine/particleModule)

</details>

<details>
<summary><strong>Деревья поведения и действия ввода</strong></summary>

Поведение ИИ задаётся через задачи, декораторы, сервисы и общую доску данных (blackboard). Клавиши и другие элементы управления привязываются к именованным действиям через ресурс настроек ввода.

[Модуль ИИ](src/engine/aiModule) · [Привязки ввода по умолчанию](assets/engine/Configs/input.input)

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

</details>

<details>
<summary><strong>Lua, IkigaiScript и окна инструментов в JSON</strong></summary>

К сценам можно подключать компоненты на Lua и IkigaiScript. Окна редактора и отладки описываются в JSON, а их контроллеры пишутся на C++, Lua или IkigaiScript. В сборках с поддержкой JSON-окон клавиша **F8** открывает менеджер окон.

[Модуль скриптов](src/engine/scriptModule) · [Модуль JSON-окон](src/engine/imguiViewsModule)

**Предварительная компиляция IkigaiScript (AOT)** создаёт байткод для виртуальной машины. При `USE_IKIGAI_SCRIPT=ON` компилятор доступен как отдельная цель в нативной сборке. Пример для Windows из корня проекта

```powershell
cmake --build build/windows --config Release --target IkigaiScriptCompiler
./build/windows/tools/Release/IkigaiScriptCompiler.exe assets/game/scripts/Controller.ik build/windows/stage/scripts/Controller.ikbc
```

Включите полученный файл в ресурсы игры или соответствующий пак по виртуальному пути `/scripts/Controller.ikbc`. Каталог `stage` автоматически не монтируется. Укажите `"Path": "Controller.ikbc"` в `IkigaiScriptComponent`. Для предиката укажите полный виртуальный путь в `Path`, для JSON-окна с `backend: "ikigai"` — в `controller.path`.

Формат выбирается явно. Для компонента имена `Controller` и `Controller.ik` по-прежнему загружают исходник. При выборе `.ikbc` исходник не нужен, а при ошибке загрузки движок сообщит о ней без переключения на `.ik`. Для горячей перезагрузки пересоберите сам `.ikbc`. Используйте доверенные файлы, собранные компилятором той же версии движка. При обновлении виртуальной машины пересоберите байткод. Компилятор записывает IKBC v5. Загрузчик принимает версии с 1 по 5. Компилятору нужны имена нативных модулей, чтобы отличать их функции от методов объектов. При добавлении модуля в движок зарегистрируйте его имя также в `utils/tools/ikigaiScriptCompiler.cpp`. Импортируемые модули поставляются отдельно.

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

| Платформа | Графические API | Значение для скрипта сборки |
| --- | --- | --- |
| Windows | OpenGL, Vulkan, DirectX 12 | `win` |
| Linux | OpenGL, Vulkan | `linux` |
| macOS | Metal, Vulkan через MoltenVK, OpenGL | `mac` |
| iOS | Metal, OpenGL ES | `ios` |
| Android | OpenGL ES 3.0 / 3.1 / 3.2 | `android` |
| Meta Quest | OpenGL ES 3.2 или Vulkan 1.3+ с OpenXR | `quest` |
| Web | WebGL 2 через Emscripten / WebAssembly | `web` |

Vulkan, DirectX 12 и Metal по умолчанию используют `--render-executor=pipelined` с двумя кадрами в работе. Для OpenGL выбран `immediate`. Явный выбор режима в CLI или `render.json` имеет приоритет. Конвейер позволяет CPU готовить кадр, пока GPU выполняет предыдущий. За подготовку отрисовки сцены на GPU в Windows отвечает отдельная опция `USE_GPU_DRIVEN` для Vulkan и DirectX 12.

Параметр `-p` задаёт платформу сборки, а `-g` выбирает графические бэкенды, которые войдут в неё. При запуске `--render-backend=<backend>` выбирает один из собранных бэкендов и переопределяет настройку из `/Configs/render.json`. Для Android и Quest можно задать `--abi`. Версия `--esVer` выбирается для Android. Для Web параметр `--run` открывает готовую сборку через локальный инструмент Emscripten.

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
