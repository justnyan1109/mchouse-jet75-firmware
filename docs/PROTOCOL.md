# Vendor HID protocol (custom firmware)

Transport: vendor HID collection on interface 1 (`usage page 0xFF00`, usage 1), report ID 0,
64-byte reports. Host → device: EP1 OUT (response IN EP2). Every request/reply starts with a
command byte; replies use `cmd | 0x80`, `status` byte at offset 1 (`0` = OK). All multibyte
values are little-endian unless noted.

`cfgd` wraps these commands in JSON HTTP endpoints (`cfgd/src/main.c`) and a web panel;
`tools/custom_hid.py` is a direct low-level CLI. A separate **CDC ACM virtual COM port**
(interfaces 3+4) provides a bulk debug/telemetry/PC-offload channel with its own framed
protocol — see “CDC ACM host channel” below; it does not use HID report transfers.

## Commands

| Cmd | Name | Request | Reply payload |
|---|---|---|---|
| `0x01` | GET_INFO | — | ASCII `jet75-fw <ver> <date> <time> bf=<0/1>` |
| `0x02` | PING | bytes 2..57 | echo bytes 2..57 |
| `0x10` | READ_FLASH | addr u32, len u8 (≤48) | flash/RAM bytes; status 2 if out of range |
| `0x20` | GET_SENSOR | first u8, count u8 | count × u16 filtered Hall values |
| `0x21` | GET_RAW | first u8, count u8 | count × u16 latest raw ADC values |
| `0x22` | GET_SENSOR_DBG | — | 12 × u32 sensor/ADC/DMA register snapshot |
| `0x23` | GET_KEYDEPTH | first u8, count u8 | count × u16 depth (0..1600) |
| `0x24` | GET_KEYBASE | first u8, count u8 | count × u16 boot baseline ADC values |
| `0x30` | GET_KEYCFG | first u8, count u8 | count × `{u16 act, u16 rel, u16 range}` |
| `0x31` | SET_KEYCFG | first, count, count × 6 B | RAM only; save with `0x35` |
| `0x32` | GET_KEYMAP | layer u8, first u8, count u8 | count × 3-byte actions `(type, a, b)` |
| `0x33` | SET_KEYMAP | layer, first, count, count × 3 B | RAM only; save with `0x35` |
| `0x35` | SAVE_SETTINGS | — | write RAM settings blob to flash |
| `0x36` | RESET_SETTINGS | — | stock defaults + save |
| `0x37` | RECALIBRATE | — | restart resting-baseline calibration |
| `0x38` | GET_KEYSTATE | — | flags: [2] calibrated, [3] settings loaded, [4..7] scan counter u32, [8] sensor mode |
| `0x39` | GET_SENSOR_MODE | — | [2] mode: 0 precise/raw, 1 balanced, 2 quiet |
| `0x3A` | SET_SENSOR_MODE | mode u8 | RAM only; save with `0x35` |
| `0x3B` | GET_LEDSTATS | — | [2..5] frames u32, [6..9] I2C errors u32 |
| `0x40` | GET_LIGHTING | — | [2] effect (0..8), [3] brightness, [4] speed, [5..7] c1 RGB, [8..10] c2 RGB, [11] effects count (9), [12] flags (bit0 Caps, bit1 Fn, bit2 profile flash) |
| `0x41` | SET_LIGHTING | effect, brightness, speed, c1[3], c2[3] | RAM; deferred save by lighting_tick |
| `0x49` | SET_LIGHT_FLAGS | flags u8 (bit0 Caps Lock indicator, bit1 Fn shortcut overlay, bit2 profile-switch flash) | RAM; deferred save by lighting_tick; status 4 if bits outside 0x07 |
| `0x42` | GET_LIGHT_PERKEY | first u8, count u8 (≤20) | count × RGB (matrix indices) |
| `0x43` | SET_LIGHT_PERKEY | first, count, pad, count × RGB | deferred save |
| `0x44` | GET_TRIGGER | first u8, count u8 (≤12) | count × `{mode, rt_down, rt_up, dz_top, dz_bottom}` |
| `0x45` | SET_TRIGGER | first, count, pad, count × 5 B | per-key RT/dead-zone; RAM only; save `0x35` |
| `0x46` | FULLCAL_START | — | start guided full-travel calibration (typing suppressed) |
| `0x47` | FULLCAL_FINISH | — | apply ranges + save; [2] calibrated count |
| `0x48` | GET_FULLCAL | — | [2] active, [3] done count, [4..13] 10-byte done mask |
| `0x4A` | GET_ADV2 | first u8, count u8 (≤3) | count × 16 B `{dks_thr[4], dks_key[4][mods,usage], tap2[mods,usage], tap3[mods,usage]}` |
| `0x4B` | SET_ADV2 | first, count (≤3), pad, count × 16 B | extended advanced keys (DKS/Tap-Dance); RAM only; save `0x35` |
| `0x4C` | GET_COMBO | — | removed feature; returns status 4 |
| `0x4D` | SET_COMBO | — | removed feature; returns status 4 |
| `0x4E` | GET_KEY_CURVE | first u8, count u8 (≤20) | count × depth-curve preset id (0 linear, 1 soft, 2 hard, 3 S-curve) |
| `0x4F` | SET_KEY_CURVE | first, count (≤20), pad, count × preset id | per-key depth curve; RAM only; save `0x35`; status 4 if preset > 3 |
| `0x50` | LIVE_SET | first, count (≤20), count × RGB | host live colours (matrix idx), 1 s timeout |
| `0x51` | GET_AXES | — | 4 × 10-byte virtual-axis configs at `resp[2..41]` |
| `0x52` | SET_AXIS | index u8 (0..3), 10-byte config | — (RAM only; save `0x53`; status 4 invalid config/index) |
| `0x53` | SAVE_AXES | — | write `J75A` v1 axes blob at `0x08033000`; status 3 flash error |
| `0x54` | GET_ADV | first u8, count u8 (≤8) | count × `{type, partner, mode, hold[3], time10ms}` |
| `0x55` | SET_ADV | first, count, pad, count × 7 B | advanced keys (type 0..9); RAM only; save `0x35` |
| `0x56` | MACRO_GET_CHUNK | slot u8, off u16, len u8 (1..60) | len raw `macro_def_t` bytes from offset `off` |
| `0x57` | MACRO_SET_CHUNK | slot u8, off u16, len u8 (1..59), len data bytes | write chunk into RAM macro slot; save with `0x58` |
| `0x58` | MACRO_SAVE | — | validate all slots, write macro blob to flash, verify CRC |
| `0x59` | MACRO_PLAY_ONCE | slot u8 | preview a non-empty slot once (stops at end) |
| `0x5A` | MACRO_STOP | — | stop all macro playback and clear outputs |
| `0x5B` | MACRO_CAPS | — | [2] slots (8), [3] max steps (32), [4..5] `def_size` u16 (276), [6] name bytes (16) |
| `0x5C` | GET_PROFILE | slot u8 (0..7) | [2] active slot, [3] valid (0/1), [4..19] name (16 B, zero-padded UTF-8) |
| `0x5D` | PROFILE_SWITCH | slot u8 | [2] new active slot; status 4 bad slot, 5 slot empty/invalid blob, 6 flash/meta error |
| `0x5E` | PROFILE_STORE | slot u8 | snapshot current RAM settings into slot; [2] slot; status 6 flash error |
| `0x5F` | PROFILE_RENAME | slot u8, name 16 B | [2] slot; status 6 flash/meta error |
| `0x60` | INJECT_KBD | mods u8, 16-byte usage bitmap | merge host-injected keys into keyboard report |
| `0x61` | INJECT_CONSUMER | consumer u16, system u16 | injected consumer/system usages |
| `0x62` | INJECT_MOUSE | buttons u8, dx i8, dy i8, wheel i8 | injected relative mouse report |
| `0x63` | PROFILE_CLEAR | slot u8 (non-active) | invalidate slot blob (erase first page); [2] slot; status 4 bad/active slot, 6 flash error |
| `0x64` | WRITE_FLASH_PAGE | addr u32, offset u16, len u8 (≤56), data | chunked 256-byte data-flash page write; offset 0 starts, sequential chunks fill page, last chunk erases+writes+verifies; only `0x08028000..0x080330FF`; status 3 flash/verify error, 4 bad addr/offset/len/order |
| `0x65` | OTA_BEGIN | size u32, crc32 u32 | starts staged raw-code upload; reply `[2..5]` max stage size (`56320`), `[6]` max chunk (`56`); status 4 bad/zero size |
| `0x66` | OTA_DATA | offset u32, len u8 (1..56), data | sequential chunk at `offset == received`; buffers 256-byte pages and erases/programs/verifies staging flash; reply `[2..5]` current received offset; status 3 flash/verify error, 4 bad args/order/no session |
| `0x67` | OTA_FINISH | — | pads last page, recomputes staging CRC32 from flash (status 5 on mismatch, old firmware untouched), sets trial flag, replies `[2..5]` page count, then RAM-resident apply rewrites/verifies app pages, clears trial flag and resets; status 3/4/5 on pre-apply failure; apply failure stays in native Upgrader |
| `0x68` | GET_USB_POLL | — | `[2]` mode 0..5 (8k/4k/2k/1k/500/250 Hz), `[3]` HS bInterval, `[4]` FS bInterval, `[5..6]` nominal HS Hz u16 |
| `0x69` | SET_USB_POLL | mode u8 (0..5) | save active profile settings with new polling mode, reply `[2]=mode`; if descriptor mode differs clears trial flag then resets so USB re-enumerates with new EP3/EP4 bInterval; status 4 bad mode, 3 save/flag error |
| `0x6A` | INJECT_GAMEPAD | X i8, Y i8, Z i8, Rz i8 | send HID gamepad report id 6 on EP4 (same bInterval as keyboard EP3); used by `tools/hid_latency.py` via the non-exclusive gamepad collection; status 3 EP busy |
| `0xFD` | REBOOT | — | reset without setting trial flag |
| `0xFE` | ENTER_BOOT | — | set trial flag + reset → native Upgrader (`0x41E4:0x211B`) |

Keymap action types: `0x10` mod/usage (`a`=mods, `b`=HID usage; `a=0,b=0` empty),
`0x30` consumer usage (`a|b<<8`), `0x40` system usage (`a|b<<8`), `0xF0` Fn/special
(`a=0xFF,b=layer` selects layer while held; other values are one-shot specials:
`0x2F` next effect, `0x2E` previous effect, `0x2C` lighting off, `0x32/0x33` brightness ±10,
`0x35` brightness 0↔last, `0x36/0x37` speed ±10, `0x3E/0x3C/0x3D` legacy preset ±,
`0x40/0x41` primary colour −/+, `0x42/0x43` secondary colour −/+, `0x04/0x05` Windows/macOS
base mode, `0x51` Win+Space, `0x53/0x54` Win+Shift+3/4, `0x57` Shift+F12, `0x58` Win+Q),
`0x60` onboard macro (`a`=slot 0..7, `b`=mode: 0 hold-loop while key is down, 1 toggle on
press, 2 play once), `0x70` profile switch (`a`=slot 0..7, `b` unused; switch is deferred until
all keys are released), `0x80` virtual axis (`a`=axis slot 0..3; keys mapped to this action on
the active layer feed the sum of their Hall depths to that axis), `0x00:0:0` empty.
Default Fn layers 1/3: Fn+↑/↓ brightness ±, Fn+←/→ speed ∓/±, Fn+PgUp/PgDn effect next/prev,
Fn+`-`/`=` primary colour −/+, Fn+`,`/`.` secondary colour −/+, Fn+O/P Windows/macOS, F-row
media keys. See `firmware/src/keys.c` for the exact dispatcher.

## Onboard macros (`0x56`..`0x5B`)

Persistent macro table: 8 slots, 32 steps per slot, 16-byte name. Each slot is a packed
276-byte `macro_def_t`:

```
offset  size  field
0       1     count (0..32)
1       3     pad (0)
4       16    name (NUL-padded UTF-8/ASCII)
20      256   32 steps x 8 bytes
```

Step bytes are `{op u8, flags u8, a u8, b u8, x i8, y i8, wheel i8, aux i8}`:

| op | Meaning | Fields |
|---|---|---|
| 0 | END | stops playback (slots without a trailing step simply end at `count`) |
| 1 | KEY | `flags bit0` = 1 press / 0 release; `a` = HID usage 0..127 (0 = modifiers only); `b` = modifier mask (pressed on press, cleared on release — use the same mask on the release step) |
| 2 | DELAY | `ms = a \| b<<8` (0..65535), non-blocking per-slot wait |
| 3 | CONSUMER | `flags bit0` = press/release; `usage = a \| b<<8` (Consumer Page) |
| 4 | SYSTEM | `flags bit0` = press/release; `usage = a \| b<<8` (System Control Page) |
| 5 | MOUSE | `flags bit0`: set buttons (`a` = mask 1 left, 2 right, 4 middle, 8 back, 16 forward); `bit1`: relative move (`x`,`y`, int8); `bit2`: wheel (`wheel`, int8) |

`MACRO_GET_CHUNK`/`MACRO_SET_CHUNK` use a 4-byte header `[slot, off_lo, off_hi, len]`
followed by data (only for SET); the GET reply carries `len` data bytes at `resp[2..]`.
Slots are validated before `0x58` (count ≤ 32, known ops/flags/usage ranges); the blob is
stored at `0x0802A000` with magic `'J75M'`, version 1, CRC32. `cfgd` exposes the same slots
as JSON steps: `key{down,usage,mods}`, `delay{ms}`, `consumer/system{down,usage}`,
`mouse{buttons?,dx?,dy?,wheel?}`, `end`.

## Advanced keys 2.0 (`0x4A`/`0x4B`, settings blob v6)

`GET_ADV`/`SET_ADV` keep the 7-byte core record per scan key:
`{type, partner, mode, hold[3], time10ms}`. `type`: 0 none, 1 Toggle, 2 Mod-Tap, 3 SOCD,
4 DKS, 5 Auto-Shift, 6 One-Shot, 7 Tap-Dance, 8 RS (Rapid Strike), 9 LT (Lift-Tap). `hold[3]` is a 3-byte
keymap action (Mod-Tap and Tap-Dance hold), `time10ms` is the hold threshold / tap window in
10 ms units (1..255; cfgd exposes milliseconds).

`GET_ADV2`/`SET_ADV2` carry the 16-byte extension per key:
- offset 0..3: `dks_thr[4]` — DKS stage thresholds in 0.1 mm units (0..40, 0 = stage off);
- offset 4..11: `dks_key[4][2]` — `[mods, usage]` HID keyboard action per DKS stage;
- offset 12..13: `tap2[2]`, offset 14..15: `tap3[2]` — `[mods, usage]` for double/triple tap.

`GET_ADV2` request `first, count` (count ≤ 3) returns `count × 16` bytes at `resp[2..]`;
`SET_ADV2` request `first, count, pad, count × 16` bytes is RAM-only (save with `0x35`) and
rejects thresholds > 40 with status 4.

Behavior:
- `type 4` **DKS (Dynamic Keystroke)**: each enabled stage (threshold > 0, non-empty action)
  activates when live depth reaches `thr × 0.1 mm` and releases 0.04 mm below it; stage actions
  are keyboard HID actions and may stack. Evaluated directly from Hall depth, independent of the
  base act/rel trigger.
- `type 5` **Auto-Shift**: holding the key for at least `time` sends the key's resolved keymap
  action with LShift added (keyboard actions; other action types fall back to the unshifted
  action while held); a shorter tap emits the normal action after release. Output is delayed
  until the tap/hold decision.
- `type 6` **One-Shot**: a tap arms the keymap action's modifier mask (`0x10` with non-zero
  mods) or Fn layer (`0xF0,0xFF,layer`) for the next physical key; holding works normally; any
  other key press while the One-Shot key is held cancels the tap-arm. Armed modifiers apply only
  while the consuming key is held; an armed layer applies from the next key press until it is
  released (held Fn keeps priority).
- `type 7` **Tap-Dance**: 1 tap = resolved keymap action, 2 taps = `tap2`, 3 taps = `tap3`,
  hold ≥ `time` = `hold[3]`; `time` is also the inter-tap window, so single/double taps emit
  after the window expires, triple tap emits immediately on the third release.
- `type 8` **RS (Rapid Strike)**: analog pair with `partner` (both keys configured with
  type 8 and partner index; cfgd auto-pairs). While both paired keys are pressed, only the
  key with the larger live Hall depth is active; equal depths fall back to the later-pressed
  key (`key_seq`). Crossing depths switches the active key immediately. No extra fields beyond
  `partner`; `mode`/`hold`/`time` are unused.
- `type 9` **LT (Lift-Tap)**: partner pair (both keys configured with type 9 and partner index;
  cfgd auto-pairs). Paired keys output their normal keymap actions while held; releasing one
  key while the partner is still physically held re-triggers the partner — its output is
  suppressed for a 25 ms release gap, then normal held output resumes, producing a fresh press
  at the host. Releasing both keys together does not trigger. Uses only `partner`; plain keymap
  actions (keyboard/media/system) are expected.

The combo/chord engine, cfgd API and web page were removed. Protocol commands `0x4C/0x4D`
are reserved and return status 4; the legacy `combos` field remains inside the settings blob
as reserved/ignored bytes to keep v8/v9 blob layout and backup compatibility.

## Per-key depth curves (`0x4E`/`0x4F`, settings blob v8)

Each physical key (same scan index as its `act`/`rel`/`range`/RT settings) has a 2-bit curve
preset (`settings_key_curve`, 80 keys packed into 20 bytes in blob v8):

| id | name | mapping of clamped raw depth `d` (0..1600) → effective depth |
|---|---|---|
| 0 | linear | `d` |
| 1 | soft / ease-out | `1600 - (1600 - d)^2 / 1600` — faster rise, lighter press |
| 2 | hard / ease-in | `d^2 / 1600` — slower rise, need to press deeper |
| 3 | S-curve / smoothstep | `3x^2 - 2x^3`, `x = d / 1600` — soft start and end, fast middle |

The curve transforms the depth after filtering/normalization and before actuation/hysteresis,
Rapid Trigger, DKS stages, combo/advanced depth logic and the lighting depth/typing trail;
full-travel calibration (`range`) and raw ADC values (`GET_SENSOR`/`GET_RAW`/`GET_KEYBASE`)
stay unaffected. `GET_KEY_CURVE(first,count)` (count ≤ 20) returns the preset bytes at
`resp[2..]`; `SET_KEY_CURVE(first,count,pad,count bytes)` is RAM-only (save with `0x35`) and
returns status 4 for a preset > 3 or out-of-range chunk; invalid first/count also returns 4.
cfgd exposes `"curve"` per key in `GET/POST /api/keys/config` and draws a graph preview in the
key editor.

## Virtual analog axes (`0x51`..`0x53`, blob `J75A` v1)

Four virtual axes (shared across all profiles) map effective Hall depth (after the per-key
depth curve) to relative mouse movement or a HID gamepad axis. Since blob v9/default keymap
model, the depth comes from keys whose resolved action on the active layer is `[0x80, axis, 0]`
(sum of depths clamped to 1600); a legacy `source` 0..79 is still accepted as fallback when no
keymap action is mapped, and `0xFF` means keymap-driven only. Each axis config is 10 bytes
(GET at `resp[2+10*i]`, SET at `req[2..11]`) — wire layout:

```
offset 0  enabled    0/1
offset 1  source     legacy scan index 0..79, or 0xFF = from keymap action 0x80
offset 2  target     0 mouse X, 1 mouse Y, 2 mouse wheel, 3 gamepad X, 4 gamepad Y, 5 gamepad Z, 6 gamepad Rz
offset 3  curve      0 linear, 1 soft, 2 hard, 3 S-curve (same formulas as depth curves)
offset 4  invert     0/1
offset 5  max_output 1..127 (mouse units per 8 ms tick / gamepad deflection)
offset 6  deadzone   u16 LE depth units 0..1600 (400 = 1 mm)
offset 8  range      u16 LE saturation depth units 1..1600 (> deadzone when enabled)
```

`GET_AXES` returns all 4 configs starting at `resp[2]` (40 bytes). `SET_AXIS` request is `index`
at `req[1]` followed by the 10-byte config at `req[2..11]`; it is RAM-only (save with
`0x53`) and validates enabled/source/target/curve/invert/max/deadzone/range (and for enabled
axes requires range > deadzone; source may be 0..79 or 0xFF), returning status 4 on any violation.
`SAVE_AXES` writes the `J75A` v1 CRC32 blob (52 bytes used: 8 header + 4×10 config + 4 CRC) to
its own flash page at `0x08033000` (returns status 3 on flash error). Invalid/missing blob loads
defaults (all axes disabled, source 0xFF, deadzone 100, range 1200, curve 0, max 16).

Runtime (`axes.c`, ~125 Hz / 8 ms ticks): normalise `x = clamp((depth - deadzone) * 1600 /
(range - deadzone), 0..1600)`, apply the axis curve, then:
- mouse targets produce `level * max_output / 1600` units per tick with a fractional accumulator
  (`max_output` = units/8 ms; sign follows `invert`), added to the HID mouse report id 5 relative
  X/Y/Wheel accumulators (merged with host injection/macros);
- gamepad targets sum into report id 6 (`X/Y/Z/Rz`, signed -127..127) sent on interface 2 EP4
  when changed. Interface 2's HID report descriptor now includes a Game Pad application
  collection (report id 6) alongside NKRO/consumer/system/mouse; Windows enumerates it as an
  additional HID gamepad collection.
Axis updates pause while the USB bus is suspended. cfgd exposes `GET /api/axes` / `POST /api/axis`
and the «Оси» page (target, deadzone/range in mm, curve, invert, max output, live output preview,
save to flash); assign the axis to a key via keymap action «Виртуальная ось» (0x80).

The settings blob at `0x08028000` is version 9 (`0x1000` bytes = 16 pages, struct size 4092,
same layout/CRC as v8); v8/v7 and older blobs are migrated automatically at boot/slot switch,
preserving settings and upgrading only untouched stock Fn-layer entries to the new default
shortcuts. v7 stored `light_flags` (bit0 Caps Lock indicator, bit1 Fn shortcut overlay, bit2
profile flash) in the former `light_pad` byte; v8's `usb_poll_mode` byte is preserved. Fresh
defaults enable the Fn overlay flag (0x02). cfgd backup/restore accepts J75S v8 and v9 slots.
The macro blob at `0x0802A000` stays separate and unaffected.

## Lighting effects and status indicators

`GET_LIGHTING` / `SET_LIGHTING` manage effect, brightness (0..100), speed (0..100), colours c1/c2
and `effects_count = 9`:

| effect | meaning |
|---|---|
| 0 | static per-key colours (`settings_light_perkey`) |
| 1 | reactive: c1 → c2 by Hall depth |
| 2 | rainbow wave across physical X/Y, pressed keys flash toward white |
| 3 | breathing between c1 and c2 |
| 4 | horizontal gradient c1 → c2 |
| 5 | off (black) |
| 6 | typing trail: held keys glow c2/white by depth, released keys decay back to c1 (~0.6 s) |
| 7 | aurora: two interfering diagonal sine waves flowing between c1 and c2, pressed keys wash white |
| 8 | ripple: concentric waves radiating from the centre with white crests, pressed keys wash white |

Flags (`GET_LIGHTING[12]` / `SET_LIGHT_FLAGS` `0x49`, mask `0x07`):

- bit0 (`0x01`): any base-layer key mapped to HID Caps Lock (`{0x10,0,0x39}`) is lit white while
  the host keyboard LED output report has the Caps Lock LED bit set (`hid_kbd_leds & 0x02`).
- bit1 (`0x02`): Fn shortcut overlay. While the effective keymap layer differs from the base
  layer (held Fn or active one-shot layer), the normal effect/live frame is replaced: only keys
  with a non-transparent action on the current layer are lit (transparent keys and extra LEDs
  black). Fn key itself is white; primary-colour actions (0x40/0x41) use current c1; secondary
  colour actions (0x42/0x43) use current c2; brightness actions (0x32/0x33/0x35) use white at
  intensity 70..255 scaled by current brightness; speed actions (0x36/0x37) scaled by current
  speed; other actions (effects, OS mode, media/keys/axes) use soft neutral blue-white. Master
  brightness applies with a 40% floor while the overlay is shown.
- bit2 (`0x04`): optional profile-switch flash; `profiles_switch()` calls
  `lighting_profile_flash(slot)` after `lighting_invalidate()`, overriding the active effect
  for 320 ms with a slot-coloured pulse toward white (hue = slot × 32°, rising/falling with
  master brightness; skipped while host live colours override the effect or effect 5/brightness 0).
- Overlays/overrides are stored in `settings_light_flags` (deferred save; sanitized with `& 0x07`
  in settings load/save); the Fn overlay takes precedence over effects/live/profile flash while an
  Fn layer is active. `0x49` rejects bits outside `0x07` with status 4. cfgd exposes all three bits as
  checkboxes on the lighting page and `"flags"` in `GET/POST /api/lighting` (0..7).
- Independently of protocol commands, while the host USB bus is suspended (PC sleep,
  hibernate or shutdown with +5V standby) the firmware stops rendering and sends one
  all-black frame to both LED controllers, then re-sends the active effect/overlay on resume.
  The lighting therefore turns off automatically without any host software; protocol state
  (settings, flags, active profile) is preserved.

## Profiles (`0x5C`..`0x5F`, `0x63`)

8 independent settings profile slots are full v8 settings blobs. **Slot 0** is the legacy
settings region at `0x08028000`; **slots 1..7** are stored at
`0x0802C000 + (slot - 1) * 0x1000` (each `0x1000` bytes). A one-page metadata record at
`0x0802B000` (magic `'J75P'` v1, CRC32, 8 × 16-byte names + active slot) persists the active
slot. On boot the active slot is loaded; `SAVE_SETTINGS` (`0x35`), deferred lighting saves and
all settings edits write to the active slot. **Macros at `0x0802A000` are shared by all
profiles** and are not part of profile snapshots.

- `GET_PROFILE(slot)` → `[2]` active slot, `[3]` valid blob flag, `[4..19]` zero-padded name.
- `PROFILE_SWITCH(slot)` validates the target blob (magic/size/CRC), reloads RAM settings from
  it, invalidates lighting (forces full LED frame re-send), resets key/macro runtime state and
  persists the active slot in metadata. Status `5` means the target slot is empty/invalid; `4`
  bad slot; `6` flash or metadata write failure.
- `PROFILE_STORE(slot)` serializes the current RAM settings into any slot (does not change the
  active slot unless storing to it; current edits are included even if a deferred lighting save
  has not hit flash yet).
- `PROFILE_CLEAR(slot)` erases the first page of a non-active slot so it becomes empty.
- `PROFILE_RENAME(slot, name16)` writes the 16-byte zero-padded UTF-8 name into metadata.
- Keymap action `0x70` requests a switch on the key press edge; `profiles_tick()` applies it
  once all keys are released (ignored if the target slot is empty).

## CDC ACM host channel (virtual COM port)

Besides HID, the custom firmware exposes a **USB CDC ACM virtual COM port** on interfaces
3 (communication, EP5 IN interrupt notify 16 B) + 4 (data, EP6 IN bulk / EP7 OUT bulk; 512-byte
packets in High Speed, 64-byte in Full Speed), grouped by an IAD. The device is an IAD
composite (`0xEF/0x02/0x01`) with the same VID:PID (`0x41E4:0x211C`); Windows binds the inbox
`usbser` driver (COMx) and Linux `cdc_acm` (`/dev/ttyACM0`). `tools/cdc_cli.py` auto-detects
the port by VID/PID.

The link carries a compact binary frame protocol, independent of the HID config protocol:

```
A5 5A | type u8 | len u16 LE (0..240) | payload[len] | crc16 LE (CCITT-FALSE over type+len+payload)
```

Host requests use `type` with bit7 = 0; the device answers with `type | 0x80` whose first
payload byte is a status (`0` OK, `1` bad args, `2` unknown command) followed by data.
Unsolicited telemetry uses `0xB0` (never a valid response type).

| Request | Payload | Response | Notes |
|---|---|---|---|
| `0x01` PING | echo bytes (0..64) | `0x81` status + same bytes | round-trip/link test |
| `0x02` INFO | — | `0x82` status + ASCII | `jet75-cdc 1 keys=80 max_payload=240 build=...` |
| `0x03` STATUS | — | `0x83` status + 36-byte struct | debug flags/counters, see below |
| `0x10` DEPTH | `first u8, count u8` | `0x90` status + `count × u16` | filtered Hall depth 0..1600, scan index (1..80 keys) |
| `0x11` RAW | `first u8, count u8` | `0x91` status + `count × u16` | raw ADC values |
| `0x12` BASE | `first u8, count u8` | `0x92` status + `count × u16` | boot baseline ADC values |
| `0x13` STREAM_DEPTH | `hz u16 LE` (0 = off) | `0x93` status + `actual_hz u16 LE` | hz clamped 1..1000; interval = ceil(1000/hz) ms, `actual_hz = 1000/interval` |
| `0x14` HOST_FRAME | 240 bytes RGB (80 × 3) | none (silent) | RAM live colours (matrix indices 0..79), 1 s timeout like HID `LIVE_SET`; no flash write |

`STREAM_DEPTH` pushes unsolicited `0xB0` telemetry frames with a 168-byte payload:
`scans u32 LE, time_ms u32 LE, 80 × u16 depth LE`. Frames are dropped (not queued unbounded)
if the TX ring is transiently full; `tx_drops` in `STATUS` counts that. The stream stops
automatically on USB reset/disconnect.

`STATUS` 36-byte payload (little-endian):
`flags u32` (bit0 calibrated, bit1 settings_ok, bit2 streaming, bit3 host live colours active,
bit4 CDC USB ready), `sensor_errors u32`, `scans u32`, `uptime_ms u32`, `stream_hz u16`,
`reserved u16`, `frames_rx u32`, `tx_drops u32`, `crc_errors u32`, `host_frames u32`.

`HOST_FRAME` lets heavy effects/visualisers run on the PC at bulk speed (hundreds of fps) and
feed the keyboard live colours with a single 247-byte OUT transfer per frame, instead of four
64-byte HID chunks at ~25 fps. `STREAM_DEPTH` gives raw high-rate key telemetry for PC-side
graphs, calibration analysis or custom host logic. Host client library/CLI: `tools/cdc_cli.py`
(`info`, `status`, `ping`, `bench`, `depth`, `raw`, `base`, `stream`, `light`); import
`CdcLink` for custom scripts. Packaged host-fed visualizers live in `tools/host_visualizer.py`
(`--mode cpu|temp|audio`; audio defaults to `--source desktop` WASAPI loopback of the default
speaker, with `--source mic`/`--source wav`; CDC `HOST_FRAME` sink or `--sink cfgd` feeding
`POST /api/scripts/host` for the bundled Lua scripts `audio_vu` / `cpu_load` / `temp_heat`,
which read `ctx.host.audio/cpu/temp` 0..1).

## Full backup / restore (`J75B` v1, `0x64`)

`WRITE_FLASH_PAGE` (`0x64`) is a restricted chunked page writer used only for restoring a
validated backup: request `addr u32 LE, offset u16 LE, len u8, data[len]` (len ≤ 56, 8-byte
header fits one 64-byte report). Offset 0 begins a 256-byte page (buffer filled with 0xFF),
subsequent chunks must continue at the previous offset for the same page, and the final chunk
erases, programs and verifies the page. Pages outside data flash
`0x08028000..0x080330FF` (slot 0, profile slots 1..7, macro blob, profile metadata, axes page)
are rejected with status 4; flash/verify failures return status 3.

cfgd builds/validates a binary `.j75bak` backup (magic `J75B`, version 1, 37392 bytes = 16-byte
header + 0x9200-byte payload):

```
header  0x00  "J75B" u32 | version u16=1 | header_size u16=16 | payload_len u32=0x9200 | payload_crc32 u32
payload 0x10  slots[8] 8 x 0x1000 (slot 0 settings, slots 1..7)   -> 0x8010
        0x8010 macros blob 0x1000 (J75M v1)                      -> 0x9010
        0x9010 profile metadata 0x100 (J75P v1: active slot + names) -> 0x9110
        0x9110 virtual axes page 0x100 (J75A v1)                -> 0x9210
```

The payload CRC32 covers bytes `0x10..0x920F`. Validation before restore checks every slot
(valid `J75S` v8 blob or erased first page; erased slots are normalised to 0xFF), macros
(`J75M` v1 CRC or erased → all 0xFF), metadata (`J75P` v1 CRC, active slot 0..7 and that the
active slot is non-empty), axes (`J75A` v1 CRC + field ranges or erased), overall header/CRC and
file length. cfgd API: `GET /api/backup` returns JSON metadata plus `"data"` hex of the 37392-byte
file; `POST /api/restore` takes `{"data":"<hex>"}`, validates the whole image before writing,
writes slot pages, macros, axes then metadata last (each page verified by `0x64`) and reboots the
keyboard. The cfgd «Профили» page exposes download/upload of `.j75bak` files.

## Safe self-OTA over HID (`J75O` v1, `0x65`..`0x67`)

`firmware/tools/mkimage.py` also writes a compact self-OTA package next to the full Upgrader
image (`build/jet75_fw.ota`, magic `J75O` v1): 16-byte header
`"J75O" u32 | version u16=1 | header_size u16=16 | raw_len u32 | raw_crc32 u32` followed by
`raw_len` bytes of the linked raw code (`raw_len <= 56320`, otherwise only `.bin` is built).
CRC32 is the standard zlib CRC32 of the raw bytes.

`OTA_BEGIN` (`0x65`) records size/CRC and returns the device staging limit (`56320` bytes,
chunk `56`). `OTA_DATA` (`0x66`) accepts sequential chunks (`offset` must equal bytes received,
len 1..56, response `[2..5]` always carries the current received offset). Incoming bytes fill a
256-byte buffer; completed pages are written to free staging flash via `api_flash_write` and
read-back verified. Staging regions (see `board.h`) avoid all app/data/bootloader areas:

| Region | Address | Pages |
|---|---|---|
| A | `0x08034000..0x0803FDFF` | 190 |
| B | `0x0802B100..0x0802BFFF` (after profile metadata page) | 15 |
| C | `0x08033100..0x08033FFF` (after virtual axes page) | 15 |

The last two pages of the 256 KiB window (`0x0803FE00..0x0803FFFF`) are **never written**:
hardware testing showed writing them breaks bootloader boot after reset. Total staging capacity
is 220 pages = `56320` bytes.

`OTA_FINISH` (`0x67`) pads the last page with `0xFF`, writes/verifies it, re-reads the staged
bytes and computes CRC32 independently; mismatch returns status 5 (or 3 flash error / 4
incomplete session) and the running firmware keeps working, with no app flash touched. On
success it sets the trial flag bit0=1 (`bootflag_write_bit0(1)`), replies status 0 with
`[2..5]=page count`, waits 20 ms and disables interrupts before calling `ota_apply_ram()`.
That routine is linked in `.ramfunc` (copied to SRAM by startup) and calls no flash functions:
it unlocks FPEC, erases/programs each destination page at `0x08005000 + page*256` from the
staging mapping, compares every byte with the staged source, then rewrites the boot flag page
preserving all other bytes and clearing bit0, locks FPEC and issues a PFIC reset. Any failure
leaves the trial flag set so reset enters the native Upgrader (`0x41E4:0x211B`), from where
`tools/glw_flash.py` can flash the full `.bin` / stock V1.16.

Host tooling: `tools/ota_cli.py firmware/build/jet75_fw.ota [--verify]` validates the package,
uploads chunks with retries, waits for reboot into custom `bf=0` (detects Upgrader fallback) and
optionally reads app flash back via `READ_FLASH` for byte comparison; `--check` validates
offline. cfgd profile commands add `ota_begin: 101`, `ota_data: 102`, `ota_finish: 103`; cfgd API
`POST /api/ota {"data":"<hex .j75ota>"}` validates header/length/CRC32, streams chunks to the
device and returns `{ok:true,accepted:true,rebooting:true,bytes,crc32,chunks,pages}`; the
«Профили» page has an «Прошивка (OTA)» card to upload `.j75ota`. Verified on device: self-OTA
of a full build reboots into custom firmware `bf=0` and `--verify` reads back all 49520 bytes
identical; wrong CRC returns status 5 with old firmware still alive; bad size/idle session
return status 4; writing the last two flash pages was confirmed to break boot, hence excluded.

## USB polling modes (`0x68`/`0x69`/`0x6A`)

Keyboard EP3 (boot keyboard) and EP4 (extended HID reports) bInterval in both configuration
descriptors (`MyCfgDescr_HS`/`MyCfgDescr_FS`) are tunable via six modes; the config protocol
EP1/EP2 stays at 1 ms and CDC endpoints are unchanged:

| mode | nominal HS rate | HS bInterval | HS interval | FS bInterval |
|---|---|---|---|---|
| 0 | 8000 Hz | 1 | 125 µs | 1 (1 ms) |
| 1 | 4000 Hz | 2 | 250 µs | 1 (1 ms) |
| 2 | 2000 Hz | 3 | 500 µs | 1 (1 ms) |
| 3 | 1000 Hz | 4 | 1 ms | 1 (1 ms) |
| 4 | 500 Hz | 5 | 2 ms | 2 (2 ms) |
| 5 | 250 Hz | 6 | 4 ms | 4 (4 ms) |

The mode is stored in the active profile settings blob v8 in the former unused `light_pad`
byte (renamed `usb_poll_mode`, struct size stays 4092, version stays 8; existing v8 blobs
have `0` there → 8 kHz default, v7 migration sets 0). `usb_desc_init()` patches descriptor
offsets 33 (EP3 bInterval) and 90 (EP4 bInterval); `main()` calls
`api_usb_set_poll_mode(settings_usb_poll_rate)` before `api_usb_init()`. `GET_USB_POLL`
returns the active descriptor mode + intervals + nominal HS rate. `SET_USB_POLL` validates
mode, updates the setting, saves `settings_save()` (status 3 on flash error with rollback),
replies `[2]=mode`, then if the active descriptor differs clears trial flag bit0 and issues a
PFIC reset so the host re-enumerates with the new bInterval (safe even if called during the
first second after boot). Switching to a profile whose stored mode differs from the active
descriptor triggers the same trial-clear + reset from the super-loop. Changing mode does not
affect Hall scanning (interrupt-driven LED I2C keeps ~2162–2170 full scans/s during animated
effects, ~2299 with lighting off, sensor_errors=0, i2c_errors=0), keymap, macros or settings.

`INJECT_GAMEPAD` (`0x6A`) sends report id 6 with four signed 8-bit axes on EP4 with a short
EP-busy retry; Windows HID collections for keyboard/mouse are OS-exclusive, so the latency
verification tool reads the non-exclusive gamepad collection (usage 0x0001:0x0005) that shares
EP4/EP3 bInterval. Measured inject-to-report latency with `tools/hid_latency.py` (25 samples,
vendor command delivery on 1 ms EP1 included): mode 0 8 kHz press avg 0.31–0.37 ms (p95
0.51–0.68), mode 3 1 kHz avg 1.01 ms, mode 4 500 Hz avg 1.06 ms / release avg 1.93 ms,
mode 5 250 Hz avg 2.88 ms press / 3.99 ms release. cfgd exposes `GET /api/usb_poll` and
`POST /api/usb_poll {mode}` plus the «USB polling (HID)» overview card.

## Flash layout / image format

OTA image `jet75_fw.bin` is 0x1B120 bytes, built by `firmware/tools/mkimage.py` from a raw
linked binary: code+data from `0x08005000`, info page chunk at offset `0x1B000` (0x100 bytes
copied from stock V1.16), 32-byte boot-flag chunk at `0x1B100` with byte0 `0x50` (bit0=0).
`tools/glw_flash.py` speaks the stock GLW framing to the app/Upgrader (see its `--help`
docstring for the 512-byte Upgrader erase/write/verify/end/succ frames).

## cfgd JSON API (summary)

Full list with examples is in `cfgd/README.md` and the route table in
`cfgd/src/main.c`. Main groups:

- system: `GET /api/status`, `/api/info`, `/api/profile`; `POST /api/ping`, `/api/read`,
  `/api/raw`, `/api/reboot`, `/api/enter_boot`;
- keys: `GET/POST /api/keys/config`, `POST /api/keys/{mode,calibrate,reset,save}`,
  `GET/POST /api/keys/fullcal*`, `GET /api/keys/state`;
- keymap: `GET/POST /api/keymap`;
- macros: `GET /api/macros`, `POST /api/macro`, `POST /api/macro/play`, `POST /api/macro/stop`;
- backup/restore: `GET /api/backup` (J75B metadata + hex data), `POST /api/restore {data}` (validate + write + reboot);
- self-OTA: `POST /api/ota {data}` (J75O `.j75ota` hex, validate + staged upload + apply + reboot);
- USB polling: `GET /api/usb_poll` (mode/intervals/hz/modes), `POST /api/usb_poll {mode}` (save + re-enumerate);
- lighting: `GET/POST /api/lighting`, `GET/POST /api/lighting/perkey`;
- Lua scripts (v2): `GET /api/scripts`, `GET/POST /api/scripts/file`, `POST /api/scripts/params`,
  `/api/scripts/host`, `/api/scripts/run`, `/api/scripts/stop`, `GET /api/scripts/status` (includes
  `log` from `print()`); handlers `init/tick/frame/on_press/on_release`, zero live traffic without
  `frame`, changed-chunk live sends, device helpers `macro_play/macro_stop/switch_profile`;
- host injection: `POST /api/inject/{kbd,consumer,mouse}`;
- optional mouse (A7 Ultra): `/api/mouse*`.

All `/api/*` requests require the token from `token.txt` (`X-CFGD-Token`, Bearer, or
`?token=`).
