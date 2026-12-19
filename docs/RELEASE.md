# Release process, signing and HIL checklist

This repository ships an automated release bundler and an Ed25519 signing key workflow.
Production firmware builds still require the user's own official stock V1.16 image
(`firmware/stock/update_jet75II.bin`, gitignored) for the info page and rollback; it is never
redistributed.

## Building production artifacts

```bash
# firmware (full native-Upgrader .bin + compact self-OTA .ota)
make -C firmware clean
make -C firmware -j4 STOCK=/path/to/update_jet75II.bin
# cfgd
make -C cfgd -j4                                  # Linux -> cfgd/cfgd
powershell -ExecutionPolicy Bypass -File cfgd\build_win.ps1   # Windows -> cfgd\cfgd.exe
```

Outputs:

- `firmware/build/jet75_fw.bin` — 110,880 bytes (`0x1B120`) native GLW Upgrader image with
  stock info page + flag chunk `0x50`;
- `firmware/build/jet75_fw.ota` — compact `J75O` v1 raw-code package + CRC32 (self-OTA);
- `cfgd/cfgd` (Linux ELF) and `cfgd/cfgd.exe` + `WebView2Loader.dll` (Windows).

## Release signing key

Release bundles are signed with **Ed25519** using PyNaCl (`pip install pynacl`):

- Committed public key: [`docs/release-signing-key.pub`](release-signing-key.pub)
  (`376de6e157050671477b62f81bcf1ffcbb7f773d0dd0c79ea073861385451d6e`).
- Private key seed (64 hex chars): kept **outside the repository** in the operator workspace
  at `work/agents/release-signing.key` (never commit or share it; back it up securely and
  configure it as the `RELEASE_SIGNING_KEY` CI secret if a hosted release workflow is added).
- Generate/rotate a pair with:

```bash
python tools/release.py keygen --private-key ../work/release-signing.key --force
# writes the new public key JSON to docs/release-signing-key.pub
```

Signing covers `SHA256SUMS` (`SHA256SUMS.sig` = 128 hex chars, 64-byte Ed25519 signature).
`SHA256SUMS` covers every release artifact plus `RELEASE_NOTES.md` and
`release-manifest.json`; the manifest records version/commit/date, per-artifact size+SHA-256
and the public key reference.

## Building and verifying a signed bundle

```bash
python tools/release.py build ^
  --out ../work/release/jet75-v0.3.0 ^
  --version v0.3.0 ^
  --private-key ../work/release-signing.key

python tools/release.py verify --dir ../work/release/jet75-v0.3.0
```

`build` packages into `--out`:

| File | Contents |
|---|---|
| `jet75_fw.bin` | full native Upgrader image |
| `jet75_fw.ota` | self-OTA package (`J75O` v1) |
| `cfgd-windows.zip` | `cfgd.exe`, `WebView2Loader.dll`, `web/`, `profiles/`, `scripts/`, README |
| `cfgd-linux.tar.gz` | Linux `cfgd` (0755), `web/`, `profiles/`, `scripts/`, README |
| `jet75-tools.zip` | host Python tools + tools README |
| `RELEASE_NOTES.md` | generated from CHANGELOG `[Unreleased]` (or `--notes-file`), with artifact hashes and HIL checklist |
| `release-manifest.json` | metadata, artifact hashes, signing info |
| `SHA256SUMS`, `SHA256SUMS.sig` | checksums + Ed25519 signature |

`--no-sign` produces an unsigned dry run (for CI); `verify` always requires a valid signature.
It checks the Ed25519 signature against `docs/release-signing-key.pub`, every line in
`SHA256SUMS`, and manifest/checksum consistency, printing `VERIFIED <dir>` on success.

## Automated HIL checks

Run after flashing the intended build (no key presses except guided layout check):

- `python tools/layout_map.py` — 80-key geometry, cfgd `ui.layout`, firmware default keymap via
  `scan_to_key()`.
- `python tools/hil_smoke.py` — 14 checks: `GET_INFO`/version/`bf=0`, `PING`, `READ_FLASH`,
  Hall scan progress/errors, key engine calibrated/settings, LED I2C frame/error counters,
  `GET_LIGHTING`/flags, per-key colours, layer-0 keymap, profiles active/valid metadata,
  macro capabilities, virtual axes ranges, OTA guards (`OTA_BEGIN` bad size 4, incomplete
  `OTA_FINISH` 4, capabilities 56320/56), `GET_USB_POLL` mode/bInterval/Hz.
- `python tools/ota_cli.py firmware/build/jet75_fw.ota --verify` — staged upload, CRC
  validation, RAM apply, reboot `bf=0`, and byte read-back comparison.
- `python tools/hid_latency.py --samples 25` — HID report latency at the active polling mode.
- `python tools/hil_layout_check.py` — guided physical key → scan-index check (needs key presses).
- `python tools/glw_flash.py status` / rollback check with the stock V1.16 image.

### USB polling latency verification (2026-12-19, device HIL)

Mode stored in active profile; `hid_latency.py` injects a gamepad X pulse on `0x6A` and
timestamps the gamepad report (EP4 shares bInterval with keyboard EP3; vendor command
delivery on 1 ms EP1 is included, 25 samples):

| mode | rate | HS bInterval | press avg | press p95 | release avg |
|---|---|---|---|---|---|
| 0 | 8 kHz | 1 (125 µs) | 0.31–0.37 ms | 0.51–0.68 ms | 0.30–0.38 ms |
| 3 | 1 kHz | 4 (1 ms) | 1.01 ms | 1.10 ms | 1.01 ms |
| 4 | 500 Hz | 5 (2 ms) | 1.06 ms | 1.14 ms | 1.93 ms |
| 5 | 250 Hz | 6 (4 ms) | 2.88 ms | 3.14 ms | 3.99 ms |

Mode switches succeeded with reconnect + confirmation in ~1.3–2.2 s; a rapid second switch
issued while `bf=1` (first second after reconnect) still returned to the app with `bf=0`
because `SET_USB_POLL` clears the trial flag before its self-reset. Hall scan timing remains
~550–580 scans/s with `sensor_errors=0`, independent of polling mode.

## Automated release workflow

`.github/workflows/release.yml` runs on tag pushes `v*` and publishes a signed GitHub Release:

1. `firmware` job installs xPack GCC, decodes the official stock image from the
   `STOCK_IMAGE_B64` secret (base64 of `update_jet75II.bin`, SHA-256 verified), builds
   production `jet75_fw.bin` + `jet75_fw.ota`, validates `tools/layout_map.py` and Python
   tool syntax, uploads artifacts.
2. `cfgd-linux` and `cfgd-windows` jobs build both cfgd binaries.
3. `publish` job collects artifacts, installs PyNaCl, writes the `RELEASE_SIGNING_KEY` secret
   (Ed25519 seed hex, matching `docs/release-signing-key.pub`) to a temporary key file, runs
   `tools/release.py build --version "${GITHUB_REF_NAME}"` and `verify --dir dist`, then
   `gh release create` with `dist/*` and `dist/RELEASE_NOTES.md`.

Required repository secrets: `STOCK_IMAGE_B64` and `RELEASE_SIGNING_KEY`. If they are not
configured the workflow fails with an explicit error; local releases via the commands above
remain equivalent.

## Official release checklist

1. Ensure the changelog is up to date under `[Unreleased]`; add any final HIL/physical notes.
2. Bump versions (when cutting a versioned release): `BOARD_PROTO_INFO_PREFIX` in
   `firmware/boards/jet75ii/board.h`, `CFGD_VERSION` in `cfgd/src/main.c`, README/ROADMAP
   status and move `[Unreleased]` to `## [X.Y.Z] - date` in `CHANGELOG.md`.
3. Build firmware with the stock image and both cfgd binaries; flash and run the HIL checks
   above (plus physical checks still tracked in ROADMAP: key feel, recovery Esc+Backspace hold).
4. Commit the release prep on `main`; tag `git tag -a vX.Y.Z -m ... && git push origin vX.Y.Z`.
5. Build the signed bundle with `tools/release.py build --version vX.Y.Z --private-key ...`,
   run `tools/release.py verify --dir ...`, attach the bundle files to the GitHub Release with
   notes derived from `CHANGELOG.md` / `RELEASE_NOTES.md`, and publish
   `docs/release-signing-key.pub` (already in the repo) so users can verify.
