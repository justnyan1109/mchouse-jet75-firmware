# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and
[Semantic Versioning](https://semver.org/).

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
