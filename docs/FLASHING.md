# Flashing, configurator and rollback

## Prerequisites

- Python 3 with HID bindings: `pip install hid` (used by `tools/glw_flash.py`,
  `tools/custom_hid.py` and other probe tools).
- Firmware build: xPack `riscv-none-elf-gcc` 15.2.
  Put its `bin/` at `~/.local/tools/riscv-xpack/bin` or run
  `make -C firmware TOOLCHAIN=/path/to/xpack/bin`.
- cfgd build: `gcc` + `make` (Linux) or MinGW-w64 GCC (Windows).
- A USB **data** cable (not charge-only). The native bootloader/Upgrader lives on the
  keyboard and is never overwritten.

## Build firmware

```bash
# from repo root
make -C firmware -j4
# with the official stock image for the info page + rollback:
make -C firmware -j4 STOCK=/path/to/update_jet75II.bin
```

Put the official stock V1.16 update file at `firmware/stock/update_jet75II.bin` or pass
`STOCK=...` (the file is not redistributed). Expected SHA-256 of `update_jet75II.bin`:

```
5f2d85621ef24b38858bebf8797361309885c4b987aba4e84e0abd533bed7a4a
```

Output: `firmware/build/jet75_fw.bin` (110,880 bytes, `0x1B120`, flag chunk `0x50`) and,
alongside it, `firmware/build/jet75_fw.ota` (compact `J75O` v1 self-OTA package:
16-byte header with raw length/CRC32 + linked raw code, ≤ 56,320 bytes). Without a stock
image `mkimage.py` warns and leaves the info page zero; that image is only for compile/CI
checks.

## Build cfgd

Linux:

```bash
make -C cfgd -j4        # -> cfgd/cfgd
```

Windows (MinGW-w64, e.g. MSYS2 `C:\msys64\mingw64\bin\gcc.exe`):

```powershell
powershell -ExecutionPolicy Bypass -File cfgd\build_win.ps1
# optional: -Gcc C:\path\to\gcc.exe
```

Run `cfgd.exe` from `cfgd/` (it resolves `web/`, `profiles/`, `scripts/`, `token.txt` next to
the binary/exe directory; `--help` lists options). On Windows the panel opens in an embedded
WebView2 window; `cfgd/WebView2Loader.dll` must stay next to `cfgd.exe`. A token (32 hex) is
generated in `token.txt`; API requests need `X-CFGD-Token`, `Authorization: Bearer` or
`?token=`. For phone/LAN access run `cfgd.exe --bind 0.0.0.0` and open
`http://<PC-IP>:8756/?token=<token>` (never expose without the token).

## Flash custom firmware

1. Check the device / bootloader state:

   ```bash
   python tools/glw_flash.py status
   ```

2. Flash the image (normal app or Upgrader; the tool enters the Upgrader through the
   bootloader protocol and verifies writes):

   ```bash
   python tools/glw_flash.py flash --image firmware/build/jet75_fw.bin --allow-any-image --no-backup --yes
   ```

   On success the keyboard re-enumerates as `0x41E4:0x211C` (`Jet75-Custom`), and the
   trial-boot flag is cleared after USB configuration + ~1 s.

3. Optional: low-level probe/config helper:

   ```bash
   python tools/custom_hid.py info
   python tools/custom_hid.py ping 00112233
   python tools/custom_hid.py depth
   ```

## Self-OTA from custom firmware (`J75O` `.ota`)

When the custom firmware is already running, it can update itself over HID without entering
the native Upgrader first:

```bash
python tools/ota_cli.py firmware/build/jet75_fw.ota --verify
```

In cfgd, open «Профили» → card «Прошивка (OTA)» → «Обновить прошивку из файла (.j75ota)…»
(API: `POST /api/ota {"data":"<hex .j75ota>"}`). `tools/ota_cli.py --check` validates a package
offline.

Safety model:

- The `J75O` v1 header carries `raw_len` and `raw_crc32`; cfgd/`ota_cli.py` validate it before
  sending. Firmware stages chunks via `0x65/0x66/0x67` into free flash regions
  (`0x08034000..0x0803FDFF`, `0x0802B100..0x0802BFFF`, `0x08033100..0x08033FFF`; the last
  two pages of the 256 KiB window are never written) and verifies each staged page.
- `OTA_FINISH` recomputes CRC32 from staging flash. Any error before apply (status 3/4/5)
  leaves the running firmware untouched.
- On success the trial flag is set, the device acknowledges, disables interrupts and runs
  `ota_apply_ram()` from SRAM (`.ramfunc`): it erases/programs every app page at
  `0x08005000`, compares every byte to staged data, clears the trial flag, locks FPEC and resets.
- If apply fails, the trial flag stays set, so reset lands in the native Upgrader
  `0x41E4:0x211B`. Recover with the full image or stock V1.16 via `tools/glw_flash.py`
  (see below); the native bootloader is never touched.

Verified on device: self-OTA of the full build reboots into custom firmware `bf=0`, and
`--verify` reads back all 49,520 bytes identical to the package; wrong CRC returns status 5
with old firmware still responding; zero size / idle `OTA_DATA` / incomplete finish return 4.

## USB polling rate and latency verification

Keyboard EP3 and extended HID EP4 `bInterval` are selectable in cfgd «Обзор» → «USB polling
(HID)» or via `GET/POST /api/usb_poll` (protocol `0x68`/`0x69`):

| mode | nominal HS rate | HS bInterval | FS bInterval |
|---|---|---|---|
| 0 | 8000 Hz | 1 (125 µs) | 1 (1 ms) |
| 1 | 4000 Hz | 2 (250 µs) | 1 (1 ms) |
| 2 | 2000 Hz | 3 (500 µs) | 1 (1 ms) |
| 3 | 1000 Hz | 4 (1 ms) | 1 (1 ms) |
| 4 | 500 Hz | 5 (2 ms) | 2 (2 ms) |
| 5 | 250 Hz | 6 (4 ms) | 4 (4 ms) |

The mode is stored in the active profile settings blob (byte `usb_poll_mode` in the former
`light_pad` slot; old blobs read as 0 = 8 kHz). Changing it saves settings, replies, clears
the trial flag and resets so the host re-enumerates with the new descriptors; profile
switches to a different stored rate self-reset the same way. `0x6A INJECT_GAMEPAD` feeds the
non-exclusive gamepad HID collection (report id 6 on EP4, same bInterval as EP3) so latency
can be measured on Windows:

```bash
python tools/custom_hid.py ...     # or change mode in cfgd «USB polling (HID)»
python tools/hid_latency.py --samples 25
```

Measured on device (25 samples, vendor command EP1 1 ms delivery included; see
`docs/RELEASE.md`): 8 kHz press avg ~0.31–0.37 ms (p95 0.51–0.68), 1 kHz ~1.01 ms,
500 Hz ~1.06 ms press / ~1.93 ms release, 250 Hz ~2.88 ms press / ~3.99 ms release.
Hall scan timing stays independent (`sensor_errors=0`): animated effects sustain ~2162–2170
full scans/s (~2299 with lighting off) after runtime LED I2C became interrupt-driven/non-blocking,
with `i2c_errors=0`.

## Rollback to stock V1.16

Always keep the official stock image. From custom firmware or Upgrader:

```bash
python tools/glw_flash.py flash --image firmware/stock/update_jet75II.bin --no-backup --yes
```

If the custom app is not responding, request the Upgrader explicitly first:

```bash
python tools/custom_hid.py enter-boot    # sends vendor command 0xFE; device resets to Upgrader
python tools/glw_flash.py flash --image firmware/stock/update_jet75II.bin --no-backup --yes
```

Boot recovery key combination: hold **Esc + Backspace** while powering the keyboard on
(keep both fully pressed for the first ~0.3 s). During the initial resting-baseline
calibration `keys_poll()` checks Esc (scan 50) and Backspace (scan 44) against the mean raw
value of all 80 keys for 16 consecutive scans; when both are ≥300 filtered ADC counts below
that mean, `main()` sets the trial flag and resets into the native Upgrader
(`0x41E4:0x211B`). This works without cfgd/tools and before USB enumeration; the combo is
ignored after calibration finishes (normal typing never triggers it).

Recovery guarantees:

- Native bootloader is at `0x0–0x4FFF` and is never erased/written by our images.
- Trial flag at `0x08020100` bit0 forces the native Upgrader on reset while set; firmware
  sets it before init and only clears it after USB has enumerated for ~1 s.
- IWDG (~2 s) and HardFault/NMI handlers reset back into the Upgrader if anything goes wrong
  before confirmation.
- If USB is not enumerated within ~3 s of boot, the MCU resets itself with the trial bit
  still set, landing in the Upgrader.
- `0xFE ENTER_BOOT` from our vendor protocol sets the flag and resets on demand.
- Flashing stock V1.16 never depends on our app working (works from the Upgrader directly).

## cfgd usage quick tour

Start `cfgd` (`cfgd.exe` or `./cfgd`). The panel tabs:

- **Обзор / Overview** — device state, `GET_INFO`, trial flag, PING, flash/RAM read,
  reboot/enter-UPGRADER buttons, and the «USB polling (HID)» card (8k/4k/2k/1k/500/250 Hz
  for EP3/EP4 with save + re-enumeration);
- **Клавиши / Keys** — live depth/value readout, per-key act/rel/range, per-key depth-curve
  preset (linear/soft/hard/S-curve) with graph preview, per-key Rapid Trigger mode and
  parameters, dead zones, guided full-travel calibration, sensor precision mode,
  advanced keys (Toggle, Mod-Tap, SOCD, RS rapid-strike pairs, LT lift-tap pairs, DKS depth
  stages, Auto-Shift, One-Shot modifiers/layers, Tap-Dance 1/2/3 taps + hold), recalibration/reset;
- **Оси / Axes** — 4 virtual analog axes shared across profiles: source physical key, target
  mouse X/Y/wheel or gamepad X/Y/Z/Rz (report id 6), deadzone and saturation range in mm,
  response curve, invert, max output, live depth→output preview, save to flash (`J75A` blob);
- **Раскладка / Keymap** — 4 layers, physical layout editor, action types (HID key/mod,
  consumer/system, Fn, onboard macro `0x60` with slot + hold/toggle/once mode, profile switch
  `0x70` slot 0..7), key capture; JSON export/import per layer;
- **Профили / Profiles** — 8 profile slots (slot 0 = legacy settings region, 1..7 extra flash):
  rename up to 16 UTF-8 bytes, «Сохранить текущие» snapshot, «Переключить» (reload settings,
  full LED frame, reset key state), «Очистить» non-active slot; «Скачать резервную копию
  (.j75bak)» / «Восстановить из файла…» full J75B v1 backup covering all 8 profiles, macros,
  metadata/names and virtual axes with CRC/version validation and verified page writes;
  card «Прошивка (OTA)» uploads `build/jet75_fw.ota` (`J75O` v1 raw code: staged upload,
  CRC32 validation, RAM apply with per-page verify, Upgrader fallback); macros shared across profiles;
- **Комбо / Combos** — 16 chord slots: clickable physical layout to pick 2–4 keys, window
  10–250 ms, keyboard/media/system action, preview, save to keyboard flash;
- **Макросы / Macros** — 8 onboard macro slots × 32 steps: step editor (key + modifiers,
  delay, media, system, mouse buttons/dx/dy/wheel), live recording of key presses/releases with
  modifiers and delays into the current slot, JSON export/import of slot steps (copy/paste,
  validated), save to keyboard flash, save + preview once, stop; macros keep working without cfgd;
- **Подсветка / Lighting** — 9 effects (incl. typing trail «Шлейф нажатий», «Аврора» and
  «Рябь»), brightness/speed/colours, per-key static colours, presets, Caps Lock / Fn status
  indicators and optional profile-switch flash checkboxes (flags 0..7 in `/api/lighting`),
  automatic backlight off while the host USB bus is suspended (PC sleep/hibernate) and full
  restore on resume, LIVE colour API;
- **Lua-скрипты** — edit/run scripts from `cfgd/scripts/*.lua`, parameters, fps/status;
  встроенные host-fed визуализаторы `audio_vu`, `cpu_load`, `temp_heat` (метрики через
  `POST /api/scripts/host`, например `tools/host_visualizer.py --sink cfgd`, либо прямые
  CDC-кадры `tools/host_visualizer.py --mode cpu|temp|audio`);
- **Мышь / Mouse** — MCHOSE A7 Ultra configuration (optional second device, HID vendor
  protocol; macros/autoclicker presets, buttons, DPI etc.);
- **RAW-консоль** — raw vendor protocol command console.

The keyboard also enumerates a separate CDC ACM virtual COM port (independent of HID) used by
`tools/cdc_cli.py` for debug snapshots, high-rate depth telemetry and PC-driven lighting frames;
see `docs/PROTOCOL.md` and `tools/README.md`.

Linux notes: HID access needs permissions for `/dev/hidraw*` (udev rule for VID `0x41E4`
or `plugdev`/`hidraw` group); on WSL use the Windows `cfgd.exe` for real USB access.
