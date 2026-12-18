# Host tools

Python 3 tools for the Jet75-II custom firmware. Install HID bindings first:

```bash
pip install hid
```

| Tool | Purpose |
|---|---|
| `glw_flash.py` | Flash/backup/restore using the native GLW bootloader/Upgrader: `status`, `enter`, `exit`, `preflight`, `backup`, `restore`, `flash`. |
| `custom_hid.py` | Direct vendor-protocol CLI for our firmware: `info`, `ping`, `read`, `sensor`, `depth`, `base`, `dbg`, `enter-boot`, `reboot`. |
| `macro_cli.py` | Onboard keyboard macros: `caps`, `info [slot]`, `get SLOT [--raw]`, `set SLOT NAME STEPS.json`, `play SLOT`, `stop` (protocol `0x56..0x5B`). |
| `glw_hid.py` | Transport helpers for the GLW HID framing (imported by `glw_flash.py`). |
| `gen_leds_inc.py` | Regenerate `firmware/boards/jet75ii/leds_map.inc` from the LED map JSON. |
| `glw_ota_packets.py`, `ota_packets.py` | Protocol analysis helpers for GLW OTA frames (development). |

Quick commands:

```bash
python tools/glw_flash.py status
python tools/glw_flash.py flash --image firmware/build/jet75_fw.bin --allow-any-image --no-backup --yes
python tools/custom_hid.py enter-boot
python tools/glw_flash.py flash --image firmware/stock/update_jet75II.bin --no-backup --yes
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

Full build/flash/rollback instructions: [../docs/FLASHING.md](../docs/FLASHING.md).
