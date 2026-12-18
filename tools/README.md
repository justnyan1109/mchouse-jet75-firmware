# Host tools

Python 3 tools for the Jet75-II custom firmware. Install HID bindings first:

```bash
pip install hid
```

| Tool | Purpose |
|---|---|
| `glw_flash.py` | Flash/backup/restore using the native GLW bootloader/Upgrader: `status`, `enter`, `exit`, `preflight`, `backup`, `restore`, `flash`. |
| `custom_hid.py` | Direct vendor-protocol CLI for our firmware: `info`, `ping`, `read`, `sensor`, `depth`, `base`, `dbg`, `enter-boot`, `reboot`. |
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

Full build/flash/rollback instructions: [../docs/FLASHING.md](../docs/FLASHING.md).
