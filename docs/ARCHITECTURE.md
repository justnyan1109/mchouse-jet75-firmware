# Architecture and boot/safety model

## Layers

```
                 +------------------------------------------------------------+
  host PC  <---->| USB IAD composite (api_usb / usb_desc / hid / cdc)        |
                 |   if0 kbd (EP3)  if1 cfg HID (EP1/EP2)  if2 ext (EP4)     |
                 |   if3+4 CDC ACM COM (EP5 notify, EP6 IN, EP7 OUT)        |
                 +-----------------------------+------------------------------+
                                               |
             +---------------------------------v-------------------------------+
             | proto.c  (64-byte vendor protocol, 0x01..0xFE)                  |
             +----+-----------------+------------------+---------------------+
                  |                 |                  |           cfgd (C):
                  v                 v                  v           HTTP JSON API
        +---------+------+  +-------+--------+  +------+-------+   + web panel
        | keys.c         |  | lighting.c     |  | settings.c   |   | (WebView2 /
        | depth/trigger  |  | effects/live   |  | blob v8 flash|   |  browser)
        | layers/actions |  | indicators     |  | profiles     |
        | RT/adv keys    |  +-------+--------+  +------+-------+   + Lua 5.4
        | HID injection  |          |                  |             scripts
        +---+--------+---+          v                  v
            |        |        +-----+------+     +-----+--------+
            v        v        | leds.c     |     | api_flash    |
        +---+--+ +---+----+   | I2C2 x2    |     +--------------+
        |sensor| | keys   |   | LED ctrl   |
        | matrix| | report |   +-----+------+
        +---+---+ +--------+         v
            v                 +------+------+
        +---+------+           | api_i2c     |
        | api_adc  |           +-------------+
        | ADC1+2   |
        | DMA1 Ch1 |
        | SWSTART  |
        +----------+
```

All chip/peripheral register access is concentrated in `src/api/` (see
[FIRMWARE_API.md](FIRMWARE_API.md)). `main.c` only wires init and the super-loop.

## Super-loop order

1. `api_system_watchdog_feed()`
2. `sensor_task()` — one ADC bank step / collect DMA results and filter
3. `keys_poll()` — compute depths, triggers, combo/chord pending state and actions, one-shot
   mods/layers, DKS stages, Auto-Shift, Tap-Dance and other advanced keys, tick/merge the macro
   player, idle rest-baseline auto-trim, send HID reports on change
4. `profiles_tick()` — apply a pending key-requested profile switch once all keys are released
5. `leds_service()` — advance the non-blocking LED frame transaction state machine (each
   2/19-byte I2C2 transaction is shifted out by the I2C2 EV/ER interrupts while Hall banks
   keep scanning)
6. `lighting_tick(now)` — render effect frame if due (9 effects including typing trail 6,
   aurora 7, ripple 8; optional 320 ms profile-switch flash from `settings_light_flags` bit2;
   stop rendering and push one all-black frame while the host USB bus is suspended; redraw in
   full after resume), deferred settings save
7. Trial-boot confirmation / USB enumeration deadline check
8. `proto_poll()` if `hid_rx_flag` is set (vendor protocol command handler)
9. `cdc_tick(now)` — parse/drain CDC ACM frames, flush the bulk TX ring, push optional depth
   telemetry, apply host RGB frames to `lighting_live_set()` (RAM live colours)

Everything is non-blocking; long transfers are chunked (`leds_service`, lighting deferred
save) to keep Hall scan latency low.

## Boot / safety / rollback flow

1. **Trial flag**: before touching peripherals, `main()` writes `flash[0x08020100] bit0 = 1`
   via `bootflag_write_bit0(1)` (uses `api_flash` page RMW). If this fails it resets.
2. **Peripherals**: `api_system_init()` (clock + cycle counter), watchdog init (IWDG ~2 s),
   `api_time_init()` (TIM2 1 ms), `settings_init()`, `sensor_init()`, `keys_init()`,
   `leds_init()`, `lighting_init()`, `api_usb_init()`.
3. **Confirmation**: every loop feeds IWDG; once `api_usb_enumerated()` has been true for
   `BOARD_CONFIRM_ENUM_MS` (~1 s), the trial bit is cleared (`bootflag_write_bit0(0)`) and
   `confirmed = 1`.
4. **Deadline**: if USB never enumerates within `BOARD_CONFIRM_DEADLINE_MS` (~3 s), the MCU
   resets itself while the trial bit is still 1.
5. **Any crash**: `HardFault_Handler`/`NMI_Handler` set the trial bit (if needed) and reset via
   `api_system_reset()`; unrecoverable hangs hit IWDG and reset with the trial bit still 1.
6. **Native bootloader behaviour** (stock, untouched at `0x0–0x4FFF`): on reset with trial
   bit 1 it starts the Upgrader (`0x41E4:0x211B`, 512-byte reports), where stock V1.16 or the
   custom image can be flashed with `tools/glw_flash.py`. With bit 0 it jumps to `0x08005000`
   (our app).
7. **On-demand**: vendor command `0xFE ENTER_BOOT` responds, writes trial bit 1, delays ~5 ms
   and resets to Upgrader. Command `0xFD REBOOT` resets without forcing Upgrader. Hardware
   recovery: holding Esc (scan 50) + Backspace (scan 44) at power-on, both ≥300 filtered ADC
   counts below the 80-key raw mean for 16 consecutive calibration scans, makes `main()` call
   `enter_upgrader()` (trial bit + reset → native Upgrader); ignored after calibration.
8. **Self-OTA (`0x65..0x67`, `J75O` v1)**: `OTA_BEGIN`/`OTA_DATA` stage the raw linked code in
   free flash regions (`A 0x08034000..0x0803FDFF` 190 pages, `B 0x0802B100..0x0802BFFF`
   15 pages, `C 0x08033100..0x08033FFF` 15 pages; last two pages of the 256 KiB window are
   never written) with per-page verify. `OTA_FINISH` recomputes CRC32 from staging flash,
   sets trial bit 1, acknowledges and calls `ota_apply_ram()` — a `.ramfunc` routine placed
   in `.data` by `Link.ld`/copied to SRAM at startup, calling no flash functions: it erases,
   programs and byte-verifies every app page at `0x08005000`, rewrites the bootflag page
   preserving it but clearing bit0, locks FPEC and resets. Errors before apply leave the
   running firmware untouched; errors during apply keep trial bit 1 → native Upgrader.

The custom image is linked at `0x5000`; `mkimage.py` pads code/data to the fixed
`0x1B120` layout, copies the stock info page (`0x08020000`, 0x100 bytes) and sets the flag
chunk at offset `0x1B100` (`BOARD_BOOTFLAG_BYTE = 0x50`, bit0 = 0) so a freshly flashed
image boots into the app after the `succRom` handshake.

## Storage

- **App image**: `0x08005000..0x080200FF` (code+data up to `0x1B100` bytes; info page at
  `0x1B000` offset; flag chunk at `0x1B100` offset).
- **Settings blob (profile slot 0)**: `0x08028000`, length `0x1000` (16 pages), magic `J75S`,
  versioned (v8: thresholds, keymap, lighting, per-key RT, advanced keys incl. DKS
  thresholds/actions and Tap-Dance tap2/tap3 actions, 16 combo slots × 8 bytes, per-key
  depth-curve presets 2-bit packed; struct size 4092 bytes), CRC32, defaults written on
  first boot or invalid blob; older blobs (v2..v7) migrate automatically. Deferred lighting
  saves and explicit SAVE/RESET commands commit RAM → the active profile slot.
- **Profile slots**: 8 independent settings profiles. Slots 1..7 live at
  `0x0802C000 + (slot - 1) * 0x1000` (full v8 settings blobs; v7 slots migrate on switch);
  one metadata page at
  `0x0802B000` (`J75P` v1, CRC32) stores the active slot and 8 × 16-byte names. `profiles.c`
  handles info/switch/store/clear/rename; boot loads the active slot, keymap action `0x70`
  requests a deferred switch after keys are released, and switching reloads RAM settings,
  invalidates lighting (full frame re-send), resets key/macro state and persists the slot.
- **Full backup/restore**: cfgd builds/validates `.j75bak` (`J75B` v1, 37392 bytes = 16-byte
  header with payload CRC32 + 8 slot blobs + macros + metadata + axes page) and restores via
  restricted firmware command `0x64 WRITE_FLASH_PAGE` (chunked 256-byte pages, data-flash
  range only, per-page verify); see [PROTOCOL.md](PROTOCOL.md) and cfgd API.
- **Self-OTA staging**: free flash regions at `0x08034000..0x0803FDFF` (190 pages),
  `0x0802B100..0x0802BFFF` (15 pages after metadata), `0x08033100..0x08033FFF` (15 pages
  after axes); 220 pages = 56,320 bytes max `J75O` raw code. The last two pages
  `0x0803FE00..0x0803FFFF` are intentionally excluded (writing them breaks boot). Raw code
  is applied to `0x08005000` by `ota_apply_ram()` in `.ramfunc` (`.data` VMA in SRAM, LMA
  flash, copied by startup), with trial-flag fallback to the native Upgrader.
- **Virtual axes blob**: `0x08033000`, 1 page (`0x100` bytes, 52 used), magic `J75A` version 1,
  CRC32; 4 × 10-byte axis configs (source scan key, target mouse/gamepad, deadzone/range,
  curve, invert, max output) shared across profiles; `axes.c` ticks at ~125 Hz, feeds mouse
  report id 5 accumulators via `keys_mouse_add_delta()` and sends gamepad report id 6 on EP4.
- **Macro blob**: `0x0802A000`, length `0x1000` (16 pages), magic `J75M` version 1, CRC32;
  8 slots × 276-byte `macro_def_t` (count, 16-byte name, 32 × 8-byte steps). Loaded at boot
  by `macros_init()`; RAM slots are written by chunked `0x57` commands and committed by `0x58`.
  Shared by all profile slots and separate from settings, so resetting keymap/settings or
  switching profiles does not erase macros.
- **Boot flag page**: `0x08020100`, 256 bytes RMW; only byte0 bit0 is used.
- **USB polling setting**: stored in the active profile v8 blob (`usb_poll_mode`, former
  `light_pad` byte; 0..5 = 8k/4k/2k/1k/500/250 Hz, struct size/version unchanged; old v8
  blobs read 0). `api_usb_set_poll_mode()` patches EP3/EP4 bInterval bytes in both
  configuration descriptors before `api_usb_init()`; `SET_USB_POLL` saves, clears trial flag
  and resets to re-enumerate; a profile switch with a different stored rate triggers the
  same safe reset from the super-loop. `INJECT_GAMEPAD` (0x6A) emits report id 6 on EP4 for
  host latency verification through the gamepad collection.

## Host side (`cfgd`)

- Local HTTP server (`127.0.0.1:8756` default; `--bind 0.0.0.0` for LAN/phone with token auth),
  JSON API + static web panel; on Windows a native Win32 window hosts WebView2 (no browser
  tab), on Linux the server runs standalone. cfgd continues to configure the keyboard over HID.
- Supplemental **CDC ACM virtual COM port** (feature module `cdc.c`, transport in `api_usb` +
  USB stack): framed binary requests/responses plus unsolicited depth telemetry (`0xB0`).
  `tools/cdc_cli.py` is the host client/demo (debug snapshots, 250 Hz+ depth stream, PC-driven
  RGB animations at bulk speed); other PC scripts can import its `CdcLink` class.
- Device profile JSON (`cfgd/profiles/jet75ii.json`) describes VID/PID, command map, UI pages
  and Chinese/Russian labels; `cfgd/src/proto.c` speaks the 64-byte vendor protocol via
  `hid_win.c` / `hid_linux.c`.
- The panel exposes keys/calibration/RT/advanced keys, keymap 4 layers, profile slots
  (switch/store/clear/rename, keymap action «Профиль»), combos/chords (clickable physical layout
  member picker + action/window editor), onboard macro slots (step editor + keymap binding),
  lighting per-key + effects (incl. typing trail) + Caps/Fn status checkboxes, Lua 5.4 scripts
  (25 fps live frames), HID injection, RAW console and (for a second supported device) the
  MCHOSE A7 Ultra mouse page. See `cfgd/README.md` and [PROTOCOL.md](PROTOCOL.md).

## Repository / module boundaries

- `firmware/boards/<board>/` — all board constants, linker script, LED map.
- `firmware/src/api/` — HAL modules; no feature logic.
- `firmware/src/*.c/.h` — independent feature modules with explicit `*_init/*_task/*_poll` APIs.
- `firmware/tools/mkimage.py` — OTA image builder (board.h driven).
- `tools/` — host flashing/probe/rollback Python tools.
- `cfgd/` — config server, panel, Lua engine, profile JSON; buildable independently.
- `.github/workflows/ci.yml` — firmware + cfgd Linux/Windows builds.
