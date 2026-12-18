# cfgd — локальный HTTP-конфигуратор устройств (C, Windows + Linux)

Лёгкий сервер без внешних зависимостей: сам поднимает HTTP на `127.0.0.1`, открывает
веб-панель в браузере по умолчанию и отдаёт JSON API для мини-скриптов. Общается с
устройством по сырому HID (Windows: SetupAPI + hid.dll; Linux: `/dev/hidraw*`).
Всё, что специфично для устройства (VID/PID, команды протокола, страницы UI, пресеты
памяти), вынесено в JSON-профиль `profiles/<id>.json` — код общий, новая мышь/клавиатура
добавляется профилем.

## Сборка

* **Linux** (gcc + make):
  ```
  make -C cfgd                 # -> cfgd/cfgd
  ```
* **Windows** (MinGW-w64 GCC из MSYS2, make не нужен):
  ```
  powershell -ExecutionPolicy Bypass -File cfgd\build_win.ps1   # -> cfgd\cfgd.exe
  ```
  (по умолчанию берёт `C:\msys64\mingw64\bin\gcc.exe`; другой путь — `-Gcc <path>`).

## Запуск

```
cfgd.exe [--port 8756] [--bind 127.0.0.1] [--profile jet75ii|<path.json>] [--web DIR] [--no-open]
```

* Запускать из каталога `cfgd` (или рядом с `web/` и `profiles/`; сервер ищет их
  также относительно exe и на уровень-два выше).
* По умолчанию открывает `http://127.0.0.1:8756/` в браузере (`--no-open` или
  `CFGD_NO_OPEN=1` отключают автооткрытие).
* Профиль по умолчанию — `jet75ii` (или `CFGD_PROFILE`). Профиль можно указать путём к JSON.
* Linux: для доступа к `/dev/hidraw*` нужны права (пользователь в группе `hidraw`/`plugdev`
  или udev-правило `KERNEL=="hidraw*", ATTRS{idVendor}=="41e4", MODE="0660", GROUP="plugdev"`).
  В WSL HID-устройства Windows не видны — на Windows запускайте `cfgd.exe`.

## Веб-панель

Страницы берутся из `profile.ui.pages`:
* `overview` — состояние (наша прошивка / Upgrader / сток / не найдено), `GET_INFO`,
  trial-флаг `bf=0|1`, PING, чтение flash/RAM (hex-дамп), кнопки «Перезагрузить» и
  «Войти в загрузчик», подсказки по API;
* `keys` — живая матрица 80 клавиш (глубина 0..1600 в реальном времени, подсветка нажатых),
  выбор клавиши и редактирование `act`/`rel`/`range`, Rapid Trigger/мёртвых зон и доп. функций
  (Toggle, Mod-Tap, SOCD, DKS, Auto-Shift, One-Shot, Tap-Dance) с сохранением во flash, кнопки
  «Калибровать покой», «Калибровать полный ход» и «Сбросить настройки»;
* `keymap` — редактор 4 слоёв: выбор слоя, сетка 80 клавиш, редактор действия (HID-клавиша с
  модификаторами, медиа-код Consumer, System, Fn→слой, встроенный макрос со слотом и режимом,
  прозрачная), «Захватить с клавиатуры» (копирует действие физической клавиши со слоя 0),
  сохранение во flash;
* `combos` — комбо/аккорды: 16 слотов по 2–4 клавиши, выбор участников кликами по физической
  раскладке, окно 10–250 мс, действие (клавиша с модификаторами / медиа / система), сохранение
  во flash;
* `macros` — встроенные макросы клавиатуры: 8 слотов × 32 шага, редактор шагов (клавиша с
  модификаторами, пауза, медиа, система, мышь: кнопки/dx/dy/wheel), сохранение в клавиатуру,
  проверка (сохранить и проиграть один раз), стоп, обновление из клавиатуры;
* `console` — RAW-команды протокола: `cmd` + `data` (hex) → полный ответ (hex).

## API (сенсоры/клавиши/раскладка)

| Метод | Путь | Тело/параметры | Ответ |
|---|---|---|---|
| GET | `/api/keys/state` | — | `{"ok":true,"calibrated":true,"settings_ok":true,"scans":N,"depths":[80×u16],"values":[80×u16]}` |
| GET | `/api/keys/config` | — | `{"ok":true,"defaults":{...},"keys":[{"index":i,"act":..,"rel":..,"range":..,"mode":..,"rt_down":..,"adv_type":..,"adv_partner":..,"adv_mode":..,"adv_hold":[mods,usage],"adv_time":мс,"adv_dks_thr":[4],"adv_dks_actions":[[mods,usage]×4],"adv_tap2":[mods,usage],"adv_tap3":[mods,usage]}×80]}` |
| POST | `/api/keys/config` | `{"index":0,"act":300,"rel":120,"range":1850,...}` или `{"items":[...]}` (поля `adv_*` см. ниже) | сохраняет во flash |
| POST | `/api/keys/calibrate` | `{}` | перезапуск калибровки покоя (baseline) |
| POST | `/api/keys/reset` | `{}` | стоковые дефолты (пороги + 4 слоя) + сохранение |
| POST | `/api/keys/mode` | `{"mode":0|1|2}` | режим точности: 0 = точный/raw (без фильтра и мёртвой зоны), 1 = баланс (EMA 1/2 + deadzone 5), 2 = тихий (EMA 1/4 + deadzone 8); сохраняется во flash |
| POST | `/api/keys/save` | `{}` | записать текущие RAM-настройки во flash |
| GET | `/api/lighting` | — | `{ok, effect, brightness, speed, color1:[r,g,b], color2:[r,g,b], effects_count}` |
| POST | `/api/lighting` | `{effect?, brightness?(0..100), speed?(0..100), color1?:[r,g,b], color2?:[r,g,b]}` | изменить подсветку (применяется сразу, сохраняется во flash автоматически через ~0.5 с) |
| GET | `/api/lighting/perkey` | — | `{ok, colors:[[r,g,b]×80]}` — per-key цвета для статического эффекта (индекс = матричный индекс) |
| POST | `/api/lighting/perkey` | `{index, color:[r,g,b]}` или `{colors:[[r,g,b]×80]}` | задать цвет одной клавиши или всех 80 |
| GET | `/api/keymap?layer=N` | N=0..3 | `{"ok":true,"layer":N,"actions":[[type,a,b]×80]}` (индекс = ключ раскладки) |
| POST | `/api/keymap` | `{"layer":N,"first":M,"actions":[[t,a,b],...]}` | сохраняет во flash |
| GET | `/api/macros` | — | `{ok, caps:{slots:8, max_steps:32, def_size:276, name_len:16}, slots:[{slot, count, name, steps:[...]}×8]}` |
| POST | `/api/macro` | `{"slot":0..7, "name":"до 16 байт", "steps":[...]}` | кодирует 276-байтный слот, пишет чанками в клавиатуру и сохраняет во flash; ответ `{"ok":true,"saved":true,"slot":N}` |
| POST | `/api/macro/play` | `{"slot":N}` | проиграть сохранённый непустой слот один раз (предпросмотр) |
| POST | `/api/macro/stop` | `{}` | остановить все макросы и отпустить их клавиши/кнопки |
| GET | `/api/combos` | — | `{ok, count:16, combos:[{index, keys:[scan-индексы 0..79], action:[type,a,b], window_ms}×16]}` |
| POST | `/api/combo` | `{"index":0..15,"keys":[2..4 scan-индекса],"action":[type,a,b],"window_ms":0..250}` | сохраняет одно комбо во flash; `window_ms:0` = выключено; ответ `{"ok":true,"saved":true,"index":N}` |

Эффекты подсветки: `0` статическая раскладка (per-key цвета), `1` отклик на нажатие (база → активный цвет по глубине Холла), `2` радужная волна, `3` дыхание (color1 ↔ color2), `4` горизонтальный градиент (color1 → color2), `5` выключено. В панели — вкладка «Подсветка» с той же физической раскладкой: клик по клавише задаёт её цвет, выбор эффекта/яркости/скорости/цветов и палитры.

**Калибровка полного хода**: `POST /api/keys/fullcal/start` запускает сессию (ввод с клавиатуры отключается), `GET /api/keys/fullcal` → `{ok, active, done, keys:[80×0/1]}` (готовность по каждой клавише после двух полных нажатий с отпусканием), `POST /api/keys/fullcal/finish` применяет `range` для откалиброванных клавиш (полный ход = 1600) и сохраняет во flash. В панели — кнопка «Калибровать полный ход» и баннер прогресса на вкладке «Клавиши».

**Доп. клавиши 2.0** (в `GET/POST /api/keys/config`): `adv_type`: 0 нет, 1 Toggle, 2 Mod-Tap, 3 SOCD, 4 DKS, 5 Auto-Shift, 6 One-Shot, 7 Tap-Dance, 8 RS (Rapid Strike, пара клавиш: активна более глубокая по Холлу; вторая клавиша пары настраивается автоматически); `adv_partner` — scan-индекс парной клавиши SOCD, `adv_mode`: 0 последнее нажатие / 1 отмена обоих / 2 приоритет этой клавиши; `adv_hold` — `[mods, usage]` для удержания Mod-Tap и Tap-Dance; `adv_time` — порог удержания / окно между тапами в мс (хранится в единицах по 10 мс); `adv_dks_thr` — 4 порога DKS в 0.1 мм (0..40, 0 = ступень выключена); `adv_dks_actions` — 4 действия DKS `[mods, usage]` (HID usage + маска модификаторов); `adv_tap2`, `adv_tap3` — действия `[mods, usage]` для двойного/тройного нажатия Tap-Dance.

Поведение: **DKS (Dynamic Keystroke)** — каждая включённая ступень срабатывает при достижении глубины Холла `thr × 0.1 мм` и отпускается при подъёме на 0.04 мм ниже порога; действия ступеней складываются, базовый триггер act/rel для DKS-клавиши не используется. **Auto-Shift** — удержание дольше `adv_time` отправляет действие клавиши с добавленным LShift, короткое нажатие — обычное действие после отпускания (вывод задерживается до решения «tap/hold»). **One-Shot** — короткое нажатие «взводит» модификатор (действие раскладки `0x10` с ненулевыми mods) или Fn-слой (`0xF0,0xFF,layer`) на следующую физическую клавишу, удержание работает как обычная клавиша; нажатие другой клавиши во время удержания One-Shot отменяет взвод. **Tap-Dance** — 1 нажатие = действие из раскладки, 2 быстрых = `adv_tap2`, 3 = `adv_tap3`, удержание дольше `adv_time` = `adv_hold`; то же `adv_time` служит окном ожидания между нажатиями, поэтому одиночный/двойной тап отправляется после его истечения. В панели на «Клавишах» — блок «Дополнительная функция клавиши» с редакторами всех типов; на раскладке — бейджи `TGL/MT/SOCD/DKS/AS/OS/TD/RS`. Бинарный формат протокола (`0x4A/0x4B`) — в `docs/PROTOCOL.md`.

**Комбо / аккорды (вкладка «Комбо»)**: 16 слотов, в каждом 2–4 физические клавиши (scan-индексы 0..79), окно 10–250 мс (шаг 10 мс; 0 = выключено) и действие `[type,a,b]` (`0x10` клавиша HID + модификаторы, `0x30` медиа, `0x40` система). При нажатии клавиши-участника её обычный вывод задерживается на окно; если все клавиши комбо нажаты одновременно в пределах окна, они подавляются и срабатывает действие комбо (удерживается, пока зажата хотя бы одна клавиша комбо). Если комбо не сложилось, удержанная клавиша начинает работать обычно, а уже отпущенная отправляет короткий импульс (30 мс). Клавиши-участники комбо не участвуют в выборе Fn-слоя, One-Shot, SOCD и доп. функциях; для комбо используйте обычные клавиши раскладки. API: `GET /api/combos`, `POST /api/combo`; в панели — выбор участников кликами по раскладке, тип действия, предпросмотр, сохранение/очистка/обновление. Бинарный формат `0x4C/0x4D` — в `docs/PROTOCOL.md`.

**Триггеры / Rapid Trigger** (`GET/POST /api/keys/config`): к полям `act`, `rel`, `range` добавлены `mode` (0 обычный, 1 Rapid Trigger, 2 непрерывный RT), `rt_down` и `rt_up` (дистанции RT, 0.01 мм), `dz_top` и `dz_bottom` (мёртвые зоны, 0.01 мм). В панели на вкладке «Клавиши» — блок «Режим срабатывания» с полями в миллиметрах.

**Ввод комбинаций**: кнопка «Ввести комбинацию» в редакторе раскладки работает прямо в окне панели — перехватывает `keydown/keyup`, собирает модификаторы + клавишу (включая медиа-клавиши) и применяет результат **только после отпускания всех нажатых клавиш**; Esc (без модификаторов) — отмена. В WebView2 отключены браузерные accelerator-клавиши, контекстное меню и DevTools, поэтому Ctrl+W/F5 и т.п. не закрывают окно и не перехватываются. Отдельное окно захвата и `/api/capture/combo` удалены.

**Lua-эффекты подсветки** (вкладка «Lua-скрипты»): встроенный Lua 5.4 (`third_party/lua`, MIT) выполняется в cfgd на отдельном потоке ~25 кадров/с, читает глубины клавиш и отправляет live-цвета на клавиатуру (протокол `0x50 LIVE_SET`, RAM, без записи во flash; через 1 с без кадров возвращается встроенный эффект). Скрипты лежат в `scripts/*.lua`; API: `frame(ctx)`, `ctx.set(index,r,g,b)`, `ctx.fill`, `ctx.get`, `ctx.keys` (index/scan/name/x/y/w/depth/pressed), `ctx.pressed/released`, `ctx.t/dt`, `ctx.param`; хелперы `hsv()`, `mix()`, `clamp()`; таблица `params` задаёт ползунки параметров. Эндпоинты: `GET /api/scripts`, `GET/POST /api/scripts/file`, `POST /api/scripts/params`, `POST /api/scripts/run {name, params}`, `POST /api/scripts/stop`, `GET /api/scripts/status`. Встроенные примеры: `rainbow_wave`, `typing_ripple`, `fire`.

**Авторизация API**: все запросы к `/api/*` требуют токен. Токен (32 hex) создаётся при первом запуске и хранится в `token.txt` рядом с `cfgd.exe`; передаётся заголовком `X-CFGD-Token: <токен>`, `Authorization: Bearer <токен>` или параметром `?token=<токен>`. Встроенное окно WebView2 получает токен автоматически из URL и убирает его из адресной строки; в обычном браузере панель спросит токен и сохранит его в localStorage. Сбросить токен: удалить `token.txt` и перезапустить cfgd. Без токена API отвечает `401 unauthorized`.

**Инъекция HID (клавиатура/медиа/мышь от имени клавиатуры)**:
- `POST /api/inject/kbd` `{mods, keys:[usage,...]}` — полное состояние внедрённых клавиш (merged с физическими); очистить: `{mods:0,keys:[]}`. HID usage: A=4..Z=29, 1=30..9=38, 0=39, Enter=40, Esc=41; mods: LCtrl=1, LShift=2, LAlt=4, LGUI=8, RCtrl=16, RShift=32, RAlt=64, RGUI=128.
- `POST /api/inject/mouse` `{buttons, dx, dy, wheel}` — относительное движение (int8-чанки автоматически), кнопки: left=1, right=2, middle=4, side=8/16; состояние кнопок сохраняется до изменения. HID-коллекция мыши — report id 5 на интерфейсе 2.
- `POST /api/inject/consumer` `{usage, system}` — медиа/системные usage (0 — отпустить).
- В Lua-скриптах доступны глобальные функции `inject_kbd(mods, "A", ...)`, `inject_mouse(buttons, dx, dy, wheel)`, `inject_consumer(usage, system)`.

**Окно панели**: на Windows cfgd больше не открывает вкладку браузера — панель показывается во встроенном окне WebView2 (Edge Chromium) в собственном нативном окне; `WebView2Loader.dll` лежит рядом с `cfgd.exe`. Закрытие окна останавливает сервер. На Linux сервер просто работает и печатает URL (без авто-открытия браузера).

Формат действия (3 байта `[type, a, b]`): `0x10` — HID-клавиша (`a` = маска модификаторов
LCtrl/LShift/LAlt/LGUI/RCtrl/RShift/RAlt/RGUI = 0x01/0x02/0x04/0x08/0x10/0x20/0x40/0x80,
`b` = HID usage; `[0x10,0,0]` = прозрачная/нет), `0x30` — Consumer (`usage16 = a | b<<8`),
`0x40` — System (`usage16 = a | b<<8`), `0xF0` — `a=0xFF, b=слой` (Fn удерживает слой 1..3),
`0x60` — встроенный макрос (`a` = слот 0..7, `b` = режим: 0 — цикл, пока клавиша удерживается,
1 — переключатель вкл/выкл по нажатию, 2 — один раз по нажатию).

**Встроенные макросы (вкладка «Макросы»)**: 8 слотов × 32 шага, название до 16 байт; хранятся
в самой клавиатуре (blob `0x0802A000`, magic `J75M`, CRC32) и работают без cfgd. Шаг — JSON-объект:
- `{"op":"key","down":true|false,"usage":0..127,"mods":0..255}` — HID usage и маска модификаторов
  (`mods` выставляется при нажатии и снимается при отпускании, поэтому в шаге отпускания указывайте
  ту же маску; `usage:0` — только модификаторы); F13..F24 доступны как usage `0x68..0x73`;
- `{"op":"delay","ms":0..65535}` — пауза (неблокирующая, отдельный таймер на слот);
- `{"op":"consumer","down":true|false,"usage":16bit}` — медиа-код Consumer Page (`0xCD` Play/Pause, `0xE9` Volume+ и т.д.);
- `{"op":"system","down":true|false,"usage":16bit}` — System Page (`0x81` Power, `0x82` Sleep, `0x83` Wake);
- `{"op":"mouse","buttons":0..31,"dx":-128..127,"dy":-128..127,"wheel":-128..127}` — любое поле
  необязательно: `buttons` задаёт маску кнопок (1 ЛКМ, 2 ПКМ, 4 СКМ, 8 назад, 16 вперёд),
  `dx`/`dy` — относительное смещение за шаг, `wheel` — прокрутку;
- `{"op":"end"}` — досрочно остановить воспроизведение.

В панели: выбор слота, название, редактор шагов (добавление, ↑/↓, удаление), «Сохранить в
клавиатуру», «Проверить (1 раз)» (сохраняет и запускает один раз), «Стоп», «Обновить из
клавиатуры». На вкладке «Раскладка» тип действия «Макрос» привязывает слот с выбранным режимом;
например, Ctrl+C — это шаги нажатия и отпускания `usage 0x06` с `mods 0x01`. Полная бинарная
раскладка протокола (`0x56..0x5B`) описана в [../docs/PROTOCOL.md](../docs/PROTOCOL.md).

## API (для мини-скриптов)

Все ответы — JSON (`{"ok":true,...}` или `{"ok":false,"error":"..."}` с HTTP 4xx/5xx).
Базовый URL: `http://127.0.0.1:8756`.

| Метод | Путь | Тело (JSON) | Ответ |
|---|---|---|---|
| GET | `/api/status` | — | состояние сервера/устройства: `profile`, `device:{state,connected,product,info,info_ok,has_bootflag,bootflag}`, `related`, `endpoints` |
| GET | `/api/profile` | — | исходный JSON профиля (страницы, команды, пресеты) |
| GET | `/api/info` | — | `{"ok":true,"info":"jet75-fw 0.1 ... bf=0","bootflag":0}` (404 если нет нашей прошивки) |
| POST | `/api/ping` | `{"data":"00112233"}` (hex, необязательно) | `{"ok":true,"len":4,"data":"00112233"}` |
| POST | `/api/read` | `{"addr":"0x08005000","len":16}` (len 1..read_max) | `{"ok":true,"addr":"0x08005000","len":16,"data":"<hex>"}` |
| POST | `/api/raw` | `{"cmd":1,"data":"<hex>"}` (cmd 0..255; data кладётся в байты 1.. отчёта) | `{"ok":true,"cmd":1,"reply":"<hex 64 байта>"}` |
| POST | `/api/reboot` | `{}` | `{"ok":true,...}` — сброс без установки boot-флага |
| POST | `/api/enter_boot` | `{}` | `{"ok":true,...}` — boot-флаг + сброс → Upgrader `0x211B` |

Штатные коды ошибок: 400 — плохие аргументы, 404 — устройство не найдено / неизвестный
endpoint, 502 — таймаут/ошибка протокола/несовпадение echo.

Примеры:

```powershell
Invoke-RestMethod http://127.0.0.1:8756/api/status
Invoke-RestMethod http://127.0.0.1:8756/api/ping -Method Post -ContentType 'application/json' -Body '{"data":"0011223344556677"}'
Invoke-RestMethod http://127.0.0.1:8756/api/read -Method Post -ContentType 'application/json' -Body '{"addr":"0x08005000","len":16}'
```

```bash
curl -s http://127.0.0.1:8756/api/status
curl -s -X POST http://127.0.0.1:8756/api/read -H 'Content-Type: application/json' -d '{"addr":"0x08020000","len":32}'
curl -s -X POST http://127.0.0.1:8756/api/raw  -H 'Content-Type: application/json' -d '{"cmd":1}'
```

Готовый пример на Python (только стандартная библиотека): `examples/mini_script.py`
(`python examples/mini_script.py status|ping|read 0x08005000 16|reboot|enter-boot [--port N]`).

## Профиль устройства (`profiles/*.json`)

```jsonc
{
  "schema": 1,
  "id": "jet75ii",
  "name": "MCHOSE Jet75-II",
  "description": "...",
  "transport": { "type": "hid", "vid": "0x41E4", "pid": "0x211C",
                 "usage_page": "0xFF00", "report_size": 64 },
  "protocol": {
    "kind": "cfgd-v1",                    // [cmd,args...] -> [cmd|0x80,status,payload...]
    "commands": { "get_info": 1, "ping": 2, "read": 16, "reboot": 253, "enter_boot": 254 },
    "read_max": 48, "ping_max": 56
  },
  "related": {
    "upgrader": { "vid": "0x41E4", "pid": "0x211B", "name": "Jet75-II Upgrader" },
    "stock":    { "vid": "0x41E4", "pid": "0x211A", "name": "Jet75-II (stock firmware)" }
  },
  "ui": { "pages": ["overview", "console"], "memory_presets": [ ... ] }
}
```

`protocol.kind: "cfgd-v1"` — наш общий протокол запрос/ответ поверх HID-отчёта
(`report_size` байт): запрос `[cmd, args...]`, ответ `[cmd|0x80, status, payload...]`.
Для нового устройства (например, мыши A7 Ultra) достаточно завести
`profiles/a7ultra.json` с его VID/PID и кодами команд; общий код сервера менять не нужно.
`related` используется только для распознавания состояний (Upgrader/сток) в `/api/status`.

## Настройки прошивки во flash

Пороги (`act`, `rel`, `range` ×80), 4 слоя раскладки (80×3 байта), подсветка с per-key цветами,
per-key Rapid Trigger/мёртвые зоны и доп. клавиши (Toggle/Mod-Tap/SOCD/DKS/Auto-Shift/One-Shot/
Tap-Dance) хранятся в регионе `0x08028000` (`0x1000` байт = 16 страниц, CRC32, magic `J75S`,
текущая версия блоба v7, размер структуры 4072 Б; v6 и более старые блоки мигрируют автоматически
с сохранением настроек). При первом запуске с невалидным блоком прошивка записывает дефолты
(act=416, rel=149, range=1850, раскладка и подсветка по умолчанию). Команды протокола:
`0x30/0x31 GET/SET_KEYCFG`, `0x32/0x33 GET/SET_KEYMAP`, `0x35 SAVE_SETTINGS`,
`0x36 RESET_SETTINGS`, `0x37 RECALIBRATE`, `0x38 GET_KEYSTATE`, `0x40/0x41 GET/SET_LIGHTING`,
`0x42/0x43 GET/SET_LIGHT_PERKEY`, `0x44/0x45 GET/SET_TRIGGER`, `0x4A/0x4B GET/SET_ADV2`
(расширенные поля DKS/Tap-Dance), `0x4C/0x4D GET/SET_COMBO` (таблица комбо), `0x50 LIVE_SET`,
`0x54/0x55 GET/SET_ADV`.

Встроенные макросы лежат отдельным блоком: `0x0802A000` (`0x1000` байт = 16 страниц, magic
`J75M` v1, CRC32, 8 слотов × 276 байт). Команды `0x56..0x5B`; сброс настроек (`0x36`) макросы
не стирает.

## Структура

```
cfgd/
  Makefile            сборка Linux/Unix
  build_win.ps1       сборка cfgd.exe в Windows (MinGW-w64 из MSYS2)
  src/main.c          CLI, HTTP-маршруты API, статика веб-панели
  src/http.c/.h       мини-HTTP/1.1 сервер (select, Windows+Linux)
  src/json.c/.h       минимальный JSON-парсер
  src/profile.c/.h    загрузка/валидация профиля
  src/proto.c/.h      транспорт cfgd-v1 + обёртки команд клавиатуры/макросов
  src/macros.c/.h     JSON шагов макросов <-> 276-байтный слот клавиатуры
  src/mouse.c/.h      MCHOSE A7 Ultra (HID-протокол мыши, 8K/1K донглы, макросы)
  src/lua_engine.c/.h хост-движок Lua 5.4 для эффектов подсветки
  src/hid.h           общий HID-интерфейс
  src/hid_win.c       Windows: SetupAPI + hid.dll, overlapped ReadFile/WriteFile
  src/hid_linux.c     Linux: /dev/hidraw + ioctl
  src/webview_win.c/.h встроенное окно WebView2 для Windows
  src/browser.c/.h    открытие браузера (Linux/fallback)
  src/util.c/.h       строковый буфер, файлы, hex, время
  web/                index.html, style.css, app.js (без внешних зависимостей)
  profiles/           jet75ii.json
  scripts/            примеры Lua-эффектов подсветки
  examples/           mini_script.py — пример работы через API
  third_party/lua/    Lua 5.4 (MIT)
```

## Проверено

* Windows (MinGW-w64, `cfgd.exe`, реальная Jet75-II с нашей прошивкой):
  `/api/status` → `custom`, `GET_INFO` `bf=0`; `PING`, `READ` (`0x08005000` → байты образа),
  `RAW`; `/api/reboot` → перезагрузка и повторное появление; `/api/enter_boot` → статус
  переходит в `upgrader` (`Jet75-II Upgrader`), `/api/info` в этом состоянии → 404;
  статика панели отдаётся (index/app.js/style.css 200); автооткрытие браузера (ShellExecuteA)
  вызывается без ошибок.
* Linux: сборка `make` (gcc 15.2, WSL Ubuntu) проходит без ошибок; HID-часть на реальном
  устройстве не проверялась (в WSL клавиатура Windows не проброшена).


## Мышь MCHOSE A7 Ultra: макросы и автокликер

Страница «Мышь» в панели (и API ниже) работает со штатным HID-протоколом мыши. cfgd находит её
через 8K-донгл (PID `0x1020`), а также через 1K-донгл или провод; обмен идёт по 64-байтным
feature-репортам, запись макроса ждёт input report `0x13` (`E5 ACK`) и до 2 с на flash-подтверждение.

- `GET /api/mouse` — состояние, профили, DPI, кнопки (у кнопок-макросов есть поле `macro_name`).
- `GET /api/mouse/macros` — локальный кэш определений макросов (`mouse_macros.json` рядом с cfgd.exe), чтобы редактор помнил шаги после перезапуска.
- `POST /api/mouse/macro` — записать макрос в мышь и назначить его кнопке:
  `{"button":0..5,"name":"до 48 байт","trigger":0..3,"events":[...],"assign":true}`
  - `trigger`: 0 = цикл, пока кнопка зажата; 1 = цикл до повторного нажатия (переключатель); 2 = один раз; 3 = цикл до любой другой клавиши.
  - события: `{"k":"mouse","down":true,"mask":1}` (mask: 1 ЛКМ, 2 ПКМ, 4 СКМ, 8 назад, 16 вперёд),
    `{"k":"key","down":true,"usage":4}` (HID usage клавиатуры), `{"k":"delay","ms":50}`,
    `{"k":"wheel","dir":1|-1}`. 1..255 событий (макросы длиннее 52 байт отправляются несколькими пакетами).
  - Автокликер — это обычный макрос `mouse down L / delay / mouse up L / delay`. Сейчас оба
    автокликера работают в режиме удержания (hold-to-loop, `trigger 0`), без переключателя:
    кнопка 4 (индекс 3, 1-я боковая «Вперёд») — `AutoClick Hold`, пауза 50 мс, пока кнопка зажата;
    кнопка 5 (индекс 4, 2-я боковая «Назад») — `AutoClick Hold 370`, пауза 370 мс. Назначения
    хранятся в активном профиле мыши.
- Комбинация «боковая кнопка + колесо → громкость» не используется: карточка удалена из панели,
  прошивка мыши не менялась. Эндпоинты `/api/mouse/combo` остались в коде как спящие, панель их
  не вызывает.
- Доступ с телефона: запуск `cfgd --bind 0.0.0.0` (токен обязателен) и открытие
  `http://<IP-ПК>:8756/?token=<токен>` в браузере телефона; макросы исполняются в самой мыши без ПК.

Проверка после сборки:
```
python work\mouse\apply_autoclicker.py        # записать оба hold-автокликера (50 мс и 370 мс) через API
```
