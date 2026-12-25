# Подключение Codex к Ikigai Editor

M0–M3 дают доступ на чтение к текущей сцене в памяти редактора. Сохранение сцены перед запросом не требуется. Сервер работает внутри редактора. Окна чата в движке нет.

## Быстрый запуск на Windows

Из корня проекта с установленным Codex CLI и Python 3 запустите

```powershell
python utils/tools/editor_mcp.py
```

Скрипт открывает `out/editor-mcp/Debug/IkigaiEngine.exe` на сцене `scenes/multi-light-demo.json`, дожидается ответа редактора после загрузки и запускает интерактивную сессию Codex в корне проекта. Другую сборку или сцену можно передать через `--editor` и `--scene`. Если токен отсутствует, скрипт создаёт случайный токен для дочерних процессов. Пользовательский конфиг Codex остаётся прежним. При выходе из Codex редактор остаётся открыт. Чтобы иметь возможность подключиться повторно, заранее задайте токен в родительском терминале по инструкции ниже.

Пример запроса для Codex

> Через MCP ikigai найди OmniLamp в открытой сцене. Прочитай PointLight.Intensity, покажи текущую ревизию и объясни, доступна ли запись. Используй только инструменты редактора.

В поставляемом примере интенсивность равна 24. Можно вручную изменить значение в инспекторе и повторить запрос без сохранения. Инструменты MCP считают содержимое сцены данными. Права Codex на файлы и терминал настраиваются отдельно.

## Сборка

```powershell
cmake --preset windows -B build/editor-mcp -DENGINE_RUNTIME_OUTPUT_DIRECTORY="$PWD/out/editor-mcp" -DUSE_EDITOR=ON -DUSE_NETWORK=ON -DUSE_EDITOR_MCP=ON -DIKIGAI_NETWORK_TLS=OFF -DIKIGAI_BUILD_TEST_MODULE=OFF -DUSE_OPENGL=ON -DUSE_VULKAN=OFF -DUSE_DX12=OFF
cmake --build build/editor-mcp --config Debug --target IkigaiEngine --parallel 2
```

Для сборки с ограниченной памятью можно задать `$env:_CL_='/MP4'` в терминале перед сборкой MSVC. Опция TLS в примере отключена только для этой конфигурации. Для существующих HTTPS-клиентов оставьте её как в своей сборке. C++ API компилируется с редактором и без сети. Сервер по умолчанию исключён из сборки. Включение требует desktop, `USE_EDITOR` и `USE_NETWORK`.

## Подключение к уже запущенному редактору

При старте редактор проверяет `IKIGAI_EDITOR_MCP_CONFIG`. Слушатель по умолчанию закрыт даже в сборке с MCP. Конфигурация читается однократно. Если процесс был запущен без этой переменной, потребуется перезапуск. В PowerShell 7 из корня проекта можно запустить редактор и подключаться к нему из того же терминала

```powershell
$env:IKIGAI_EDITOR_MCP_CONFIG = (Resolve-Path src/engine/editorModule/mcp/readOnly.json).Path
$env:IKIGAI_EDITOR_MCP_TOKEN = [Convert]::ToBase64String([Security.Cryptography.RandomNumberGenerator]::GetBytes(32))
Start-Process -FilePath ./out/editor-mcp/Debug/IkigaiEngine.exe -ArgumentList '--scene=scenes/multi-light-demo.json' -WorkingDirectory $PWD
python utils/tools/editor_mcp.py --connect-only
```

Для другой копии редактора создайте локальную копию [readOnly.json](readOnly.json) с отдельным портом и именем переменной токена. Передайте её через `--config`. Держите сам секрет в окружении, не записывайте в JSON или репозиторий.

Для клиента с постоянной настройкой MCP можно использовать такой фрагмент `config.toml`. Клиент должен унаследовать ту же переменную окружения с токеном при запуске.

```toml
[mcp_servers.ikigai]
url = "http://127.0.0.1:8765/mcp"
bearer_token_env_var = "IKIGAI_EDITOR_MCP_TOKEN"
```

## Контракт Editor API v1

| Инструмент | Аргументы | Что возвращает |
|---|---|---|
| `editor_get_status` | `{}` | Экземпляр, режим, виртуальный путь и `sceneRef`, ревизию истории, dirty, transient |
| `editor_get_selection` | `sceneRef` | Ссылки в порядке выделения, последняя в `primary`. Для пустого выделения приходит `null` |
| `scene_list_objects` | `sceneRef`, опционально `parentId`, `nameContains`, `limit`, `cursor` | Строки иерархии. Корни имеют `parentId = -1` |
| `scene_get_object` | `sceneRef`, `objectRef` | Имя, ID, видимость, активность, компоненты, принадлежность префабу или стримингу |
| `component_describe` | `sceneRef`, `component` | Опубликованные свойства с типами, единицами и доступом |
| `component_get_property` | `sceneRef`, `objectRef`, `component`, `property` | Живое значение, `propertyRef`, `writable: false`, `reason: "read_only"` |

Значения доступны для `PointLight` (`Intensity`, `Color`) и `TransformComponent` (`LocalPosition`, `LocalRotation` в градусах, `LocalScale`). Другие канонические компоненты могут вернуть пустой список свойств. Запись, запуск кода и операции с файлами через этот сервер отсутствуют.

- Сначала получите статус. Чтение сцены доступно в режиме `editing`. В Play, Pause и во время загрузки доступен статус. Во время жеста или ввода данные помечаются `transient`.
- Для следующей страницы передайте `nextCursor` как `cursor` с теми же фильтрами. Остановка только при `null`. По умолчанию выдаётся до 50 строк, максимум 100. Просматривается до 512 объектов за вызов, поэтому возможна пустая страница с продолжением. Для большого выделения выдаются последние 100 ссылок. Признак `truncated` также отмечает обрезанные имена.
- Ссылки действуют в одной эпохе редактора и могут вытесняться. При `scene_changed` запросите статус заново, при `stale_ref` повторите поиск, при `stale_cursor` начните обход с первой страницы. Значение `historyRevision` передаётся десятичной строкой.
- Для нативного клиента используется POST на loopback с Bearer. Заголовок Origin запрещён. Ограничения составляют 8 КиБ на заголовки, 64 КиБ на запрос, 256 КиБ на ответ и 32 одновременных соединения. Очередь обслуживается в кадре редактора, до восьми запросов за проход с мягким бюджетом в 1 мс. Длительная загрузка может привести к `timeout`, после неё запрос можно повторить.

## Совместимость

При проверке Codex CLI 0.172.0 через app-server отправил `initialize` с версией `2025-06-18`, принял `2025-11-25`, затем отправил `notifications/initialized`, `tools/list` и `tools/call`. Проверка выполнялась с Bearer и временной конфигурацией. Современный профиль `2026-07-28` проверялся отдельным HTTP-клиентом через `server/discover` и прямые вызовы с метаданными. Поддерживается одно сообщение JSON-RPC за POST, без SSE и сохранения сессий. См. [транспорт MCP](https://modelcontextprotocol.io/specification/2026-07-28/basic/transports/streamable-http) и [жизненный цикл 2025-11-25](https://modelcontextprotocol.io/specification/2025-11-25/basic/lifecycle).
