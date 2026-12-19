# Firmware API — modular abstractions over chip and peripherals

The firmware is organized as **HAL API modules** (`firmware/src/api/`) plus **feature/service
modules** (`firmware/src/`). High-level code never pokes chip registers directly outside the
API layer, so new features can be written in a few lines instead of repeating ADC/I2C/flash/USB
init sequences.

```
firmware/src/
  api/                     hardware abstraction layer (include "api/api.h")
  board.h                  includes boards/<board>/board.h (selected by -DBOARD_HEADER)
  sensor.c/.h              Hall matrix acquisition (uses api_gpio + api_adc)
  keys.c/.h                key engine, layers/keymap, RT + advanced keys (Toggle/Mod-Tap/SOCD/DKS/Auto-Shift/One-Shot/Tap-Dance), HID reports, injection
  axes.c/.h                virtual analog axes: Hall depth -> mouse relative delta / gamepad axis (4 configs, J75A flash blob)
  macros.c/.h              onboard macro slots + non-blocking player (uses api_flash/api_time)
  settings.c/.h            persistent settings blob (uses api_flash) + defaults + per-address snapshot/reload
  profiles.c/.h            8 profile slots: metadata page, active slot, switch/store/clear/rename (uses api_flash)
  bootflag.c/.h            trial-boot/force-Upgrader flag RMW (uses api_flash)
  ota.c/.h                 self-OTA staged upload + CRC validation + RAM-resident flash apply (.ramfunc)
  leds.c/.h                two I2C LED controllers (uses api_i2c)
  lighting.c/.h            lighting effects engine, live colours, deferred save
  hid.c/.h                 USB HID endpoint send wrappers (EP2 config, EP3 keyboard, EP4 extra)
  cdc.c/.h                 CDC ACM host channel: framed requests, depth telemetry, host RGB frames
  usb_desc.c/.h            composite USB (HID + CDC ACM IAD) descriptors/string building
  proto.c/.h               vendor HID protocol command dispatcher + READ_FLASH etc.
  main.c                   boot/safety sequence + super-loop orchestration
```

Dependency rules:

- `api/*` depends only on WCH StdPeriph/board macros. It knows nothing about keys/lighting.
- Feature modules may use `api/*` and other feature modules, never chip registers directly
  (except the SDK USB device stack invoked through `api_usb`).
- Board differences are only `boards/<board>/board.h`, `Link.ld`, `leds_map.inc`.
- Add new source files to `API_OBJS` (if in `api/`) or `OBJS` in `firmware/Makefile`.

## HAL API reference (`include "api/api.h"`)

### `api_system.h` — core clock, reset, watchdog
```c
void api_system_init(void);                          // clock cache + cycle/delay init; call first
void api_system_watchdog_init(uint8_t prescaler, uint16_t reload);
void api_system_watchdog_feed(void);
void api_system_reset(void) __attribute__((noreturn)); // PFIC reset (0xBEEF0080), no return
void api_system_wfi(void);                           // wait for interrupt (low-power hint)
```
Use `BOARD_IWDG_PRESCALER` / `BOARD_IWDG_RELOAD` from the board profile.

### `api_time.h` — time base
```c
void     api_time_init(void);          // TIM2 1 ms update interrupt
uint32_t api_time_ms(void);            // uptime in ms (wraps ~49.7 days)
void     api_time_delay_us(uint32_t us);
void     api_time_delay_ms(uint32_t ms);
```
Use `api_time_ms()` in a loop (non-blocking timeouts) rather than `delay_ms` where possible.

### `api_gpio.h` — pin helpers
```c
void     api_gpio_config_ain(GPIO_TypeDef *port, uint32_t pins);
void     api_gpio_config_out_pp(GPIO_TypeDef *port, uint32_t pins,
                                uint32_t initial_high, int fast); // fast=0 2MHz, !=0 50MHz
void     api_gpio_config_af_od(GPIO_TypeDef *port, uint32_t pins, int fast);
void     api_gpio_write_masked(GPIO_TypeDef *port, uint32_t mask, uint32_t value);
uint32_t api_gpio_read(GPIO_TypeDef *port, uint32_t mask);
```
The config helpers enable the target port's APB2 clock gate automatically before writing
GPIO registers; skipping that gate makes configuration writes silently no-op (on this board
PA11/PA12 board control outputs would stay floating and the LED controllers would not power up).

### `api_adc.h` — dual ADC regular-simultaneous scanner
```c
typedef struct {
    uint8_t ranks;                 // 1..8 ranked pairs
    const uint8_t *ch_primary;     // ADC1 channels, ranks entries
    const uint8_t *ch_secondary;   // ADC2 channels, ranks entries
} api_adc_dual_cfg_t;

void api_adc_dual_init(const api_adc_dual_cfg_t *cfg);
void api_adc_dual_scan_start(uint32_t *dst_words); // arm DMA + single software SWSTART trigger
int  api_adc_dual_scan_done(void);                 // 1 when DMA TCIF1 is set
void api_adc_dual_scan_abort(void);                // stop DMA + clear flags
void api_adc_dual_debug(uint32_t out[12]);        // raw register snapshot for diagnostics
```
Each completed scan writes `ranks` packed 32-bit words: `ADC1 low16 | ADC2 high16`.
There is no timer in the trigger path: one software `SWSTART` (`EXTSEL=None`) starts the
dual regular sequence, so no extra-trigger source can rotate the DMA stream. Software-triggered
scans return natural stock keymap order; `sensor.c` configures rank tables, permutes
ADC2/high-half results to the established scan layout, sequences 8 banks and filters results.

### `api_i2c.h` — blocking I2C master
```c
typedef struct {
    I2C_TypeDef *inst; uint32_t rcc_i2c, rcc_gpio; GPIO_TypeDef *gpio;
    uint32_t scl_pin, sda_pin, speed_hz; uint8_t own_addr7;
} api_i2c_cfg_t;

void api_i2c_init(const api_i2c_cfg_t *cfg);
int  api_i2c_write(uint8_t addr7, const uint8_t *buf, uint16_t len); // blocking, 0 ok, -1 error
/* runtime LED frames: interrupt-driven I2C2 EV/ER master TX (BTF-only, NVIC priority 2) */
int  api_i2c_write_async(uint8_t addr7, const uint8_t *buf, uint16_t len); // 0 started, -2 busy
int  api_i2c_async_busy(void);
int  api_i2c_async_result(void);      // 0 ok, -1 NACK/bus error when !busy
void api_i2c_async_abort(void);       // STOP + disable IRQ, result -1
```
Blocking `api_i2c_write()` (stock BTF-per-byte sequence) is used only for boot-time LED
controller configuration (init blob + on-mask). Runtime frame chunks from `leds_service()`
use the async transaction state machine; the buffer passed to `api_i2c_write_async` must stay
alive until `api_i2c_async_busy()` clears.

### `api_flash.h` — internal flash (FPEC)
```c
int  api_flash_prepare(void);     // unlock if locked, wait idle; 0 ok
void api_flash_finish(void);      // relock + clear EOP
int  api_flash_erase_page(uint32_t addr);
int  api_flash_prog_page(uint32_t addr, const void *buf);
int  api_flash_write(uint32_t addr, const void *data, uint32_t len); // IRQ-safe page write
```
Notes: FPEC keys are only written when the corresponding lock bit is set (writing to an
already-unlocked FPEC faults on CH32V30x); `api_flash_write` masks interrupts while erasing/
programming a page, so do not call it from an ISR and keep heavy saves deferred (`lighting`
saves after release, settings save via protocol command).

### `api_usb.h` — USBHS composite bring-up, polling mode + CDC transport
```c
void     api_usb_set_poll_mode(uint8_t mode);       // 0=8 kHz .. 5=250 Hz, call before api_usb_init()
uint8_t  api_usb_poll_mode(void);
uint8_t  api_usb_poll_hs_binterval(uint8_t mode);   // HS bInterval exponent (1=125 us .. 6=4 ms)
uint8_t  api_usb_poll_fs_binterval(uint8_t mode);   // FS bInterval in 1 ms frames
uint16_t api_usb_poll_hz(uint8_t mode);             // nominal HS rate (8000..250)
uint8_t  api_usb_hs_binterval(void);
uint8_t  api_usb_fs_binterval(void);
```
The HAL forwards to `usb_desc.c`, which patches EP3/EP4 bInterval bytes in both
configuration descriptors; the feature layer owns persistence (`settings_usb_poll_rate`)
and triggers re-enumeration via `SET_USB_POLL` / profile-switch reset.
```c
int  api_usb_init(void);       // board string descriptors + USBHS_RCC_Init + Device_Init(ENABLE)
int  api_usb_enumerated(void); // 1 once host has configured the device
int  api_usb_suspended(void);  // 1 while host bus is suspended (USBHS_DevSleepStatus bit1)
/* CDC ACM virtual COM port transport (EP5 notify IN, EP6 bulk IN, EP7 bulk OUT) */
int      api_usb_cdc_ready(void);           // 1 when enumerated + configured
uint16_t api_usb_cdc_packet_size(void);     // 512 in HS, 64 in FS
int      api_usb_cdc_tx_busy(void);
int      api_usb_cdc_tx_packet(const uint8_t *buf, uint16_t len); // len 0 = ZLP
uint16_t api_usb_cdc_rx_pop(uint8_t *out, uint16_t max);          // drain RX ring
```
HID report transport is in `hid.h` (`hid_send`, `hid_kbd_send`, `hid_ext_send`). The CDC
endpoint transport lives in the WCH USB stack (`ch32v30x_usbhs_device.c`: endpoint buffers, RX
ring, class requests) and is exposed to feature modules only through the `api_usb_cdc_*`
wrappers above; `cdc.c` implements the framed host protocol on top of them.

### `api_irq.h` — critical sections
```c
uint32_t irq_save(void);       // disable maskable IRQs, return previous mstatus
void     irq_restore(uint32_t mstatus);
void     irq_disable(void);
```
Keeps `mstatus` M-mode assumptions documented in one place.

## Feature/service module APIs

| Header | Key entry points | Purpose |
|---|---|---|
| `sensor.h` | `sensor_init`, `sensor_task`, `sensor_ready`, `sensor_debug`; globals `sensor_val[]`, `sensor_raw[]`, `sensor_scans`, `sensor_errors` | Hall matrix sampling, 4-sample filter, DMA bank sequencing |
| `keys.h` | `keys_init`, `keys_poll`, `keys_recalibrate`, `keys_reset_state`, `keys_calibrated`, `keys_any_down`, `keys_boot_recovery`, `keys_ui_layer`, `keys_ui_base_layer`; full-cal (`keys_full_cal_*`); injection (`keys_inject_kbd/consumer/mouse`, `keys_mouse_add_delta`); `keys_get_depth/_base` | Depth (with per-key linear/soft/hard/S-curve preset) → trigger → keymap → layers; combos/chords pending suppression + actions, RT, Toggle/Mod-Tap/SOCD, RS rapid-strike depth pairs, LT lift-tap pairs, DKS depth stages, Auto-Shift, One-Shot mods/layers, Tap-Dance; idle resting-baseline auto-trim; HID reports; host injection |
| `axes.h` | `axes_init`, `axes_tick`, `axes_get_config`, `axes_set_config`, `axes_save`, `axes_curve_apply` | 4 virtual analog axes (shared, `J75A` v1 at `0x08033000`): source scan key + target mouse X/Y/wheel or gamepad X/Y/Z/Rz, deadzone/range/curve/invert/max; mouse fractional deltas feed report id 5, gamepad report id 6 on EP4 |
| `macros.h` | `macros_init`, `macros_chunk_write`, `macros_validate_all`, `macros_save`, `macros_slot_raw`; playback `macros_hold/toggle/once/stop_all/tick/running`; merge `macros_merge_kbd`, `macros_get_mouse` | Persistent macro blob v1 (8 slots × 276 B at `0x0802A000`), non-blocking per-slot player, hold/toggle/once modes, keyboard/media/system/mouse outputs |
| `profiles.h` | `profiles_init`, `profiles_active_slot`, `profiles_slot_addr`, `profiles_request_switch`, `profiles_tick`, `profiles_switch`, `profiles_store`, `profiles_clear`, `profiles_rename`, `profiles_info` | 8 profile slots (slot 0 = legacy settings region); CRCs/names metadata page `J75P`; deferred keymap `0x70` switch; switch reloads settings, invalidates lighting and resets key state |
| `settings.h` | RAM arrays `settings_act/rel/range/keymap/...`, per-key depth curves (`settings_key_curve`, 80 B, presets 0..3), advanced keys (`settings_adv_*`, `settings_adv_dks_thr/key`, `settings_adv_tap2/tap3`), combos (`settings_combos`, 16 × 8 B), lighting incl. `settings_light_flags`; `settings_defaults`, `settings_init`, `settings_save`, `settings_loaded_ok` | Persistent blob v8 (`0x1000` bytes at `0x08028000`, 4092 B used, v2..v7 auto-migrate): thresholds, keymap, lighting, RT, per-key depth curves (2-bit packed, 20 B), advanced keys incl. DKS/Tap-Dance extras, combo/chord table |
| `lighting.h` | `lighting_init`, `lighting_invalidate`, `lighting_profile_flash`, `lighting_tick`, `lighting_notify_changed`, `lighting_live_set`, `lighting_live_active`; Fn helpers `lighting_effect_step/...` | 9 effects (incl. typing trail 6, aurora 7, ripple 8), Caps/Fn status overlay via `settings_light_flags` bits0/1, optional 320 ms slot-coloured profile-switch flash via bit2 (`profiles_switch → lighting_profile_flash`), deferred save + live colour stream; freezes and blacks out via `leds_off` while USB is suspended, redraws on resume |
| `cdc.h` | `cdc_init`, `cdc_tick`, `cdc_send_frame` | CDC ACM host channel: framed binary requests/responses, debug snapshots/status, high-rate depth telemetry, PC-driven RGB frames (`HOST_FRAME`) |
| `leds.h` | `leds_init`, `leds_off`, `leds_set`, `leds_set_all`, `leds_service`, `leds_busy`, `leds_error_count`, `leds_frames_sent` | LED frame transport to two I2C controllers; `leds_off` aborts a partial frame, zeroes both banks and marks them for black transmission (USB suspend) |
| `bootflag.h` | `bootflag_get`, `bootflag_write_bit0` | Trial-boot / Upgrader flag RMW |
| `ota.h` | `ota_begin`, `ota_data`, `ota_finish_prepare`, `ota_abort`; `ota_apply_ram` (`.ramfunc`, noreturn) | `J75O` v1 self-OTA: sequential 56-byte chunks → 256-byte staging pages in regions A/B/C (max 56,320 B, last two flash pages excluded), read-back CRC32 at finish, RAM-resident apply of raw code to `0x08005000` with byte verify, bootflag clear and reset; failures fall back to native Upgrader. `ota_apply_ram` must stay free of flash function calls |
| `hid.h` | `hid_send` (config EP2), `hid_kbd_send` (EP3), `hid_ext_send` (EP4) | USB HID endpoint send wrappers |
| `proto.h` | `proto_poll` | Vendor HID command dispatcher (see `proto.c` header comment) |

## Adding a new feature module (template)

1. Create `firmware/src/feature_x.c` + `feature_x.h`.
2. Include only `api/api.h` and the feature headers you need (e.g. `keys.h`, `settings.h`).
3. Keep init separated from tick/poll:
   ```c
   #include "api/api.h"
   #include "feature_x.h"

   static uint32_t last_ms;
   static uint16_t gpio_counter;

   void feature_x_init(void) { last_ms = api_time_ms(); /* api_i2c_init / ... */ }
   void feature_x_tick(void) {
       uint32_t now = api_time_ms();
       if (now - last_ms < 10) return;
       last_ms = now;
       /* read inputs with api_gpio_read / api_adc, drive outputs with api_gpio_write_masked */
   }
   int feature_x_read_button(void) {
       return (api_gpio_read(GPIOB, GPIO_Pin_12) != 0) ? 1 : 0;
   }
   ```
4. Register `feature_x.o` in `firmware/Makefile` (`OBJS`), call `feature_x_init()` from
   `main()` after `api_time_init()`/`settings_init()`, and call `feature_x_tick()` in the
   super-loop (it must be non-blocking; long I2C/flash work should be chunked like
   `leds_service()`/`lighting_tick()`).
5. If it persists config, add fields to the versioned `settings` blob with migration instead
   of a separate flash region. If it needs host control, add a protocol command in `proto.c`
   and a route in `cfgd/src/main.c` + panel UI/API docs.
6. Update `docs/FIRMWARE_API.md`, `docs/PROTOCOL.md` and `CHANGELOG.md` in the same commit.

## Error handling and conventions

- `api_*` functions return 0 on success, negative on failure unless documented otherwise.
- Blocking delays are acceptable only at init/recovery; the main loop must stay responsive
  (Hall scans are serviced from `sensor_task()`).
- Flash writes lock interrupts for a page (~ms): schedule them from the loop, not from an ISR.
- Use `irq_save()`/`irq_restore()` around short shared-state snapshots only; never around
  code that calls `api_flash_write()`.
- Board-specific pins/constants belong in `board.h` macros, not hard-coded in drivers.
