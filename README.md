# MCHOSE Jet75-II custom firmware

Clean-room custom firmware for the **MCHOSE Jet75-II** 75% Hall-effect keyboard
(WCH **CH32V307**, 80 magnetic switches, per-key RGB), with:

- our own vendor HID protocol and **cfgd** desktop configurator (C, Windows + Linux);
- 80-key dual-ADC/DMA Hall scan, per-key calibration with idle rest-baseline auto-trim,
  per-key depth-curve presets (linear / soft / hard / S-curve with cfgd graph preview),
  Rapid Trigger (normal + continuous),
  dead zones, advanced keys (Toggle, Mod-Tap, SOCD, RS Rapid Strike analog pairs, LT Lift-Tap
  pairs, DKS Dynamic Keystroke, Auto-Shift, One-Shot modifiers/layers, Tap-Dance);
- 4 layers, keymap, consumer/system keys, NKRO, host HID injection (keyboard/consumer/mouse),
  combos/chords (16 slots × 2–4 keys, 10–250 ms window, keyboard/media/system action);
- 8 profile slots for independent settings snapshots (thresholds, keymap, lighting, RT, advanced
  keys, combos), switchable from cfgd or a keymap action `0x70` (macros are shared);
- 4 virtual analog axes (shared): map a key's Hall depth to relative mouse X/Y/wheel or HID
  gamepad axes X/Y/Z/Rz (report id 6) with deadzone, saturation range, response curve, invert
  and max output, calibrated live from the cfgd «Оси» page (own `J75A` flash blob);
- onboard macros: 8 slots × 32 steps stored in keyboard flash (hold / toggle / once; key,
  delay, media, system and mouse steps), editable and live-recordable in cfgd, bindable from the
  keymap;
- supplemental **USB CDC ACM virtual COM port** (bulk, independent of HID) for debug snapshots,
  high-rate Hall-depth telemetry and PC-offloaded live RGB frames, with host CLI/library
  `tools/cdc_cli.py`;
- 9 lighting effects (including typing-trail decay, aurora waves and centre ripple), per-key
  static colours, Caps Lock / Fn status indicators, optional profile-switch flash, automatic
  backlight shutoff on PC sleep/hibernate (USB bus suspend) with full restore on resume, live
  colour stream, **Lua 5.4** lighting scripts and packaged
  host-fed visualizers (audio VU / CPU load / temperature via `tools/host_visualizer.py`,
  CDC `HOST_FRAME` or cfgd Lua `ctx.host`);
- full `.j75bak` backup/restore (J75B v1, CRC32/version validation) of all 8 profiles, macros,
  metadata/names and virtual axes from the cfgd «Профили» page or JSON API;
- safe self-OTA over HID (`J75O` v1 `.ota` from `mkimage.py`, staged in free flash with CRC32
  validation and RAM-resident verified apply, cfgd «Профили» upload or `tools/ota_cli.py`,
  fallback to the native Upgrader on failure);
- tunable USBHS HID polling rate (8 / 4 / 2 kHz, 1 kHz, 500 / 250 Hz for EP3/EP4, cfgd
  «USB polling (HID)» card / `GET/POST /api/usb_poll`) with host latency verification
  (`tools/hid_latency.py`) and boot recovery combo (hold Esc + Backspace at power-on);
- signed release bundles (`tools/release.py`: Ed25519-signed `SHA256SUMS`, manifest,
  release notes, cfgd/tools archives; public key `docs/release-signing-key.pub`, process in
  [docs/RELEASE.md](docs/RELEASE.md));
- fail-safe trial boot and guaranteed rollback to the stock V1.16 firmware via the native Upgrader.

Status: **v0.2.0** — current release. See [CHANGELOG.md](CHANGELOG.md) and
[docs/](docs/).

## Repository layout

```
firmware/          CH32V307 firmware (C, bare-metal, WCH EVT SDK subset)
  src/api/         hardware abstraction layer over chip + peripherals
  src/             feature/service modules (sensor, keys, settings, leds, lighting, hid, proto)
  boards/jet75ii/  board profile: pins, flash layout, key/LED maps, linker script
  tools/mkimage.py build the 0x1B120 OTA image from the linked raw binary
  sdk/SRC/         WCH CH32V30x StdPeriph/Core/Debug sources (needed for the build)
cfgd/              desktop HTTP config server + embedded web panel (C, Windows/Linux)
tools/             HID flasher, rollback, low-level probe tools (Python)
docs/              hardware, firmware API, architecture, flashing, protocol notes
```

## Hardware

| Item | Value |
|---|---|
| MCU | WCH CH32V307 (QingKe V4F RISC-V, RV32IMC, USBHS 480 Mbps, 256 KB flash, 64 KB SRAM) |
| Firmware RAM config | 32 KB SRAM (`boards/jet75ii/Link.ld`), app linked at `0x5000` |
| Keyboard | Jet75-II, 75%, 80 Hall-effect keys, 82 RGB LEDs on two I2C controllers |
| Key scan | 8 banks × 5 ranks × 2 ADCs (ADC1+ADC2 dual regular simultaneous, DMA1 Ch1, software SWSTART trigger) |
| USB (custom fw) | VID `0x41E4`, PID `0x211C`, IAD composite: HID keyboard (if 0), vendor config (if 1), extended HID (if 2), CDC ACM virtual COM port (if 3+4, EP6 bulk IN / EP7 bulk OUT) |
| Stock bootloader | `0x0–0x4FFF` — never touched; Upgrader PID `0x211B`, stock app PID `0x211A` |

More details: [docs/HARDWARE.md](docs/HARDWARE.md).

## Build

### Toolchain and Python deps

- Firmware: **xPack `riscv-none-elf-gcc` 15.2** (RISC-V embedded GCC), default path
  `~/.local/tools/riscv-xpack/bin`; override with `TOOLCHAIN=/path/to/bin`.
- cfgd: `gcc` + `make` on Linux; MinGW-w64 GCC on Windows (`build_win.ps1`).
- Flash/host tools: Python 3 with `hid` and `pyserial` (`pip install hid pyserial`).

### Firmware

```bash
make fw                         # or: make -C firmware -j4
make -C firmware STOCK=/path/to/update_jet75II.bin   # production build with stock info page
```

The stock V1.16 image is **not redistributed**. For a production image and rollback, put your
official copy at `firmware/stock/update_jet75II.bin` (gitignored) or pass `STOCK=...`.
Without it the build still succeeds with a warning, but the image info page is left zero —
use such an image for CI/compile checks only.

Expected V1.16 file: `update_jet75II.bin`, SHA-256
`5f2d85621ef24b38858bebf8797361309885c4b987aba4e84e0abd533bed7a4a`.
Output: `firmware/build/jet75_fw.bin` (0x1B120 bytes, includes flag chunk `0x50`) and
`firmware/build/jet75_fw.ota` (`J75O` v1 package for self-OTA from running custom firmware).

### cfgd (configurator)

```bash
make cfgd                       # Linux -> cfgd/cfgd
powershell -ExecutionPolicy Bypass -File cfgd\build_win.ps1   # Windows -> cfgd\cfgd.exe
```

Run `cfgd` (`--help` for options); the Windows build opens the panel in an embedded WebView2
window (no browser tab). API token is generated in `token.txt` next to the binary. The web
panel has tabs for keys/calibration, keymap, profiles, combos, macros, lighting, Lua scripts,
mouse settings and raw protocol console. See [cfgd/README.md](cfgd/README.md) and [docs/PROTOCOL.md](docs/PROTOCOL.md).

### CDC host channel (virtual COM port)

The same USB device also enumerates a standard CDC ACM COM port (Windows `COMx`, Linux
`/dev/ttyACM0`), independent of HID. It carries a framed binary protocol for debug snapshots,
high-rate depth streaming (1..1000 Hz) and PC-generated RGB frames (one 247-byte transfer per
frame; e.g. 120 fps animations applied to the keyboard live buffer). `tools/cdc_cli.py`
auto-detects the port by VID/PID:

```bash
python tools/cdc_cli.py info
python tools/cdc_cli.py status
python tools/cdc_cli.py ping hello --count 3
python tools/cdc_cli.py stream --hz 250 --seconds 2 --csv depth.csv
python tools/cdc_cli.py light --mode rainbow --fps 60 --seconds 5
```

`from cdc_cli import CdcLink` gives other PC-side scripts the same framed request/stream API.
Full frame format and commands: [docs/PROTOCOL.md](docs/PROTOCOL.md#cdc-acm-host-channel-virtual-com-port).

## Flash and rollback

```bash
python tools/glw_flash.py status
python tools/glw_flash.py flash --image firmware/build/jet75_fw.bin --no-backup --yes
```

Rollback to stock V1.16 (from custom firmware or Upgrader):

```bash
python tools/glw_flash.py flash --image firmware/stock/update_jet75II.bin --no-backup --yes
```

If the app is not responding, force the Upgrader first: `python tools/custom_hid.py enter-boot`
(or hold the recovery key/use the panel). Full instructions, safety model and recovery:
[docs/FLASHING.md](docs/FLASHING.md).

## Firmware API

The firmware is built as modules over a small hardware abstraction layer (`firmware/src/api/`):

| Module | Responsibility |
|---|---|
| `api_system` | core clock cache, reset, IWDG watchdog |
| `api_time` | 1 ms uptime tick (TIM2), blocking delays |
| `api_gpio` | analog/push-pull/AF-OD pin setup, masked port writes |
| `api_adc` | dual regular-simultaneous ADC one-shot scanner (DMA + software SWSTART trigger) |
| `api_i2c` | blocking I2C master write |
| `api_flash` | internal flash page erase/program/write |
| `api_usb` | USBHS composite device bring-up + enumeration state |
| `api_irq` | critical sections (`irq_save`/`irq_restore`) |

Feature modules (`sensor`, `keys`, `macros`, `settings`, `profiles`, `leds`, `lighting`, `hid`, `cdc`,
`proto`) use only this API + their peers. See [docs/FIRMWARE_API.md](docs/FIRMWARE_API.md) for the full API
reference and a template for adding a new feature module, and
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for data flow and the rollback/safety model.

## Safety / rollback model

- Custom firmware never touches the native bootloader (`0x0–0x4FFF`).
- On boot it sets trial flag `flash[0x08020100] bit0 = 1`; the native bootloader sends any
  reset while this bit is set to the Upgrader (`0x41E4:0x211B`).
- IWDG (~2 s) is enabled; the flag is cleared only after USB has been configured for ~1 s.
- If USB is not enumerated within ~3 s, the device resets back to the Upgrader.
- `0xFE ENTER_BOOT` sets the flag and resets on demand.
- Any failure before confirmation → IWDG/HardFault reset → Upgrader → stock V1.16 can be
  flashed back. See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## License

MIT — see [LICENSE](LICENSE). WCH CH32V30x SDK files retain their original WCH license
headers; Lua 5.4 is MIT (see `cfgd/third_party/lua`). The stock MCHOSE firmware image is not
included.
