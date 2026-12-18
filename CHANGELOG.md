# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and
[Semantic Versioning](https://semver.org/).

## [Unreleased]

### Added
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
