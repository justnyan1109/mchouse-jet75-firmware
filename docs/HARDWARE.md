# Hardware and board profile

## MCU

| Parameter | Value |
|---|---|
| Part | **WCH CH32V307** (CH32V30x family) |
| Core | QingKe V4F, 32-bit RISC-V (RV32IMC + single-precision FPU; firmware built with `rv32imc_zicsr_zifencei`) |
| Clock | 96 MHz system clock in the current setup; up to 144 MHz device rating |
| Flash | 256 KB internal (`0x08000000`), 256-byte pages |
| SRAM | 64 KB total on the die; board linker uses the 32 KB SRAM configuration (`0x20000000`, `BOARD_RAM_SIZE = 0x8000`) |
| USB | USBHS High-Speed 480 Mbps device controller (+ USBFS) |
| Analog | 2 × 12-bit ADC, 16 channels each, dual regular simultaneous mode, DMA |
| Timers | TIM1..TIM4, general-purpose timers; TIM2 = 1 ms tick (ADC uses software SWSTART trigger) |
| Serial | I2C1/I2C2, SPI, USART, CAN, etc. (board uses I2C2 for LEDs) |

The WCH EVT startup/StdPeriph subset (`firmware/sdk/SRC`) is vendored for the build. The
QingKe V4 core stays in M-mode (`mstatus = 0x7888` in `startup_ch32v30x.S`); the stock WCH
template value `0x6088` drops to U-mode where machine CSR access traps (see
`firmware/src/api/api_irq.h`).

## Board profile: `jet75ii`

All board-specific constants live in [`firmware/boards/jet75ii/board.h`](../firmware/boards/jet75ii/board.h)
and [`Link.ld`](../firmware/boards/jet75ii/Link.ld). Add a new board by creating
`boards/<name>/{board.h,Link.ld,leds_map.inc}` and building with `make -C firmware BOARD=<name>`.

### Flash layout

| Region | Address | Notes |
|---|---|---|
| Native GLW bootloader | `0x08000000–0x08004FFF` | never written by custom firmware |
| Custom app | `0x08005000` | linked here; max code+data `0x1B100` bytes (before flag page) |
| Image info page | `0x08020000` (`0x100` bytes) | board identity/version page copied from stock image by `mkimage.py` |
| Boot flag page | `0x08020100` | byte0 bit0 = trial/force-Upgrader flag; stock bootloader checks it |
| OTA image flag chunk | offset `0x1B100` | 32-byte chunk in `jet75_fw.bin`, byte0 = `0x50` (bit0 = 0) |
| Settings blob (profile slot 0) | `0x08028000` (`0x1000` bytes = 16 pages) | magic `J75S`, v8 (v2..v7 auto-migrate), CRC32; thresholds, keymaps, lighting, RT, advanced keys (Toggle/Mod-Tap/SOCD/RS/LT/DKS/Auto-Shift/One-Shot/Tap-Dance), combos/chords, per-key depth curves (2-bit presets), 4092 B used |
| Macro blob | `0x0802A000` (`0x1000` bytes = 16 pages) | magic `J75M` v1, CRC32; 8 slots × 276-byte onboard macro definitions (shared by all profiles) |
| Profile metadata | `0x0802B000` (`0x100` bytes used, 1 page) | magic `J75P` v1, CRC32; active profile slot + 8 × 16-byte names |
| Profile slots 1..7 | `0x0802C000` + (slot−1)×`0x1000` (7 × `0x1000` bytes) | full v8 settings blobs (old v7 slots auto-migrate on switch); slot 0 is the legacy settings region above |
| Virtual axes blob | `0x08033000` (`0x100` bytes = 1 page) | magic `J75A` v1, CRC32; 52 B used (4 × 10-byte axis configs), shared across profiles |
| USB polling mode | byte `usb_poll_mode` in active settings blob v8 | former `light_pad`; 0=8 kHz HS (bInterval 1) … 5=250 Hz HS (bInterval 6); FS clamps to 1/2/4 ms; old blobs read 0 |
| OTA staging A | `0x08034000–0x0803FDFF` (190 pages) | self-OTA raw-code staging; last two pages of the 256 KiB window (`0x0803FE00–0x0803FFFF`) are never written (writing them breaks bootloader boot, verified) |
| OTA staging B | `0x0802B100–0x0802BFFF` (15 pages) | free pages after profile metadata page `0x0802B000` (0x100 used) |
| OTA staging C | `0x08033100–0x08033FFF` (15 pages) | free pages after virtual axes page `0x08033000` (0x100 used) |

Total Upgrader image length: `0x1B120` bytes (`110,880`); self-OTA package `J75O` v1 max
raw code: 220 staging pages = `56,320` bytes (`0xDC00`).

### Hall sensor matrix

- **80 keys** = 8 mux banks (PC0..PC2 select bank 0..7) × 5 ranks × 2 ADCs.
- ADC1 ranks 1..5: channels `14, 0, 4, 6, 3` (PC4, PA0, PA4, PA6, PA3).
- ADC2 ranks 1..5: channels `7, 1, 15, 2, 8` (PA7, PA1, PC5, PA2, PB0).
- ADC1 + ADC2 dual regular simultaneous scan, one conversion sequence per software
  `SWSTART` trigger (`EXTSEL=None`; no timer in the trigger path, so flash-save interrupt
  blackouts cannot inject an extra conversion or rotate the ADC/DMA stream). DMA1 Channel 1
  moves 5 packed u32 words (`ADC1 low16 | ADC2 high16`).
- Software-triggered scans deliver ranks in natural stock keymap order; `sensor_process()`
  permutes ADC2/high-half samples (`idx+2` for odd raw indices) back to the established scan
  layout (same scan indices as the old TIM4-triggered firmware and cfgd profiles). The key
  engine maps scan index to keymap index with `(k - 2) mod 80` for odd `k`.
- Canonical physical layout map: `cfgd/profiles/jet75ii.layout.json` holds all 80 keys
  `{label, i, x, y, w, h}` on a 16×6u grid (`i` = scan index). `python tools/layout_map.py`
  validates geometry (unique scan indices 0..79/labels, no overlaps), exact equality with
  cfgd profile `ui.layout`, and each label against the firmware default layer-0 HID action
  through `scan_to_key()` (even scan index = keymap index, odd = `(i - 2) mod 80`);
  `--apply-profile` regenerates the compact cfgd rows from a coordinate map.
- Guided physical layout regression check: `python tools/hil_layout_check.py` (reads the
  canonical layout; press prompted keys and verifies each physical key hits its expected
  scan index).
- The 4-sample moving average gives the filtered value used for depth:
  `depth = clamp((baseline - value) * 4096 / range, 0..1600)`.
- **USBHS HID polling**: keyboard EP3 and extended EP4 accept bInterval modes 0..5
  (125 µs/8 kHz, 250 µs/4 kHz, 500 µs/2 kHz, 1 ms/1 kHz, 2 ms/500 Hz, 4 ms/250 Hz in High
  Speed; Full Speed clamps sub-ms modes to 1 ms); config EP1/EP2 remain 1 ms. Descriptor
  bytes 33/90 in `MyCfgDescr_HS/FS` are patched by `usb_desc_set_poll_mode()` before
  `api_usb_init()`; latency verified with `tools/hid_latency.py`.
- Boot recovery combo (`BOARD_RECOVERY_*` in `board.h`): Esc (scan index 50) + Backspace
  (scan index 44) held at power-on, each ≥300 filtered ADC counts below the 80-key raw mean
  for 16 consecutive scans during initial calibration, resets into the native Upgrader
  (`0x41E4:0x211B`). Checked only while uncalibrated; normal resting values are within ~130
  counts of the mean, so no false triggers.

### LEDs

- Two I2C LED controllers on **I2C2** (PB10 = SCL, PB11 = SDA, fast mode with stock 16:9 duty
  cycle): 7-bit addresses `0x6C` and `0x63`.
- Board control outputs from the stock init table: **PA11/PA12 high** (required for the LED
  controllers to power up), PA13/PA14 low, PC0..PC3 low, PA0..7 analog inputs, PB0 AIN.
  `api_gpio` enables each port's APB2 clock before touching its registers — without that the
  writes are ignored and the LED controllers stay dark even though I2C ACKs.
- Runtime LED frame chunks are sent by an interrupt-driven I2C2 master transmitter (EV/ER
  IRQ priority 2, BTF events; boot-time controller config stays blocking); `leds_service()`
  only advances the transaction state machine, so Hall scans continue during animations
  (~2160–2170 full scans/s animated, ~2299 off, `i2c_errors=0`).
- 82 mapped LEDs (80 keys + 2 extras), on-mask and frame layout ported from stock init
  sequence; generated map lives in `boards/jet75ii/leds_map.inc` (via
  `tools/gen_leds_inc.py`).
- Frame transfer is chunked in `leds_service()` (one ~0.6–0.7 ms chunk per main-loop call) so
  Hall polling is not blocked; each bank frame is prefixed with the stock `C5FF`/`00FE` pair,
  sent as 18 chunks (14× `00FE` + 4× `01FE`) and committed with `0x00FD`.
- While the host USB bus is suspended (PC sleep/hibernate/shutdown with +5V standby keeping
  the MCU alive), `api_usb_suspended()` reports the USBHS suspend interrupt state; the
  lighting engine stops rendering and `leds_off()` sends one all-black frame to both
  controllers so the backlight goes dark. On resume every LED is invalidated and the active
  effect is re-sent. With VBUS cut the board simply powers off, so both cases end dark.

### USB composite device (custom firmware)

Device class is IAD composite (`0xEF/0x02/0x01`); interfaces 3+4 share one IAD (CDC ACM function).

| Interface | Function | Endpoints |
|---|---|---|
| 0 | HID keyboard: boot keyboard + NKRO report 2 + consumer 3 + system 4 | EP3 IN (64 B) |
| 1 | Vendor HID config protocol (usage page `0xFF00`, usage 1, report ID 0, 64 bytes) | EP1 OUT / EP2 IN (64 B) |
| 2 | Extended HID reports: NKRO/consumer/system/mouse/gamepad (report IDs 2..6) | EP4 IN (32 B) |
| 3 | CDC ACM communication class (header/call-mgmt/ACM/union functional descriptors) | EP5 IN interrupt notify (16 B) |
| 4 | CDC ACM data class: virtual COM port (`usbser` on Windows, `cdc_acm` on Linux) | EP6 IN bulk, EP7 OUT bulk (512 B HS / 64 B FS) |

The CDC COM port is an auxiliary host channel for debug, high-rate depth telemetry and
PC-offloaded lighting frames (`cdc.c` + `tools/cdc_cli.py`); cfgd and the vendor config protocol
continue to use HID interface 1.

PID map for this board:

| Mode | VID:PID | Notes |
|---|---|---|
| Stock app | `0x41E4:0x211A` | ignored by custom tools |
| Native Upgrader | `0x41E4:0x211B` | recovery / stock flashing |
| Custom firmware | `0x41E4:0x211C` | own protocol, cfgd |
