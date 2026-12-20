# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and
[Semantic Versioning](https://semver.org/).

## [Unreleased]

### Changed (P1 hardening, 2026-12-20)
- Firmware key engine: SOCD/RS suppression now applies to all advanced functions via effective
  `active[]` with separate edge state (`adv_prev`), DKS stages clear on suppression; LT uses its
  own per-key 25 ms release-gap timestamp (`lt_gap_until`) and only re-triggers LT partners;
  `keys_recalibrate()` sends zero keyboard/consumer/system/mouse/NKRO reports before calibration
  silence; `api_flash_write()` now locks interrupts per page (not for the whole multi-page blob),
  uses a 4-byte-aligned page buffer and rejects unaligned addresses. Firmware raw 52,580 B,
  OTA verified on device, `hil_smoke.py` 14/14 (axes smoke check updated for keymap-driven
  source=0xFF).
- cfgd networking/security: HTTP socket receive/send timeouts (3 s / 8 s), early `/api/*` token
  check before reading request bodies, strict Content-Length parsing, reject incomplete bodies
  and embedded NUL bytes, JSON error responses for 413/400, correct 4xx/5xx reason phrases,
  removed wildcard CORS header, query string (including `?token=`) no longer stored in
  `g_last_req`/crash logs; `token.txt` gets 0600 on Linux; scripts file writes limited to 64 KB
  and atomic (temp+rename); Windows overlapped HID cancel waits for cancellation completion;
  Linux hidraw parses report descriptors to select the requested `usage_page` collection;
  profile `report_size` clamped to 8..64; JSON parser rejects non-finite numbers and validates
  integer/uint32 ranges (`j_int`/`j_u32`); WebView2 window stop waits longer for HTTP thread exit.
- Tools: `custom_hid` validates payload length/write result and returns non-zero on error status;
  `cdc_cli` validates ping text/count, stream `--seconds <= 0` runs until Ctrl+C and handles
  Ctrl+C cleanly; `macro_cli` rejects names >16 UTF-8 bytes instead of splitting code points and
  closes JSON input; `gen_leds_inc.py` paths fixed to firmware/stock + cfgd + firmware boards,
  validates stock V1.16 SHA-256 and closes files; `hid_latency.py` includes vendor-command delivery
  in `t_send`, leaks no vendor handle if gamepad open fails and validates `--samples >= 1`;
  `release.py keygen --force` backs up existing keys and warns if the private key lies inside the repo.

### Added
- Fn-layer shortcut overlay (`settings_light_flags` bit1, enabled by default in fresh settings):
  while an Fn layer is active (held Fn / one-shot) the normal effect and host live colours are
  replaced by only the keys that have an action on the current layer. Primary-colour keys light in
  c1, secondary-colour keys in c2, brightness/speed keys at intensity based on the current
  brightness/speed values, other available actions neutral; all other LEDs are black. Master
  brightness has a 40% visibility floor while the overlay is visible so Fn remains usable at
  brightness 0.
- New Fn special codes `0x40/0x41` (primary colour −/+) and `0x42/0x43` (secondary colour −/+)
  cycling a standard 12-colour palette (red, orange, yellow, lime, green, teal, sky blue, blue,
  indigo, violet, magenta, pink); old preset step now moves both colours along the same palette.
- Intuitive default Fn layer (layers 1 and 3): `Fn+↑/↓` brightness ±10, `Fn+←/→` speed ∓/±10,
  `Fn+PgUp/PgDn` next/previous effect, `Fn+-/=` primary colour −/+, `Fn+,/.` secondary colour −/+,
  `Fn+O/P` Windows/macOS mode, F-row media keys; obsolete stock Fn codes cleared.
- Settings blob v9 (same 4092-byte layout/CRC as v8): automatic non-destructive v8/v7 migration
  updates only stock/untouched Fn-layer entries to the new defaults, preserving user customisations;
  cfgd backup accepts v8 and v9 slots. `profiles_init()` writes default `J75P` metadata on a fresh
  device so J75B backup works immediately; `profiles_switch()` flushes/rolls back meta errors and
  `profiles_clear()` clears the slot name.
- Virtual axes as keymap action `0x80 [slot, 0]` ("Виртуальная ось"): parameters (target,
  deadzone/range, curve, invert, max output) are configured on the redesigned «Оси» page without a
  fixed source key; firmware `keys.c` sums depths of keys mapped to the action on the active layer,
  legacy J75A configs with `source 0..79` still work as fallback. Fixed axes fractional remainder
  reset on config changes and forced gamepad resync report after USB resume.
- Keys page zones and bulk editing: Ctrl/Cmd/Shift-click or «Режим выбора», «Выбрать все» /
  «Снять выбор», named zones stored in `localStorage` per profile (select/delete), bulk apply of
  act/rel/range/curve/RT/advanced settings to all selected keys in one cfgd request; pair advanced
  functions rejected for multi-selection.
- Keymap editor: concrete Fn special-function names instead of raw codes, new «Спецфункция
  подсветки / режима ОС» picker, «Виртуальная ось» action with slot picker, macro/profile editors
  and escaped key labels.
- Universal Lua 5.4 scripting engine (cfgd): optional handlers `init(ctx)`, `tick(ctx)`,
  `frame(ctx)`, `on_press(ctx, key)`, `on_release(ctx, key)` (script with only `init` is one-shot;
  scripts without `frame` send no live colour traffic); helpers `print()` → status log shown in UI;
  device actions `macro_play(slot)`, `macro_stop()`, `switch_profile(slot)`; 24 MB allocator cap;
  syntax check no longer executes top-level twice; thread stop/status synchronized; status includes
  `log`; new example `wasd_mouse.lua`. Live frame transmission now sends only changed 20-key chunks
  (`proto_live_chunk`, low-rate keepalive), uses 30-key depth chunks (firmware `BOARD_PROTO_SENSOR_MAX`
  24→30), and measured on device at 25 fps full-frame live animation: **~2425 Hall scans/s**,
  `i2c_errors=0` (previously ~2160–2200 scans/s with blocking single-barrier pacing).
- Standard palette shown as clickable swatches for primary and secondary colours in the lighting UI
  (replaces old named pair presets); profile JSON stores `ui.lighting.palette`.

### Changed
- Web panel UI redesign (`cfgd/web/index.html`, `style.css`, `app.js`): minimalist dark glass theme
  with a left navigation rail (inline SVG icons, active indicator), subtle animated background,
  page/card entry animations, custom buttons/inputs/checkboxes/range sliders/scrollbars and
  responsive mobile tab bar; consistent card headings, profiles grid above backup/OTA cards.
- Removed «Комбо» and «Консоль» pages from the web panel and cfgd API (`/api/combos`, `/api/combo`,
  `/api/raw` UI); firmware combo engine removed from `keys.c`, protocol commands `0x4C/0x4D` now
  return status 4 (settings blob field kept reserved for v8/v9 compatibility).
- cfgd lighting API accepts flags 0..7 (`proto.c` read mask `0x07` and validation 0..7), fixing the
  profile-switch flash checkbox; USB polling labels fixed to `µs`; 401 token prompt single-flight;
  key polling single-flight and paused when page hidden; key captures/recording stop on page change;
  `read_max` from profile used by memory read.
- Non-blocking runtime LED transport: `api_i2c_write_async()` drives I2C2 master writes from
  the I2C2 EV/ER interrupts (BTF-only master TX state machine, NVIC priority 2); blocking
  `api_i2c_write()` remains for boot-time LED controller configuration. `leds_service()` was
  reworked into a non-blocking per-bank transaction state machine (bank prefix C5FF/00FE,
  18 chunks of C5FF + 00FE/01FE + 19-byte data, final 00FD) so the main loop keeps servicing
  Hall ADC banks while each 2/19-byte LED transaction shifts out over I2C. `leds_off()` aborts
  an in-flight async transaction before queueing the suspend black frame. Measured on device:
  full Hall scan rate during animated rainbow/aurora/ripple effects is now **2162–2170 scans/s**
  (was ~530 scans/s with blocking LED writes; lighting off ~2299 scans/s), LED frames ~37/s
  (both banks) with `i2c_errors=0`; `hil_smoke.py` 14/14. Also strengthened
  `hil_smoke.py` `GET_LIGHTING` check (`effects_count >= 9`, `flags <= 7`, reject
  `SET_LIGHT_FLAGS(8)` with status 4 without changing active flags).
- Firmware hardening: idle auto-trim checks raw resting deviation instead of curve depth and keeps
  `key_filt` in sync (light finger pressure no longer shifts baseline); `keys_reset_state()` clears
  injected HID state; lighting deferred save generation widened to 32-bit, paused during restore/OTA
  writes (`lighting_hold_saves`), flushed before profile switch and acknowledged on
  `settings_save()`; animation phase uses overflow-safe integer math; `settings_apply_common_v7()`
  clamps act/rel/range/RT values; macro player validates slots/steps before/during playback to
  prevent OOB; `hil_smoke.py` profiles check handles multiple valid slots correctly.
- Tools/release hardening: `glw_flash`/`glw_hid` reject short reads and incomplete backup regions,
  `cmd_flash` aborts on incomplete backup, `cmd_raw` checksum covers payload; `ota_cli` validates
  stage limit and reply lengths and closes HID handles; `mkimage.py` rejects empty raw/invalid
  stock/flag and writes atomically, Makefile depends on stock and has `.ota` target;
  `release.py` bundles the public key, requires manifest/path-safe checksums/extra-file checks,
  validates dirty tree and `.ota` vs `.bin`.

### Removed
- Web panel mouse page (MCHOSE A7 Ultra) removed from the UI: `"mouse"` dropped from
  `profile.ui.pages`, `#page-mouse` markup and mouse-specific JS code/bindings deleted (CSS
  mouse styles removed). cfgd `/api/mouse*` backend endpoints and the A7 Ultra support code
  remain in place but are currently hidden from the panel.
- Combos/chords engine (`settings_combos` runtime processing, cfgd combo API/UI); settings blob
  bytes remain reserved for format compatibility.

## [0.3.0] - 2026-12-19

### Added
- Per-key depth-curve presets (settings blob v8, struct size 4092 B, automatic v7→v8
  migration preserving all settings; curves default to linear; v7 profile slots migrate on
  switch): `0` linear, `1` soft (ease-out, lighter press), `2` hard (ease-in, deeper press),
  `3` S-curve (smoothstep); 80 keys stored 2-bit packed in 20 bytes and applied to the
  clamped Hall depth before actuation/hysteresis, Rapid Trigger, DKS, combos/advanced depth
  logic and lighting depth/typing trail (range/full calibration unaffected). Protocol
  `0x4E GET_KEY_CURVE` / `0x4F SET_KEY_CURVE` (chunks ≤20, status 4 on invalid preset/range,
  RAM-only save `0x35`); cfgd `GET/POST /api/keys/config` gains `"curve"` per key, profile
  command map adds `get_key_curve`/`set_key_curve`, key editor adds curve preset selector
  with canvas graph preview comparing against linear. Verified on device: v7→v8 migration
  preserved all fields/CRC, curve write/readback/invalid status, save, reboot persistence,
  pack/unpack match and restore to linear.
- Virtual analog axes (4 shared axes, dedicated `J75A` v1 CRC32 flash blob at `0x08033000`,
  1 page / 52 B used): each axis maps a source scan key's effective Hall depth (after the
  per-key curve) through deadzone, saturation range, response curve (linear/soft/hard/S),
  invert and max output (1..127) to either relative mouse X/Y/wheel (accumulated fractional
  deltas per 8 ms tick into HID report id 5, merged with injection/macros) or a HID gamepad
  axis X/Y/Z/Rz (new Game Pad application collection, report id 6 signed -127..127 on
  interface 2 EP4). Updates at ~125 Hz in `axes.c`, pauses while USB is suspended. Protocol
  `0x51 GET_AXES` (4 × 10-byte configs), `0x52 SET_AXIS` (index + 10-byte config, RAM-only,
  status 4 invalid), `0x53 SAVE_AXES` (flash, status 3 on failure); cfgd `GET /api/axes`,
  `POST /api/axis`, profile commands `get_axes`/`set_axis`/`save_axes`, new «Оси» page with
  physical key selector, target, deadzone/range in mm, curve, invert, max output, live
  «depth → output» preview and save. Verified on device: GET defaults, validation statuses,
  set/readback/save/reboot persistence, `J75A` size/CRC, restore to disabled defaults and
  Windows HID enumeration showing the new Game Pad collection alongside vendor/keyboard/
  mouse/consumer collections (physical axis movement awaits user feel check).
- Host-fed lighting effects (0.3.3): cfgd Lua engine gains live `ctx.host.audio/cpu/temp`
  metrics (0..1) updated via `POST /api/scripts/host {audio?,cpu?,temp?}`; added bundled
  scripts `cfgd/scripts/audio_vu.lua`, `cpu_load.lua`, `temp_heat.lua` (vertical VU/heat
  meters with depth-independent visual feedback and pressed-key highlight). Added
  `tools/host_visualizer.py`: `--mode cpu` (Windows GetSystemTimes / Linux /proc/stat),
  `--mode temp` (Linux thermal sysfs, psutil, Windows WMI fallback, or `--temp-file`/
  `--temp-cmd`), `--mode audio` (`--source desktop` default WASAPI loopback of the default
  speaker via soundcard+numpy, `--source mic`, or `--source wav` 8/16-bit PCM loop) rendering
  a cava-like 16-band logarithmic FFT spectrum (60 Hz–8 kHz, fast attack / smooth decay) as
  monochrome white vertical bars; `--sink cdc` renders 80-key frames from the profile layout
  over CDC `HOST_FRAME`, `--sink cfgd` feeds `/api/scripts/host` for the Lua scripts. Verified
  CDC sink for all three modes on device: 30 frames/s, 30/30 host frames applied, built-in
  lighting returns after frames stop; WAV 440 Hz tone peaks in spectrum band 6; desktop
  loopback capture verified by playing a quiet 440 Hz tone through the default speaker and
  recording it back via the loopback device; cfgd Linux/Windows rebuilt.
- Full backup/restore (0.4.1): binary `.j75bak` backup (`J75B` v1, 37392 bytes = 16-byte
  header with version/header_size/payload_len/payload CRC32 + 8 settings slots × 0x1000 +
  macros blob 0x1000 + profile metadata 0x100 + virtual axes page 0x100). Validation checks
  every slot blob (`J75S` v8 CRC or erased), macros (`J75M` v1 CRC or erased), metadata
  (`J75P` v1 CRC, active slot valid/non-empty), axes (`J75A` v1 CRC and field ranges or
  erased), header/CRC and file length; erased slots/macros are normalised to 0xFF. Firmware
  protocol `0x64 WRITE_FLASH_PAGE`: chunked ≤56-byte page writer restricted to
  `0x08028000..0x080330FF`, sequential offsets, erase/program/verify on the final chunk
  (status 3 flash/verify error, 4 bad args/order). cfgd profile command map adds
  `write_flash_page: 100`, API `GET /api/backup` (metadata + hex data),
  `POST /api/restore {data}` (validate all, write slots/macros/axes then metadata last,
  reboot), «Профили» page adds download `.j75bak` / restore-from-file UI. Verified on device:
  full 37392-byte backup built, all pages restored, reboot, and re-read flash byte-identical;
  `0x64` rejects bad address/alignment/order with status 4 and preserves metadata/profile
  after page rewrite; cfgd Linux/Windows built, UI/JS checks pass.

- Canonical physical layout map: added `cfgd/profiles/jet75ii.layout.json` (80 keys
  `{label, i, x, y, w, h}` on a 16×6u grid, `i` = firmware scan index; odd scan indices map
  to keymap index `(i-2) mod 80` via `scan_to_key()`). The user-supplied `keyboard-layout.json`
  was validated against cfgd `ui.layout` and the firmware default layer-0 keymap: 80/80 keys
  match, geometry has no overlaps/out-of-grid keys, unique scan indices/labels. Added
  `tools/layout_map.py` offline validator/converter (`--apply-profile` writes compact cfgd
  `ui.layout` rows from coordinate JSON); `tools/hil_layout_check.py` now reads the canonical
  layout file (profile fallback). Docs updated (HARDWARE, tools README, cfgd README).

- Safe self-OTA over HID (0.4.2): `firmware/tools/mkimage.py` now also writes
  `build/jet75_fw.ota` (`J75O` v1, 16-byte header: magic, version=1, header_size=16, raw_len,
  raw_crc32 + raw linked code, max 56,320 B; skipped with warning when raw exceeds staging).
  Firmware protocol `0x65 OTA_BEGIN` (size/CRC, returns max stage 56320 and chunk 56),
  `0x66 OTA_DATA` (sequential offset == received, 1..56 B chunks buffered into 256-byte pages
  written+verified in staging flash, response always reports current received), `0x67
  OTA_FINISH` (pads last page, recomputes CRC32 from staging flash; status 3/4/5 on flash/
  args/CRC error leaves old firmware running; on success sets trial flag, replies page count,
  then calls `ota_apply_ram`). New `ota.c/.h`: staging regions A `0x08034000..0x0803FDFF`
  (190 pages), B `0x0802B100..0x0802BFFF` (15 pages after metadata), C
  `0x08033100..0x08033FFF` (15 pages after axes) = 220 pages max; the last two pages of the
  256 KiB window (`0x0803FE00..0x0803FFFF`) are never written (hardware test: writing them
  breaks bootloader boot). `ota_apply_ram` is placed in `.ramfunc` inside `.data` (Link.ld;
  copied to SRAM by startup), calls no flash functions, unlocks FPEC, erases/programs/byte-
  verifies every app page at `0x08005000`, clears bootflag page bit0 preserving the rest,
  locks FPEC and resets; failures leave trial bit 1 → native Upgrader `0x41E4:0x211B`.
  Added `tools/ota_cli.py` (package validate, upload with retries, waits for custom `bf=0`,
  detects Upgrader fallback, `--verify` READ_FLASH comparison, `--check` offline). cfgd:
  profile commands `ota_begin: 101`, `ota_data: 102`, `ota_finish: 103`; proto helpers;
  `POST /api/ota {data}` (hex `.j75ota`, validates J75O v1/size/CRC32, streams chunks, returns
  bytes/crc32/chunks/pages/rebooting); «Профили» page adds «Прошивка (OTA)» card/file input;
  `tools/hil_smoke.py` adds OTA guard check (bad begin size/status 4, idle finish status 4,
  capabilities 56320/56); docs updated (PROTOCOL, ARCHITECTURE, HARDWARE, FIRMWARE_API,
  FLASHING, README, cfgd/README, tools/README, ROADMAP). Verified on device: full 49520-byte
  self-OTA rebooted into custom firmware `bf=0` and `--verify` matched all bytes; wrong CRC
  returned status 5 with old firmware alive; 0-size begin/idle data/incomplete finish returned
  status 4; diagnostic discovery: writing staging pages 190/191 (`0x0803FE00..0x0803FFFF`)
  caused reset into Upgrader, fixed by limiting stage A to 190 pages.

- Boot recovery key combination (0.4.2): holding Esc (scan 50) + Backspace (scan 44) at
  power-on, both ≥300 filtered ADC counts below the 80-key mean raw value for 16 consecutive
  scans during initial baseline calibration, sets the trial flag and resets into the native
  Upgrader (`0x41E4:0x211B`). Detection runs only while uncalibrated before USB enumeration;
  board constants `BOARD_RECOVERY_KEY_A/B`, `BOARD_RECOVERY_RAW_MARGIN`, `BOARD_RECOVERY_SCANS`;
  `keys_boot_recovery()` exported; `main()` calls `enter_upgrader()`; docs updated (FLASHING,
  ARCHITECTURE, HARDWARE, FIRMWARE_API, ROADMAP). Device updated via self-OTA to timestamp
  04:18:10 (raw 49652 B), self-OTA `--verify` matched and `hil_smoke.py` 13/13; physical
  Esc+Backspace hold at power-on awaits user press check (resting raw offsets ≤130 counts,
  margin 300, so normal boot is unaffected).

- Tunable USBHS HID polling rate (0.4.3): keyboard EP3 and extended HID EP4 `bInterval`
  in `MyCfgDescr_HS/FS` are selectable via six modes — 0: 8 kHz (HS bInterval 1, 125 µs),
  1: 4 kHz (2, 250 µs), 2: 2 kHz (3, 500 µs), 3: 1 kHz (4, 1 ms), 4: 500 Hz (5, 2 ms),
  5: 250 Hz (6, 4 ms); FS clamps to 1 ms frames except 500/250 Hz (2/4 ms); config EP1/EP2
  stay at 1 ms. Mode persisted in active profile settings blob v8 in former unused
  `light_pad` byte (renamed `usb_poll_mode`; size 4092/version 8 unchanged, old v8 blobs read
  0 = 8 kHz, v7 migration defaults 0). New `usb_desc_*`/`api_usb_*` poll helpers patch
  descriptor offsets 33/90; `main()` applies mode before `api_usb_init()`. Protocol
  `0x68 GET_USB_POLL` (mode, HS/FS bInterval, nominal Hz), `0x69 SET_USB_POLL` (validate,
  save, reply, clear trial flag, reset to re-enumerate; status 4/3 on errors),
  `0x6A INJECT_GAMEPAD` (report id 6 on EP4 for latency verification through the
  non-exclusive gamepad HID collection). Profile switch to a different stored rate clears
  trial flag and resets from the super-loop. cfgd profile commands
  `get_usb_poll: 104`, `set_usb_poll: 105`; API `GET /api/usb_poll` /
  `POST /api/usb_poll {mode}`; «Обзор» page card «USB polling (HID)» with mode select and
  apply (saves + reconnects). Added `tools/hid_latency.py` (gamepad X pulse via 0x6A,
  press/release min/avg/p50/p95 stats, `--json`); `hil_smoke.py` adds `GET_USB_POLL`
  validation (now 14 checks). Verified on device: all modes set via 0x69 with reconnect +
  bf=0 in ~1.3–2.2 s; rapid switch while bf=1 stays in app thanks to trial-flag clear;
  latency 8 kHz avg 0.31–0.37 ms (p95 0.51–0.68), 1 kHz 1.01 ms, 500 Hz 1.06/1.93 ms,
  250 Hz 2.88/3.99 ms press/release; Hall scan unaffected (~550–580 scans/s, errors=0).
- Signed release artifacts and release notes (0.4.3): `docs/release-signing-key.pub`
  (Ed25519 public key `376de6e1…451d6e`; private seed kept outside repo at
  `work/agents/release-signing.key`), `tools/release.py` (`keygen`, `build`, `verify`):
  packages `jet75_fw.bin`, `jet75_fw.ota`, `cfgd-windows.zip`, `cfgd-linux.tar.gz`,
  `jet75-tools.zip`, generates `RELEASE_NOTES.md` from CHANGELOG `[Unreleased]` with artifact
  hashes/HIL checklist, `release-manifest.json`, `SHA256SUMS`, Ed25519 `SHA256SUMS.sig`;
  `verify --dir` checks signature+checksums+manifest (PyNaCl). Local signed bundle built in
  `work/release/jet75-v0.3.0` and verified; docs `docs/RELEASE.md` added with release
  process, signing key handling, HIL checklist and measured USB polling latency table;
  CI uploads `jet75_fw.ota`; ROADMAP 0.4.3 marked done on `main`.

- Lighting extras completion (0.3.1): two new built-in effects — `7` «Аврора» (two
  interfering diagonal integer-sine waves flowing between colour1 and colour2 with depth
  white-wash) and `8` «Рябь» (concentric waves radiating from the centre with white crests and
  depth wash); `SETTINGS_LIGHT_EFFECTS` is now 9 (`GET_LIGHTING[11]=9`, Fn effect cycling
  0..8 skipping off/5, cfgd effect list/fallback updated). Optional profile-switch flash:
  `settings_light_flags` bit2 (`0x04`, mask extended to `0x07` in settings sanitize/save,
  protocol `0x49` and cfgd `/api/lighting` `flags` 0..7); `profiles_switch()` calls
  `lighting_profile_flash(slot)` after `lighting_invalidate()`, overriding the active effect
  for 320 ms with a slot-coloured pulse toward white (hue = slot×32°, scaled by master
  brightness; skipped for live colours/off/brightness 0). cfgd lighting page adds checkbox
  «Смена профиля»; docs updated (PROTOCOL, FLASHING, FIRMWARE_API, README, cfgd/README,
  ROADMAP). Verified on device: GET_LIGHTING effects_count=9, effect set/readback for 7/8,
  flags=7 accepted and flags=8 rejected status 4; save/store/profile switch round-trip kept
  flags=7 and switching slots exercised `lighting_profile_flash()` without reboot/errors
  (slot 1 cleared and flags restored to 3 afterwards). Physical appearance of the new effects
  and profile-switch flash awaits user visual check.

- **v0.3.0 release**: firmware `GET_INFO` reports `jet75-fw 0.3 ...`, cfgd reports `cfgd 0.3`;
  official signed bundle `work/release/jet75-v0.3.0` (firmware `.bin`/`.ota`, cfgd Windows
  zip / Linux tar.gz, tools zip, release notes, manifest, Ed25519 `SHA256SUMS.sig`),
  verified with `tools/release.py verify`; git tag `v0.3.0`.

## [0.2.0] - 2026-12-19

### Added
- **v0.2.0 release**: firmware `GET_INFO` now reports `jet75-fw 0.2 ...`, cfgd reports
  `cfgd 0.2`; cfgd lighting page gained a stale-controls guard (compares patches with the
  last known device state, applies optimistic partial updates, edits Caps/Fn flag bits
  independently, and silently re-reads `/api/lighting` every 1.5 s / on focus while idle so
  an old panel snapshot cannot overwrite lighting); added `tools/hil_smoke.py` automated
  post-flash smoke checks and `tools/hil_layout_check.py` guided physical mapping check.
- Onboard keyboard macros: 8 slots × 32 steps, 16-byte names, packed 276-byte definitions,
  hold-loop / toggle / play-once modes, key (with modifiers), delay, media, system and mouse
  steps (buttons, relative dx/dy, wheel). Separate CRC32 blob at `0x0802A000` (`J75M` v1),
  no dependency on host software; keymap action `0x60` binds a key to a slot.
- Firmware protocol commands `0x56..0x5B` (chunk read/write, validate+save, preview once,
  stop all, capabilities).
- cfgd «Макросы» page: per-slot step editor (add/reorder/delete, all step types), save to
  keyboard, save+preview once, stop; keymap editor type «Макрос» with slot and mode selector;
  API `GET /api/macros`, `POST /api/macro`, `POST /api/macro/play`, `POST /api/macro/stop`.
- `tools/macro_cli.py`: caps/info/get/set/play/stop over the vendor HID protocol.
- Advanced keys 2.0 (settings blob v6, `0x1000` bytes = 16 pages at `0x08028000`, automatic
  v5→v6 migration preserving thresholds/keymap/lighting/RT/advanced keys):
  - DKS / Dynamic Keystroke: up to 4 depth stages (0.1 mm thresholds, 0.04 mm release
    hysteresis) with keyboard HID actions (usage + modifiers) per stage;
  - Auto-Shift: hold ≥ threshold sends the key's resolved action with LShift; delayed output
    so short taps emit only the normal key;
  - One-Shot modifiers and Fn layers: tap arms the keymap action for the next physical key,
    hold works normally, non-one-shot presses while held cancel the arm;
  - Tap-Dance: 1 tap = keymap action, 2 taps = tap2, 3 taps = tap3, hold = hold action, with
    the threshold also serving as inter-tap window;
  - cfgd keys editor: new «Дополнительная функция» options with DKS stage rows, Auto-Shift /
    One-Shot descriptions, Tap-Dance tap2/tap3 actions and shared hold/time fields; badges
    `DKS/AS/OS/TD` on the layout; API fields `adv_dks_thr`, `adv_dks_actions`, `adv_tap2`,
    `adv_tap3` in `GET/POST /api/keys/config`.
- Firmware protocol commands `0x4A GET_ADV2` / `0x4B SET_ADV2` (16-byte extended per-key
  records, chunks of 3 keys); `SET_ADV` now accepts advanced types 0..7.
- Supplemental USB CDC ACM virtual COM port (IAD composite `0xEF/0x02/0x01`, interfaces 3+4;
  EP5 notify IN, EP6 bulk IN, EP7 bulk OUT; 512 B HS / 64 B FS) independent of HID; CDC class
  requests, line-coding storage and endpoint halt handling; HID interfaces unchanged.
- Framed CDC host protocol (`A5 5A | type | len u16 | payload | CRC-16/CCITT-FALSE`):
  `PING`, `INFO`, `STATUS` (debug flags/counters), `DEPTH`/`RAW`/`BASE` snapshots,
  `STREAM_DEPTH` (1..1000 Hz, unsolicited `0xB0` depth telemetry frames), `HOST_FRAME`
  (240-byte RGB applied to RAM live colours at bulk speed, silent).
- `tools/cdc_cli.py`: auto-detects the COM port by VID/PID; `info`, `status`, `ping`, `bench`,
  `depth`, `raw`, `base`, `stream` (CSV export), `light` (PC-side rainbow/wave/breathe/solid
  animations); exports reusable `CdcLink`. Verified on Jet75-II under Windows: 250 Hz depth
  stream with 0 drops, 120 fps host RGB frames applied, HID config channel unaffected.
- `lighting_live_active()` helper and `api_usb_cdc_*` transport wrappers.
- Combos / chords (settings blob v7, `0x1000` bytes = 16 pages at `0x08028000`, struct 4072 B,
  automatic v6→v7 migration preserving thresholds/keymap/lighting/RT/advanced keys/macros):
  16 chord slots, 2..4 physical scan keys each, 10..250 ms press window, action = keyboard HID
  key+mods / consumer / system. Pending-key suppression with release-to-normal fallback (held
  keys resume; already-released keys get a 30 ms tap pulse); combo action held until all member
  keys are released; blocked members excluded from Fn/one-shot/SOCD/advanced key logic.
- Firmware protocol commands `0x4C GET_COMBO` / `0x4D SET_COMBO` (8-byte records, chunks of 7).
- cfgd «Комбо» page: slot selector, clickable physical keyboard layout to pick 2–4 members,
  window ms, action type/editor (keyboard mods+usage, media, system), preview, save/clear/refresh;
  API `GET /api/combos`, `POST /api/combo`; profile command map/page list updated.
- RS (Rapid Strike) analog pair advanced key (`adv_type 8`): while both paired keys are held,
  the deeper live Hall depth stays active and the shallower one is suppressed; equal depths
  fall back to the later-pressed key, crossing depths switches immediately. Settings store uses
  existing `adv_partner` (blob v7 now accepts types 0..8); cfgd «Дополнительная функция» adds
  «RS — Rapid Strike» with shared auto-paired partner selector and `RS` layout badge.
  (LT pair semantics remain unimplemented.)
- cfgd macro live recording: «● Записать» / «■ Остановить запись» on the «Макросы» page captures
  physical key presses/releases with modifier mask and inter-key delays (≥25 ms) into the current
  slot up to the 32-step limit; events are intercepted so the panel/browser does not react;
  recording stops automatically on slot switch/reload/clear/limit; steps remain editable and are
  saved to keyboard flash with the slot.
- cfgd macro JSON import/export on the «Макросы» page: «Экспорт в JSON» fills a textarea with the
  current slot `{name, steps}`; «Импорт из JSON» accepts `{name?, steps:[...]}` or a bare step
  array, validates/sanitizes every step against the slot limits (≤32 steps, usage/mods/delay/
  mouse ranges, 16-byte name) and updates the editor (save still required); «Копировать» and
  «Вставить из буфера» buttons use the clipboard with textarea fallback.
- LT (Lift-Tap) partner pair advanced key (`adv_type 9`): paired plain keys output normally while
  held; releasing one while the partner is still physically held re-triggers the still-held
  partner (25 ms output suppression gap, then resumed held action = fresh host keydown); releasing
  both together does not trigger. Reuses existing `adv_partner` and Mod-Tap runtime arrays
  (blob v7 now accepts types 0..9, no new RAM); cfgd option «LT — Lift-Tap» with shared
  auto-paired partner selector and `LT` badge; `SET_ADV` accepts type 9 (clean rebuild required
  when upgrading incrementally from the pre-RS build due to header macro count).
- Idle resting-baseline auto-trim safeguard: when no key is down and all filtered depths stay
  ≤160 units (0.4 mm) for 1.5 s, `key_base[]` is re-anchored to current resting sensor values;
  absorbs slow Hall/thermal/mechanical drift that otherwise causes phantom depths or shifted
  thresholds. Active typing resets the timer; no flash writes and no protocol changes.

- cfgd keymap JSON export/import: «Экспорт JSON» on the «Раскладка» page dumps the selected layer
  as `{"layer":N,"actions":[[type,a,b] ×80]}`; «Импорт JSON» accepts the object or a bare
  80-action array, validates each `[type,a,b]` as 0..255, writes the layer to keyboard flash via
  `/api/keymap` and refreshes the grid/editor/key cards.

- Profile slots (settings blob v7, 8 independent profiles): slot 0 = legacy settings region
  `0x08028000`, slots 1..7 at `0x0802C000 + (slot-1)*0x1000` (full v7 blobs), one metadata page
  at `0x0802B000` (`J75P` v1, CRC32: active slot + 8 × 16-byte names). Boot loads the active
  slot; protocol `0x5C GET_PROFILE`, `0x5D PROFILE_SWITCH`, `0x5E PROFILE_STORE`,
  `0x5F PROFILE_RENAME`, `0x63 PROFILE_CLEAR` (statuses 4 bad slot, 5 empty/invalid slot,
  6 flash/meta error); keymap action `0x70` (`a`=slot) requests a switch applied after all keys
  are released; switching reloads RAM settings, invalidates lighting for a full LED frame
  re-send and resets key/macro runtime state; macros stay shared. cfgd «Профили» page
  (names/store/switch/clear, active/saved/empty badges) + API `GET /api/profiles`,
  `POST /api/profile/{switch,store,name,clear}`, keymap editor action «Профиль» with slot
  selector. Verified on device: rename/store/switch, per-profile lighting isolation, reboot
  persistence, clear/restore; firmware RAM +16 B (bss 29856).
- Lighting extras (0.3 start): new built-in effect `6` «Шлейф нажатий» / typing trail —
  pressed keys flash colour2→white by Hall depth and released keys decay back to colour1
  (~0.6 s, 80-byte per-key trail state); status indicator overlay flags in the former
  `light_pad` byte of settings blob v7 (struct still 4072 B, no migration): bit0 lights any
  base-layer Caps Lock key white while the host Caps LED (`hid_kbd_leds` bit1) is on, bit1
  lights Fn keys white while a held Fn/one-shot layer is active; protocol GET_LIGHTING
  `[12]=flags`, new `0x49 SET_LIGHT_FLAGS` (deferred save); cfgd lighting page adds effect
  «Шлейф нажатий» and checkboxes «Caps Lock» / «Fn», `/api/lighting` gains `"flags"` (0..3);
  Fn+D effect cycling now walks 0..4,6 skipping 5 (off). Build: firmware Makefile uses
  `-MMD -MP` header dependency files so header edits trigger correct rebuilds.
- Automatic backlight shutoff while the host USB bus is suspended (PC sleep, hibernate or
  shutdown with +5V standby power, no host daemon): `api_usb_suspended()` exposes the USBHS
  suspend/wakeup interrupt state (`USBHS_DevSleepStatus` bit1); on suspend `lighting_tick()`
  freezes animation and `leds_off()` aborts any partial transfer, zeroes both banks and lets
  `leds_service()` push one all-black frame (both LED controllers off); on resume every LED is
  invalidated and the current effect/status overlay is re-sent in full. If VBUS is actually
  cut the MCU resets normally; verified the suspend/resume render path with a timed simulated
  suspend window (frames pause, zero I2C errors, effects resume) and final build on hardware.
- 0.3 roadmap planning section updated with concrete prioritized work items and status.

### Fixed
- **Recurring +2-key layout shift (`asd` → `guo`, `qwerty` → `y9-` + Backspace/Enter) eliminated**:
  the per-bank ADC trigger moved from TIM4 CC4 to a single software start (`EXTSEL=None` +
  `SWSTART`). No timer remains in the trigger path, so flash-save interrupt blackouts / timer
  state can no longer inject an extra conversion and rotate the ADC→DMA stream by one word.
  Software-triggered dual scans deliver ranks in natural stock keymap order; `sensor_process()`
  permutes ADC2/high-half samples (`+2` for odd raw indices) back to the established scan
  layout used by the old firmware, key engine, per-key settings and cfgd profiles. Verified on
  device with full keyboard rows (all keys match the old layout map); added guided HIL
  regression `tools/hil_layout_check.py`.
- **USB wedge on host keyboard LED output (Caps/Num/Scroll change)**: the EP0 control-write
  data-out handler never armed the IN status-stage ZLP after consuming a class `SET_REPORT`
  payload, and the keyboard-interface branch read `hid_kbd_leds` only when `SetupReqLen == 0`
  (never true for wLength=1), so the first host LED report (e.g. toggling Caps Lock) left the
  control transfer incomplete and the whole composite device unresponsive. The data-out
  handler now updates `hid_kbd_leds` when data arrives and arms the IN status stage once
  `USBHS_SetupReqLen == 0` (matching WCH's composite HID reference), so host LED reports
  complete normally and feed the Caps Lock status indicator.
- **Dark LED backlight root cause**: the `api_gpio` helpers now enable the target GPIO port's
  APB2 clock gate (`RCC_APB2PeriphClockCmd`) before configuring pins. The HAL refactor had
  dropped the explicit GPIOA/GPIOB/GPIOC clock enable, so GPIOA register writes were silently
  ignored: PA11/PA12 (board control outputs that stock init drives high, required by the LED
  controllers) stayed floating inputs while the controllers still ACKed I2C frames — frames and
  error counters looked healthy but the LEDs never lit. Restores PA11/PA12 outputs high,
  PA13/PA14 low, PA0..7 analog inputs, PB0 AIN and PC0..PC3 outputs.
- LED I2C transport aligned with stock V1.16: `api_i2c_write` waits for BTF
  (`I2C_EVENT_MASTER_BYTE_TRANSMITTED`, as stock `0xb384` does) after every byte before the
  next byte/STOP; `api_i2c_init` uses the stock 16:9 fast-mode duty cycle; `leds_service` sends
  the extra `C5FF`/`00FE` prefix before each bank frame (stock `0xb1d2` wrapper), keeps the exact
  18-chunk + `0x00FD` commit sequence and drops the non-stock 10 ms per-frame cooldown.

## [0.1.0] - 2026-12-18

First public release candidate.

### Added
- Clean-room Jet75-II firmware for WCH CH32V307: dual-ADC/DMA 80-key Hall scan,
  calibration, per-key actuation/hysteresis/dead zones, Rapid Trigger (normal + continuous).
- 4-layer keymap, NKRO, consumer/system actions, advanced keys (Toggle, Mod-Tap, SOCD),
  guided full-travel calibration, host HID injection (keyboard/consumer/mouse).
- Lighting engine: 6 effects, per-key static colours, live colour stream over HID,
  Lua 5.4 lighting scripts (cfgd thread, 25 fps), deferred flash saves.
- Modular HAL API layer (`firmware/src/api/`): system/time/GPIO/ADC/I2C/flash/USB/IRQ.
- Own 64-byte vendor HID protocol (commands `0x01`..`0xFE`), cfgd JSON API and embedded
  web panel (Win32 + WebView2 on Windows, standalone server on Linux), token auth.
- Host tools: `glw_flash.py` (flash/backup/restore, native Upgrader), `custom_hid.py`,
  `glw_hid.py`, `gen_leds_inc.py`, probe helpers.
- Safe trial boot + watchdog + automatic Upgrader fallback and stock V1.16 rollback.
- CI workflow for firmware and cfgd (Linux + Windows) builds.

### Security
- API token (32 hex, per-machine) required for all `/api/*` routes; optional LAN bind for
  phone access with token.
