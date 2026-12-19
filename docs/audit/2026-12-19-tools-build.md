# Аудит: инструменты, сборка, CI, документация (2026-12-19)

Агент: `opencode-go/deepseek-v4.1-flash` (read-only). База: ветка `main`, коммит `381b49a`.
Проверки агента: `py_compile` всех Python-инструментов — ok; `layout_map.py` — OK;
`ota_cli.py firmware/build/jet75_fw.ota --check` — OK (raw 51956, CRC 0x85E3A885, 203 стр.);
`release.py verify --dir work/release/jet75-v0.3.0` — VERIFIED. Файлы не изменялись.

## Баги/риски

1. **[High] Тихие короткие чтения в backup/restore** — `tools/glw_flash.py:302-312`, `tools/glw_hid.py:99-108`.
   `read_region()`/`GlwDev.read()` сдвигают `cur += n` без проверки `got = rb[4]` и длины ответа,
   обрывают цикл при `got == 0`. Короткий регион попадает в manifest без ошибки; restore пишет
   урезанные данные и может сказать `verified`. Фикс: требовать `got == n` и `len(rb) >= 8 + n`,
   проверять `len(data) == size` в `do_backup()` (в errors) и в `do_restore()`.
2. **[High] Ошибки бэкапа игнорируются при прошивке** — `tools/glw_flash.py:361-389, 552-558`.
   `cmd_flash()` считает бэкап успешным даже при непустом `manifest['errors']`, затем `--restore-after`
   может восстановить неполный бэкап. Фикс: прерывать прошивку (код 4) без явного `--allow-partial-backup`,
   `--restore-after` только для полного бэкапа.
3. **[High] `verify_flash()` не проверяет длину ответа** — `tools/ota_cli.py:235-251`.
   При коротком/пустом ответе вечный цикл или `IndexError`. Фикс: проверять `len(r) >= 2+n`,
   бросать `RuntimeError`; ограничить `raw_len` максимумом `BOARD_OTA_STAGE_MAX` (56320).
4. **[Medium] Утечка HID-дескриптора в `wait_reboot()`** — `tools/ota_cli.py:210-223`.
   `CustomDev` создаётся до `get_info()`; при `TimeoutError` `close()` не вызывается (до ~130 открытий
   за 20 с). Фикс: `try/finally` с `d.close()`.
5. **[Medium] `--check` не отклоняет пакет больше staging-лимита** — `tools/ota_cli.py:44-57, 125-128`.
   `load_package()` не проверяет `raw_len <= 56320`; `--check` говорит OK, прошивка отклонит позже.
   Фикс: проверять лимит в `load_package()` (или `--max-size`).
6. **[High] Подписанный бандл нельзя проверить автономно** — `tools/release.py:38-40, 386-430`,
   `docs/RELEASE.md:122-125`, `RELEASE_NOTES.md`. В `jet75-v0.3.0` нет
   `docs/release-signing-key.pub` и в `jet75-tools.zip` только `tools/*`; `verify --dir .` падает
   `FileNotFoundError` у пользователя без клона. Фикс: включать pubkey в бандл/zip, в `verify`
   понятный `SystemExit`, в инструкции явный путь/копия ключа.
7. **[Medium] `verify` слишком доверчив к составу бандла** — `tools/release.py:386-430`.
   Манифест опционален (`if manifest_path.exists()`), лишние файлы не проверяются, имена в
   `SHA256SUMS` не валидируются на `..`/абсолютные пути/дубли (словарь перезаписывается),
   `manifest.signing.public_key` не сверяется с ключом. Фикс: манифест обязателен, проверять дубликаты,
   относительные пути, algorithm/public_key, отклонять неожиданные файлы.
8. **[Medium] Сборка бандла не проверяет происхождение/согласованность** — `tools/release.py:240-383`.
   Берутся любые артефакты из рабочего дерева; `.ota` не сверяется с `.bin`; `--allow-dirty` фактически
   ничего не запрещает; при отсутствии секции `[vX.Y.Z]` заметки молча берутся из `[Unreleased]`;
   `--force` чистит только верхний уровень; zip/tar не воспроизводимы (mtime). Фикс: запрещать грязное
   дерево, сверять `.ota`/`.bin` (raw/длина/CRC), требовать секцию CHANGELOG, чистить весь `--out`,
   фиксировать mtime/порядок/права (SOURCE_DATE_EPOCH, ZipInfo).
9. **[Medium] Гигиена релизного ключа** — `tools/release.py:94-113, 257-263`.
   `keygen --force` молча перезаписывает пару и pubkey; `chmod(0600)` на Windows почти не ограничивает;
   `build` при отсутствии pubkey создаёт его в репозитории; путь приватного ключа не проверяется на
   нахождение внутри репозитория. Фикс: подтверждение/бэкап для `--force`, ACL на Windows, pubkey
   создаёт только `keygen`, запрещать ключ внутри `ROOT`.
10. **[Medium] `hid_latency.py` не включает доставку vendor-команды** — `tools/hid_latency.py:143-157`.
    `t_send` берётся после возврата `send_inject()`, метрика расходится с docstring/docs и завышена на
    Windows. Фикс: `t_send` до `send_inject()`, логировать отдельно длительность записи или поправить
    описание методики.
11. **[Medium] Утечка `vendor` при ошибке открытия gamepad** — `tools/hid_latency.py:136-139`.
    Фикс: общий `try/finally`/контекстные менеджеры для обоих устройств.
12. **[High/Medium] `hil_smoke.py` ломается на устройстве с несколькими профилями** —
    `tools/hil_smoke.py:164-179`. Собирает `active` по `r[3]` (valid) и требует `len(active) == 1`,
    хотя несколько валидных слотов — норма, а активный — `r[2]`. Фикс: искать слот с `r[2] == slot`,
    проверять `r[3] == 1` у активного; остальные могут быть валидны/пусты.
13. **[Medium] `gen_leds_inc.py` полностью сломан путями** — `tools/gen_leds_inc.py:9-12, 21-24, 73`.
    `IMG` → `tools/../update_jet75II.bin` (файла нет, сток в `firmware/stock/`), `PROFILE` → `../../cfgd/...`,
    `OUT` → `../../fw/boards/...` (вне репо); импорт падает на `open(IMG)`. Фикс: пути от `ROOT` через
    `HERE/..`, `main()`/argparse, SHA-256 стока.
14. **[Medium] `host_visualizer.py` требует numpy даже для WAV** — `tools/host_visualizer.py:18, 28, 311-312,
    404-429`. Импорт numpy безусловен, а `tools/README.md:98` обещает `--wav` stdlib-only. Фикс: либо
    stdlib FFT/`array`/`cmath`, либо честно указать numpy обязательным и ловить `ImportError`.
15. **[Medium] Makefile: нет зависимости от стока и цели `.ota`** — `firmware/Makefile:53-55`.
    `jet75_fw.bin` не зависит от `$(STOCK)`: сток, положенный позже, не пересоберёт образ; `.ota` —
    побочный эффект правила `.bin`, после удаления не пересоздаётся. Фикс: зависимость от `$(wildcard
    $(STOCK))`/форс `mkimage`, отдельное правило для `.ota`.
16. **[Medium] `mkimage.py`: слабая валидация и неатомарная запись** — `firmware/tools/mkimage.py:64-131`.
    Пустой raw даёт «валидный» образ; сток проверяется только по длине без SHA-256 V1.16; `flag_byte`
    не проверяется на `bit0 == 0`; `code_max != flag_off` только WARN; `--board/--stock` без значения →
    `IndexError`; запись без `with`/не атомарна. Фикс: отклонять пустой raw, sanity SP/vector, проверять
    размер 147712 и SHA-256 стока (или `--allow-other-stock`), `flag_byte & 1` ошибка, `code_max !=
    flag_off` ошибка, временный файл + `os.replace`, `with open`.
17. **[Medium] `layout_map.py --apply-profile` теряет данные и пишет до проверки** —
    `tools/layout_map.py:116-135, 261-274, 276-292`. `coords_to_compact_rows()` теряет `h` (всегда 1) и
    обходит только целые строки; ключи с дробным `y`/`h != 1` теряются; запись профиля идёт до
    `compare_key_lists()`/проверки keymap. Фикс: сохранять `h` или требовать `h == 1`/целые `y`, собирать
    строки по фактическим `y`, писать только после всех проверок (temporary+replace).
18. **[Medium] `cdc_cli.py`: крайние случаи CLI** — `tools/cdc_cli.py:244-262, 284-321`.
    `ping ""` → `ZeroDivisionError`; `--count 0`/отрицательный → `ValueError`; `stream --seconds 0`
    сразу завершается (в отличие от `light`), `cmd_stream` не обрабатывает `KeyboardInterrupt`.
    Фикс: валидация непустого текста/`count >= 1`, единая семантика `--seconds <= 0`, обработка Ctrl+C.
19. **[Medium] `custom_hid.py`: тихое усечение payload и неверный код возврата** —
    `tools/custom_hid.py:14-32, 55-65`. `len(payload) > 63` обрезается `req[:64]`; `read` при `r[1] != 0`
    выходит с кодом 0; `xfer` не проверяет результат `dev.write`. Фикс: проверять длину до отчёта,
    возвращать 1 при ошибке, проверять write.
20. **[Medium] Термометр: fallback не работает при пустом psutil** — `tools/host_visualizer.py:206-244`.
    Если `psutil.sensors_temperatures` есть, но возвращает `{}`/`None`, WMI fallback недостижим; на Linux
    при ошибках sysfs psutil не пробуется; `TempMonitor` сразу `SystemExit` без диагностики. Фикс:
    цепочка кандидатов с переходом при `None`/исключении, лог причины, диапазон `-40..150 °C`.
21. **[Low/Medium] Скрытая ошибка контрольной суммы `cmd_raw(data=...)`** — `tools/glw_hid.py:70-79`.
    `data` дописывается, но `q[3] = sum(q[4:8])` его не учитывает. Фикс: убрать `data` или считать
    `sum(q[4:8+len(data)])`.
22. **[Low/Medium] Устаревшие пути и опасные/медленные сценарии в `glw_flash.py`** —
    `tools/glw_flash.py:35, 536, 102-126, 189-209`. `DEFAULT_IMAGE` указывает на несуществующий файл;
    сообщения ссылаются на `work/fw/tools/mkimage.py` и `REPORT.md`; `watch_after_succ()` ждёт 45 с,
    если Upgrader остался; `erase()` не падает при ненулевом статусе; `--ignore-verify-failures`/
    `--skip-bootflag-check` без доп. подтверждения. Фикс: актуальные пути/тексты, ранний исход
    «Upgrader не исчез», `FlashError` в `erase()`, подтверждение опасных флагов.
23. **[Low/Medium] `macro_cli.py`: обрезка UTF-8 и молчаливое приведение** — `tools/macro_cli.py:131-140,
    184-191`. `name.encode()[:16]` режет многобайтовый символ; `encode_step()` маскирует/обрезает
    значения; `json.load(open(...))` без `with`. Фикс: резать по code point/отклонять >16 байт,
    валидировать диапазоны с `SystemExit`, `with open`.
24. **[Low] Хрупкий парсинг keymap в `layout_map.py`** — `tools/layout_map.py:197-203`.
    Регулярка берёт первые 80 троек по всему файлу, только строчные `0x`. Фикс: парсить блок
    `default_keymap[0]`/первую размерность с проверкой 80 записей, поддержать `0X`, комментарии.
25. **[Low] Крайние случаи и гигиена пакетов OTA** — `tools/ota_packets.py:39-74`,
    `tools/glw_ota_packets.py:37-51`. Пустой firmware даёт SYNC `nchunks=0`; `open`/`json.dump` без `with`;
    `assert` отключается при `-O`. Фикс: отклонять пустой образ, `with open(..., encoding='utf-8')`,
    явные проверки вместо `assert`.
26. **[Low] `cdc_cli.py`: устойчивость записи** — `tools/cdc_cli.py:114-117, 368-408`.
    `send_frame()` не ловит `SerialTimeoutException`; `cmd_light` при заторе USB канала может упасть без
    итогового JSON; `find_port()` берёт первый COM без диагностики. Фикс: обработка ошибок записи/частичный
    итог, вывод списка COM при неоднозначности.

## Документация / CI

1. **[Medium] `README.md:44`** — статус всё ещё `v0.2.0` (актуально v0.3.0 + `[Unreleased]`).
2. **[Medium] `cfgd/README.md:3-4 vs 30,150`** — противоречие про браузер/WebView2 (на Windows
   встроенное окно, на Linux печатается URL; `--no-open` на Linux ни на что не влияет); поиск данных
   заявлен «на 2 уровня выше», а в `util.c:256` до 3 уровней.
3. **[Medium] `cfgd/README.md:97-98, 122`** — устарело: `flags?(0..3)` вместо `0..7` (bit2 — profile
   flash), эффекты перечислены 0..5 вместо 9.
4. **[Medium] `README.md:158`** — `api_i2c` описан как blocking, хотя runtime LED использует
   `api_i2c_write_async()` + `leds_service()`; проверить `docs/ARCHITECTURE.md`/`FIRMWARE_API.md`.
5. **[Medium] `tools/README.md:18-19, 23, 95-98`** — порча UTF-8 (`?` вместо `×`/`→`), неверное
   описание `gen_leds_inc.py` (читает стоковый бинарник и профиль, не JSON LED map), обещание `--wav`
   без зависимостей (см. баг 14).
6. **[Medium] `docs/FLASHING.md:112-114, 157-162`** — устаревшие числа OTA (49,520 vs текущие 51,956 /
   релизные 51,124 / в CHANGELOG 49,652); совет `custom_hid.py enter-boot` при неотвечающем приложении
   невыполним — реальный путь Esc+Backspace или уже присутствующий Upgrader.
7. **[Medium] Boot recovery в доках расходится с кодом** — `docs/FLASHING.md:164-170`, `ROADMAP.md:35-37`,
   `firmware/boards/jet75ii/board.h:39-46`, `CHANGELOG.md:122-124`: в `keys.c:560-575` используются
   отфильтрованные `sensor_val[]` (скользящее среднее 4 отсчётов), а не raw counts; проверка идёт в
   основном цикле после `api_usb_init()`, а не «до USB enumeration». Писать «filtered sensor_val
   (4-sample average)» и «до завершения калибровки/подтверждения USB».
8. **[Medium] `docs/RELEASE.md:32-38, 50-55, 67, 72-73`** — разные пути к ключу
   (`work/agents/release-signing.key` vs `../work/release-signing.key`), ```bash```-блок с `^` из cmd.exe,
   заявлено «заметки из [Unreleased]», а `extract_unreleased_notes(version)` берёт секцию `[0.3.0]`,
   `verify` заявлен проверяющим манифест, хотя он опционален.
9. **[Medium] `ROADMAP.md:3, 131, 157`** — битый символ `?` в статусе; `sounddevice` вместо `soundcard`
   (+ numpy); старые `~550–580 scans/s` вместо актуальных `2162–2170`.
10. **[Medium] CI (`.github/workflows/ci.yml:9-32, 34-67`)** — нет проверки существования
    `firmware/build/jet75_fw.ota` (upload-artifact только warning); нет стадии Python-проверок
    (`py_compile`, тесты, `ota_cli --check`, release verify); xPack скачивается без SHA-256;
    `msys2/setup-msys2 update: true`, плавающие теги actions; нет job на теги, `permissions`, concurrency.
    Фикс: явные проверки `.ota`, отдельный job `python-tools`, пиннинг SHA-256/actions, кэш.
11. **[Low/Medium] Битые ссылки/команды** — `cfgd/README.md:380` (`work\mouse\apply_autoclicker.py` нет);
    пути к бандлу в `tools/README.md:36-38` vs `docs/RELEASE.md`; `tools/README.md:17-24` не указывает
    зависимости `hid`/`pyserial`/numpy/cfgd token.
12. **[Low] Остатки старых путей** — `glw_flash.py:536` (`work/fw/tools/mkimage.py`, `REPORT.md`),
    `gen_leds_inc.py:27`, `cfgd/README.md:380`.
13. **[Low] Неполный список зависимостей** — `README.md:76-82`, `tools/README.md:1-7`: нет numpy
    (аудио), soundcard, pynacl (release).

## Оптимизации/улучшения

1. Единый HID-транспорт вместо 4 копий (`ota_cli.CustomDev`, `custom_hid.xfer`, `glw_flash.custom_xfer`,
   `hid_latency.open_dev`): общий `jet75_hid.py` с контекстным менеджером, проверкой длины payload/reply,
   `r[0] == cmd|0x80`, `r[1]`, retry/timeout — устранит утечки и короткие ответы.
2. Офлайн-тесты без устройства + запуск в CI (unittest/pytest, stdlib): mkimage границы/сток/CRC/flag;
   ota_cli load_package/check; ota_packets кадры/CRC; layout_map дубликаты/перекрытия/идемпотентность;
   release keygen/build/verify (подмена, отсутствие манифеста, лишний файл, чужой ключ, дубли);
   cdc_cli crc16/_extract/encode_frame; macro_cli encode/decode; host_visualizer layout/FFT/render;
   мок `glw_flash.read_region` (короткий ответ → ошибка).
3. `host_visualizer.py` производительность/устойчивость: предвычислять окно/частоты/бины, срезы
   вместо 16 масок; WAV через `wave` с проверкой PCM и кольцевым буфером; `CfgdSink` переиспользует
   HTTPConnection и переживает таймауты; TempMonitor не спавнит PowerShell каждые 1.5 с, join потоков.
4. `hid_latency.py`: разделить write_ms и report_ms, warm-up выборки, drain, валидация `--samples >= 1`,
   контекстные менеджеры, подкоманда `custom_hid.py usb-poll 0..5`.
5. `glw_flash.py`: версионированный manifest с SHA-256/CRC JSON, предвалидация всех регионов до записи,
   явный `--only`, отклонять опасные флаги без `--force-unsafe`, `backups/` в `.gitignore`, ранний исход
   watch, отчёт с кодом ошибки.
6. `release.py`: нормализовать mtime/порядок/права (SOURCE_DATE_EPOCH, ZipInfo), включить pubkey и
   `VERIFY.txt`/верификатор, `--json` для verify, сверять `.ota` с `.bin`, `--offline-check` для CI,
   предупреждать о размере raw около 56,320, явное предупреждение при отсутствии секции CHANGELOG.
7. OTA-бюджет 56,320 Б: текущий raw 51,956 (92.3%); жёсткий бюджет/предупреждение в mkimage/CI при
   остатке <4 КБ; показывать `size/max_size` в ota_cli/cfgd до старта; обсудить сжатие/перенос кода.
8. `layout_map.py`/`mkimage.py`: режим `--check` без записи, тест идемпотентности, общая формула
   `scan_to_key` вместо 4 копий (layout_map, host_visualizer, gen_leds_inc, keys.c), `--require-stock`/
   `--check`, SHA-256 стока, атомарная запись.
9. Убрать дублирование (`_hsv`, scan_to_key, разбор J75O/hex, HID-отчёты) в общие небольшие модули.
10. `.gitignore`: `backups/`, `.pytest_cache/`, `*.egg-info/`; проверить, что `cfgd/token.txt` не
    попадает в архивы; проверить лицензию `WebView2Loader.dll` для `cfgd-windows.zip`.
