# Roadmap

Status: **v0.1.0** public release candidate. Versions follow SemVer; user-visible firmware
and cfgd changes go into `CHANGELOG.md`.

## Released in 0.1.0

- CH32V307 bare-metal firmware with modular HAL API (`firmware/src/api/`).
- 80-key dual-ADC/DMA Hall scan, calibration, per-key thresholds, Rapid Trigger, dead zones.
- 4 layers, keymap, NKRO, consumer/system actions, Toggle/Mod-Tap/SOCD advanced keys,
  full-travel calibration, host HID injection (keyboard/consumer/mouse).
- Lighting engine: 6 effects, per-key static colours, live stream, Lua 5.4 scripts.
- Own vendor HID protocol, cfgd config server + embedded web panel (Windows/Linux), token auth.
- Native Upgrader flashing/rollback tooling, trial-boot + watchdog fail-safe, CI.

## In progress for 0.2 — Keymap & macros

- **Onboard macros** (implemented on `main`, unreleased): 8 slots × 32 steps, 276-byte packed
  slot definitions, hold/toggle/once modes, key/media/system/mouse steps with per-slot delays,
  CRC32 blob at `0x0802A000` (`0x56..0x5B`), keymap action `0x60`, cfgd step editor + JSON API
  + keymap binding, `tools/macro_cli.py` CLI. Remaining nice-to-haves: live recording and
  JSON import/export in the panel.
- **Advanced keys 2.0** (implemented on `main`, unreleased): DKS / Dynamic Keystroke (up to 4
  depth stages with release hysteresis), Auto-Shift (hold = Shift + key), One-Shot
  modifiers / Fn layer for the next key, Tap-Dance (1/2/3 taps + hold). Settings blob v6
  (`0x1000` bytes at `0x08028000`, v5 auto-migrates), protocol `0x4A/0x4B` (`GET_ADV2`/
  `SET_ADV2`), cfgd editor + API; config readback and reboot persistence verified, physical
  key-feel testing still pending.
- Remaining for 0.2: RS/LT pairs, Combos/chords, profile slots (per-key profile switching)
  with cfgd UI; optional macro live recording/import-export in the panel.

### 0.3 — Analog & lighting extras
- Custom depth curves per switch, virtual analog axis (HID gamepad/mouse from key depth).
- More lighting effects/zones, status indicators (Caps/Fn/Win/Layer) via RGB.
- Host-fed effects (audio/CPU/temperature) using existing Lua + live colour API.

### 0.4 — USB / OTA / release polish
- Tunable polling rate up to 8 kHz on USBHS, verify latency and scan timing.
- Safe self-OTA over HID with image validation and fallback to native Upgrader.
- Recovery key combination at boot, settings import/export, signed release artifacts,
  automated HIL smoke scripts (GET_INFO/PING/READ_FLASH).

### Repository housekeeping
- Keep `firmware/src/api/*` free of feature logic; new features are modules with init + tick
  and documented in `docs/FIRMWARE_API.md`.
- Every protocol/API addition updates `docs/PROTOCOL.md`, cfgd panel/API and `CHANGELOG.md`.
- CI must keep firmware + cfgd (Linux and Windows) green; releases get a Git tag `vX.Y.Z`
  and a GitHub Release summary derived from `CHANGELOG.md`.
