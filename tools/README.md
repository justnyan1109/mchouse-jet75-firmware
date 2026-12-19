# Host tools

Python 3 tools for the Jet75-II custom firmware. Install dependencies first:

```bash
pip install hid pyserial
```

| Tool | Purpose |
|---|---|
| `glw_flash.py` | Flash/backup/restore using the native GLW bootloader/Upgrader: `status`, `enter`, `exit`, `preflight`, `backup`, `restore`, `flash`. |
| `ota_cli.py` | Safe self-OTA over HID from a `J75O` v1 `.ota` package (`mkimage.py` writes `build/jet75_fw.ota`): validates header/CRC32, streams `0x65/0x66/0x67` chunks, waits for reboot into custom `bf=0` (reports Upgrader fallback); `--verify` reads app flash back via `READ_FLASH` and compares; `--check` validates package offline. |
| `custom_hid.py` | Direct vendor-protocol CLI for our firmware: `info`, `ping`, `read`, `sensor`, `depth`, `base`, `dbg`, `enter-boot`, `reboot`. |
| `macro_cli.py` | Onboard keyboard macros: `caps`, `info [slot]`, `get SLOT [--raw]`, `set SLOT NAME STEPS.json`, `play SLOT`, `stop` (protocol `0x56..0x5B`). |
| `cdc_cli.py` | CDC ACM virtual COM host channel: `info`, `status`, `ping`, `bench`, `depth`, `raw`, `base`, `stream` (1..1000 Hz depth telemetry, CSV), `light` (PC-driven RGB animations at bulk speed). Also exports `CdcLink` for custom host scripts. |
| `glw_hid.py` | Transport helpers for the GLW HID framing (imported by `glw_flash.py`). |
| `host_visualizer.py` | Host-fed lighting visualizers: `--mode cpu|temp|audio`; CDC sink (`--sink cdc`) renders 80-key frames via `HOST_FRAME` (Windows/Linux CPU load, thermal sysfs/psutil/WMI/`--temp-file`/`--temp-cmd`; audio = cava-style 16-band log-spectrum monochrome white vertical bars from desktop WASAPI loopback by default / `--source mic` / `--source wav`), cfgd sink (`--sink cfgd`) feeds `/api/scripts/host` for the bundled Lua scripts `cpu_load`/`temp_heat`/`audio_vu`. |
| `layout_map.py` | Offline validator for the canonical physical layout `cfgd/profiles/jet75ii.layout.json`: 80 keys on a 16?6u grid, unique scan indices/labels, no overlaps, exact match with cfgd profile `ui.layout`, and every label against the firmware default layer-0 HID action via `scan_to_key()` (odd scan index ? keymap `i-2 mod 80`). `--apply-profile` syncs `ui.layout` from a coordinate map. |
| `hil_layout_check.py` | Guided physical-key ? scan-index check: prompts for keys from the canonical layout `jet75ii.layout.json` and fails if the ADC/DMA stream shifts (the old `asd ? guo` mapping bug). |
| `hil_smoke.py` | Automated HID smoke test after flashing (no key presses): version/bf=0, PING, flash read, Hall scan/errors, LED errors, lighting count/flags with rejected-flag guard, keymap, profile validity, macros/per-key colours, virtual axes configs, OTA capability/guard checks (`0x65/0x67` reject bad/incomplete sessions), `GET_USB_POLL` mode/bInterval/Hz check. |
| `hid_latency.py` | Measures host-observed HID report latency (`--samples N`, `--json`) at the current USB polling mode via `0x6A INJECT_GAMEPAD` and the gamepad collection on EP4 (same bInterval as keyboard EP3). |
| `release.py` | Release tooling: `keygen` Ed25519 signing key pair (private key outside repo, public `docs/release-signing-key.pub`), `build` packages `jet75_fw.bin`/`.ota`, cfgd Windows/Linux archives and tools zip with `RELEASE_NOTES.md` (from CHANGELOG Unreleased), `release-manifest.json`, `SHA256SUMS` + `SHA256SUMS.sig`; `verify --dir` checks signature, checksums and manifest (needs `pip install pynacl`). |
| `gen_leds_inc.py` | Regenerate `firmware/boards/jet75ii/leds_map.inc` from the LED map JSON. |
| `glw_ota_packets.py`, `ota_packets.py` | Protocol analysis helpers for GLW OTA frames (development). |

Quick commands:

```bash
python tools/glw_flash.py status
python tools/glw_flash.py flash --image firmware/build/jet75_fw.bin --allow-any-image --no-backup --yes
python tools/ota_cli.py firmware/build/jet75_fw.ota --verify   # self-OTA from running custom firmware
python tools/custom_hid.py enter-boot
python tools/glw_flash.py flash --image firmware/stock/update_jet75II.bin --no-backup --yes
python tools/layout_map.py            # offline layout/profile/firmware keymap consistency check
python tools/hil_layout_check.py      # guided keyboard mapping check (press prompted keys)
python tools/hil_smoke.py             # automated post-flash smoke checks (no key presses)
python tools/hid_latency.py --samples 25   # HID latency at current USB polling mode
python tools/release.py verify --dir ../work/release/jet75-v0.3.0   # verify signed release bundle
pip install pynacl                    # only needed for release.py signing/verification
```

Onboard macros from the command line (the same JSON step format is used by the cfgd API
and documented in [../docs/PROTOCOL.md](../docs/PROTOCOL.md); bind with keymap action
`[0x60, slot, mode]`, where mode `0` = hold-loop, `1` = toggle, `2` = once):

```bash
python tools/macro_cli.py caps
python tools/macro_cli.py info
# steps.json for Ctrl+C: two key steps (down + up) with usage 0x06 and mods 0x01
python tools/macro_cli.py set 0 "Ctrl+C" steps.json
python tools/macro_cli.py play 0      # preview once
```

Example `steps.json`:

```json
[
  {"op": "key", "down": true, "usage": 6, "mods": 1},
  {"op": "delay", "ms": 40},
  {"op": "key", "down": false, "usage": 6, "mods": 1}
]
```

CDC ACM virtual COM port channel (independent of HID; auto-detects the COM port by VID/PID
`0x41E4:0x211C`, override with `--port COMx`):

```bash
python tools/cdc_cli.py info
python tools/cdc_cli.py status
python tools/cdc_cli.py ping hello --count 3
python tools/cdc_cli.py depth --first 0 --count 16
python tools/cdc_cli.py stream --hz 250 --seconds 2 --csv depth.csv
python tools/cdc_cli.py light --mode rainbow --fps 60 --seconds 5
```

`from cdc_cli import CdcLink` gives custom PC scripts a framed link: `request()`, `status()`,
`send_frame()`, `poll()` for unsolicited depth telemetry, and `REQ_HOST_FRAME` for 80×RGB live
frames. Frame format and commands are documented in
[../docs/PROTOCOL.md](../docs/PROTOCOL.md#cdc-acm-host-channel-virtual-com-port).

Host-fed visualizers (audio VU / CPU load / temperature) using the CDC `HOST_FRAME` path or
feeding cfgd's Lua scripts via `/api/scripts/host`:

```bash
python tools/host_visualizer.py --mode cpu --seconds 10
python tools/host_visualizer.py --mode temp --temp-file temp.txt --seconds 10
python tools/host_visualizer.py --mode temp --temp-cmd "powershell -NoProfile -Command ..."
python tools/host_visualizer.py --mode audio --seconds 10          # desktop audio (WASAPI loopback)
python tools/host_visualizer.py --mode audio --source mic --seconds 10
python tools/host_visualizer.py --mode audio --wav tone.wav --seconds 10
# feed a running Lua script instead (start cpu_load / temp_heat / audio_vu in cfgd first):
python tools/host_visualizer.py --mode cpu --sink cfgd --token-file cfgd/token.txt --seconds 30
```

Desktop loopback and live microphone capture need `pip install soundcard` (+ `numpy`); the
default `--source desktop` records the Windows WASAPI loopback of the default speaker so the
keyboard reacts to system audio, not the microphone (`--device NAME` picks another device
substring). `--wav` (stdlib only) loops 8/16-bit PCM and `--sink cfgd` need no audio package.
For CDC audio frames the visualizer computes a cava-like 16-band logarithmic spectrum
(60 Hz–8 kHz FFT, fast attack / smooth decay) and draws monochrome white vertical bars per
physical column (unlit keys stay near-black); `--gain` (default 2.0) scales bar sensitivity.
The `--sink cfgd` path sends normalised 0..1 overall levels (`audio`/`cpu`/`temp`) to
`/api/scripts/host`; the bundled Lua scripts read them as `ctx.host.audio` / `ctx.host.cpu` /
`ctx.host.temp` (`audio_vu.lua` also draws white bars).

Full build/flash/rollback instructions: [../docs/FLASHING.md](../docs/FLASHING.md).
