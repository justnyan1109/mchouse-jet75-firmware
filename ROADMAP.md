# Roadmap

Status: **v0.3.0** released (2026-12-19) ? includes all planned 0.3 analog/lighting/host-fed
features and 0.4 backup/OTA/recovery/USB/release polish. Remaining physical feel checks are
post-release validation. Versions follow SemVer; user-visible firmware and cfgd changes go
into `CHANGELOG.md`.

## Execution plan (prioritized)

1. **0.2 stabilization and release — done (`v0.2.0`)**: firmware/cfgd version 0.2, lighting
   stale-controls guard, `tools/hil_layout_check.py` mapping check, `tools/hil_smoke.py`
   automated post-flash checks; physical feel items tracked below.
2. **0.3.1 Lighting extras — done on `main`**: typing-trail effect, Caps/Fn status indicators,
   aurora (`7`) and ripple (`8`) effects (9 total, `GET_LIGHTING[11]=9`), optional
   profile-switch 320 ms slot-coloured flash via `settings_light_flags` bit2 (`0x49` mask
   `0x07`, cfgd «Смена профиля» checkbox), USB-suspend blackout; physical visual check
   pending user.
3. **0.3.2 Analog extras — done on `main`**: per-key depth-curve presets (linear/soft/hard/
   S-curve, protocol `0x4E/0x4F`, settings blob v8 migration, cfgd graph preview) and
   4 virtual analog axes (mouse X/Y/wheel or gamepad X/Y/Z/Rz report id 6, deadzone/range/
   curve/invert/max, `J75A` flash blob, `0x51..0x53`, cfgd «Оси» page).
4. **0.3.3 Host-fed effects — done on `main`**: `tools/host_visualizer.py` (CPU / temperature /
   audio VU, CDC `HOST_FRAME` or cfgd `--sink cfgd`), Lua scripts `audio_vu` / `cpu_load` /
   `temp_heat` with `ctx.host.audio/cpu/temp` fed via `POST /api/scripts/host`.
5. **0.4.1 Backup/restore — done on `main`**: `.j75bak` (`J75B` v1, CRC32/version validation,
   37392 bytes) covering all 8 profile slots, macro blob, profile metadata/names/active slot
   and virtual axes page; firmware `0x64 WRITE_FLASH_PAGE` chunked verified page writer limited
   to data flash; cfgd `GET /api/backup`, `POST /api/restore` and «Профили» download/restore UI.
6. **0.4.2 Recovery & OTA — done on `main`**: `J75O` v1 `.ota` package from
   `mkimage.py`; firmware `0x65 OTA_BEGIN` / `0x66 OTA_DATA` / `0x67 OTA_FINISH` stages raw
   code in free flash regions A/B/C (220 pages = 56,320 B, last two flash pages excluded
   after hardware showed writing them breaks boot), verifies read-back CRC32, sets trial flag
   and applies via RAM-resident `.ramfunc` with byte-per-page verify and reset; failures fall
   back to native Upgrader. Tools `ota_cli.py` (`--verify`/`--check`), cfgd `POST /api/ota`
   and «Профили» OTA card, `hil_smoke.py` guard check. Boot recovery key combination:
   hold Esc (scan 50) + Backspace (scan 44) at power-on during calibration (both ≥300 raw
   counts below 80-key mean for 16 scans) → trial flag + reset into native Upgrader;
   `keys_boot_recovery()` checked in `main()`. Physical hold check pending user verification.
7. **0.4.3 USB/polish — done on `main`**: tunable USBHS HID polling modes (8k/4k/2k/1k/
   500/250 Hz for EP3/EP4 via `0x68/0x69`, cfgd «USB polling (HID)» card, active profile
   setting in former `light_pad` byte; FS clamps to 1 ms), `0x6A INJECT_GAMEPAD` +
   `tools/hid_latency.py` latency verification (8 kHz avg ~0.31–0.37 ms, 250 Hz ~2.88–3.99 ms),
   signed release bundles (`tools/release.py` Ed25519 keygen/build/verify, public key
   `docs/release-signing-key.pub`, local verified bundle `work/release/jet75-v0.3.0`,
   `docs/RELEASE.md`), `hil_smoke.py` expanded to 14 checks, release notes generated from
   CHANGELOG. Official release cut as **v0.3.0** (firmware/cfgd version 0.3, tag `v0.3.0`, signed bundle `work/release/jet75-v0.3.0`).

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
  + keymap binding, `tools/macro_cli.py` CLI. Live recording added in cfgd (keydown/keyup +
  modifier mask + delays, intercepted while recording) and JSON import/export in the panel
  (textarea + copy/paste buttons, validated/sanitized steps, unsaved-until-apply editing).
- **Advanced keys 2.0** (implemented on `main`, unreleased): DKS / Dynamic Keystroke (up to 4
  depth stages with release hysteresis), Auto-Shift (hold = Shift + key), One-Shot
  modifiers / Fn layer for the next key, Tap-Dance (1/2/3 taps + hold). Settings blob v6
  (`0x1000` bytes at `0x08028000`, v5 auto-migrates), protocol `0x4A/0x4B` (`GET_ADV2`/
  `SET_ADV2`), cfgd editor + API; config readback and reboot persistence verified, physical
  key-feel testing still pending.
- **CDC ACM host channel** (implemented on `main`, unreleased): supplemental virtual COM port
  (interfaces 3+4, bulk EP6 IN/EP7 OUT, independent of HID) with framed binary protocol —
  debug `STATUS`/snapshots, 1..1000 Hz depth telemetry stream, PC-generated RGB frames at bulk
  speed (`HOST_FRAME`); `tools/cdc_cli.py` host CLI/library; verified under Windows at 250 Hz
  stream and 120 fps host frames with HID unaffected.
- **Combos / chords** (implemented on `main`, unreleased): 16 chord slots for 2..4 physical
  keys each, 10..250 ms press window, keyboard/consumer/system action, pending-key suppression
  with tap-pulse fallback for solo presses. Settings blob v7 (`0x1000` bytes at `0x08028000`,
  struct 4072 B, v6 auto-migrates), protocol `0x4C/0x4D` (`GET_COMBO`/`SET_COMBO`), cfgd API
  (`GET /api/combos`, `POST /api/combo`) + interactive «Комбо» page; config readback and reboot
  persistence verified, physical chord-feel testing pending.
- **RS (Rapid Strike) analog pairs** (implemented on `main`, unreleased): per-key `adv_type 8`
  with partner index; while both keys are held the deeper Hall depth wins (ties → later pressed
  key), instant switch when depths cross; cfgd auto-pairs both keys, shared partner selector
  with SOCD, `RS` badge and description; no new protocol command/blob bump (v7 accepts type 8).
- **Idle baseline auto-trim safeguard** (implemented on `main`, unreleased): when no key is down
  and all filtered depths stay ≤160 units (0.4 mm) for 1.5 s, `key_base[]` is re-anchored to
  current resting values, absorbing slow Hall/thermal/mechanical drift that caused phantom
  depths; active typing resets the timer, no flash writes or protocol changes.
- **LT (Lift-Tap) partner pairs** (implemented on `main`, unreleased): per-key `adv_type 9` with
  `partner`; holding both keys and releasing one re-triggers the still-held partner via a 25 ms
  release gap and resumed held output (fresh press at host); releasing both together does nothing.
  cfgd shares the auto-paired partner selector with SOCD/RS, adds LT description and `LT` badge;
  uses existing `adv_partner` (blob v7 accepts types 0..9), no new RAM arrays/protocol commands.
- **Profile slots** (implemented on `main`, unreleased): 8 independent settings profiles —
  slot 0 = legacy settings region `0x08028000`, slots 1..7 in free flash
  (`0x0802C000 + (slot-1)*0x1000`), metadata page `0x0802B000` (`J75P` v1, CRC32) with active
  slot + 8 × 16-byte names; macros shared. Protocol `0x5C GET_PROFILE`, `0x5D PROFILE_SWITCH`,
  `0x5E PROFILE_STORE`, `0x5F PROFILE_RENAME`, `0x63 PROFILE_CLEAR`; keymap action `0x70`
  switches profile after all keys are released (`profiles_tick`); switching reloads settings,
  re-sends a full lighting frame and resets key/macro state. cfgd «Профили» page: rename,
  store current settings, switch, clear, active/saved/empty badges; keymap editor action
  «Профиль» with slot picker. Verified on device (store/switch/reboot persistence/clear,
  per-profile lighting isolation, macros intact); key-bound switch awaits physical press.
- **0.2 release polish** (done in `v0.2.0`): firmware/cfgd version 0.2, cfgd lighting
  stale-controls guard + auto-refresh, `tools/hil_smoke.py` automated post-flash checks,
  guided physical mapping check `tools/hil_layout_check.py`.
- Post-release physical validation still recommended: advanced keys, combos, RS/LT pairs,
  key-bound profile switch, full QWERTY rows via `tools/hil_layout_check.py`.

### 0.3 — Analog & lighting extras
- **Lighting extras (done on `main`)**: typing-trail effect `6`, aurora effect `7`
  (interfering diagonal sine waves between c1/c2), ripple effect `8` (concentric waves with
  white crests) — 9 effects total (`GET_LIGHTING[11]=9`); status indicator flags bit0 Caps/
  bit1 Fn and optional bit2 profile-switch 320 ms slot-colour flash (`settings_light_flags`,
  `0x49` mask `0x07`, `lighting_profile_flash()` called by `profiles_switch()`); protocol
  `0x49 SET_LIGHT_FLAGS` + `GET_LIGHTING[12]`, cfgd checkboxes + `/api/lighting` `flags` 0..7;
  automatic blackout on USB bus suspend (PC sleep/hibernate/shutdown) with full redraw on
  resume. Physical visual check of effects/flash pending user.
- **Custom depth curves per key (done on `main`)**: presets (linear/soft/hard/S-curve) per key
  affecting actuation/RT/DKS/trail, protocol `0x4E/0x4F`, cfgd key-editor selector + graph
  preview, settings blob v8 migration (v7 auto-migrates, 2-bit packed curves, struct 4092 B).
- **Virtual analog axes (done on `main`)**: 4 shared axes map source key effective depth to
  mouse X/Y/wheel relative motion or HID gamepad X/Y/Z/Rz (report id 6) with deadzone,
  saturation range, curve, invert and max output; protocol `0x51..0x53`, dedicated `J75A`
  flash blob at `0x08033000`, cfgd «Оси» page with live preview and save.
- **Host-fed effects (done on `main`)**: bundled Lua scripts `audio_vu`, `cpu_load`,
  `temp_heat` reading live `ctx.host.audio/cpu/temp` (fed via `POST /api/scripts/host`), plus
  `tools/host_visualizer.py` for CPU load, temperature (sysfs/psutil/WMI/file/command) and
  audio (WAV loop or optional microphone via sounddevice), rendering directly over CDC
  `HOST_FRAME` or feeding cfgd with `--sink cfgd`.

### 0.4 — USB / OTA / release polish
- **Canonical physical layout map (done on `main`)**: `cfgd/profiles/jet75ii.layout.json`
  (80 keys, 16×6u grid, scan-index semantics) + `tools/layout_map.py` validator (geometry,
  cfgd `ui.layout` sync, firmware default keymap via `scan_to_key()`); `hil_layout_check.py`
  uses the canonical file.
- **Full backup/restore (done on `main`)**: `.j75bak` (`J75B` v1) with all profile slots,
  names/meta/active slot, macros and virtual axes; CRC/version/active-slot validation before
  writing; firmware `0x64` verified page writer restricted to data flash; cfgd API
  `GET /api/backup` / `POST /api/restore` and file download/upload in «Профили».
- **Safe self-OTA over HID (done on `main`)**: `J75O` v1 package (`raw_len` + CRC32 + raw
  code, max 56,320 B) built by `mkimage.py`; staged upload `0x65/0x66/0x67` into free flash
  regions A `0x08034000..0x0803FDFF` / B `0x0802B100..0x0802BFFF` / C
  `0x08033100..0x08033FFF` (last two pages of the 256 KiB window excluded), read-back CRC32
  check, trial-flag + RAM-resident `.ramfunc` apply with per-page byte verify and reset,
  fallback to native Upgrader; `tools/ota_cli.py`, cfgd `POST /api/ota` + «Профили» UI.
- **Boot recovery key combination (done on `main`)**: Esc (scan 50) + Backspace (scan 44)
  held at power-on during baseline calibration (each ≥300 raw counts below 80-key mean for
  16 scans) → trial flag + reset to native Upgrader; checked in `main()` before USB confirm.
- **Tunable USBHS polling rate (done on `main`)**: modes 0..5 = 8/4/2 kHz, 1 kHz, 500/250 Hz
  for EP3/EP4 bInterval (HS exponent 1..6; FS 1/1/1/1/2/4 ms), stored in active profile v8
  `usb_poll_mode` byte (former `light_pad`, old blobs default 8 kHz), commands
  `0x68 GET_USB_POLL` / `0x69 SET_USB_POLL` / `0x6A INJECT_GAMEPAD`, cfgd
  `GET/POST /api/usb_poll` + «Обзор» card; latency verified with `tools/hid_latency.py`
  (8 kHz ~0.31–0.37 ms avg vs 250 Hz ~2.88–3.99 ms; scan rate ~550–580 Hz, errors=0).
- **Signed release artifacts & notes (done on `main`)**: `tools/release.py`
  (`keygen`/`build`/`verify`), Ed25519 public key `docs/release-signing-key.pub`, private key
  outside repo, packages firmware `.bin/.ota`, cfgd Windows zip/Linux tar.gz, tools zip,
  `RELEASE_NOTES.md` from CHANGELOG, manifest + signed `SHA256SUMS`; `docs/RELEASE.md` with
  process and HIL checklist; local signed/verified bundle `work/release/jet75-v0.3.0`;
  `hil_smoke.py` 14 checks covering GET_INFO/PING/READ_FLASH/scan/LED/lighting/keymap/
  profiles/macros/axes/OTA/USB polling; CI uploads `jet75_fw.ota`.

### Repository housekeeping
- Keep `firmware/src/api/*` free of feature logic; new features are modules with init + tick
  and documented in `docs/FIRMWARE_API.md`.
- Every protocol/API addition updates `docs/PROTOCOL.md`, cfgd panel/API and `CHANGELOG.md`.
- CI must keep firmware + cfgd (Linux and Windows) green; releases get a Git tag `vX.Y.Z`
  and a GitHub Release summary derived from `CHANGELOG.md`.
