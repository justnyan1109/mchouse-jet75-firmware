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

## Next milestones

### 0.2 — Keymap & macros
- Onboard macros: per-key macro slots, recorder/editor in cfgd, hold/toggle/once modes,
  keyboard/media/mouse steps with delays, EEPROM/blob persistence and import/export.
- DKS (dual-key select), RS/LT, Tap-Dance, Combos/chords, Auto-Shift, One-Shot layers/mods.
- Profile slots (per-key profile switching) with cfgd UI.

### 0.3 — Analog & lighting extras
- Two-stage actuation (different actions at two depths), custom depth curves, virtual analog
  axis (HID gamepad/mouse from key depth).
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
