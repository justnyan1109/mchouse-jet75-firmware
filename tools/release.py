#!/usr/bin/env python3
"""Build, sign and verify MCHOSE Jet75-II release bundles (Ed25519 + SHA256SUMS).

Artifacts produced by `build` in --out:
  jet75_fw.bin          full native Upgrader image (build with stock info page for production)
  jet75_fw.ota          compact J75O v1 self-OTA package
  cfgd-windows.zip      cfgd.exe + WebView2Loader.dll + web/profiles/scripts + README
  cfgd-linux.tar.gz     Linux cfgd binary + web/profiles/scripts + README
  jet75-tools.zip       host Python tools
  RELEASE_NOTES.md      generated from the [Unreleased] section of CHANGELOG.md (or --notes-file)
  release-manifest.json version/commit/artifact sizes+sha256/signing metadata
  SHA256SUMS            sha256sum-compatible checksums of every artifact + notes + manifest
  SHA256SUMS.sig        Ed25519 signature of SHA256SUMS (128 hex chars)

Signing uses PyNaCl (`pip install pynacl`); the private key is a 32-byte Ed25519 seed in a
text file kept OUTSIDE the repository, and the public key is committed at
docs/release-signing-key.pub (JSON). Use `keygen` to create a pair, `build` to package/sign
(default requires a key; `--no-sign` is for CI/dry runs), and `verify` to check a bundle.

Usage:
  python tools/release.py keygen --private-key ../work/release-signing.key --force
  python tools/release.py build --out ../work/release --version v0.3.0 --private-key ../work/release-signing.key
  python tools/release.py verify --dir ../work/release
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
DEFAULT_PUBKEY = ROOT / "docs" / "release-signing-key.pub"


def log(msg):
    print(msg, flush=True)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def need_nacl():
    try:
        from nacl.signing import SigningKey, VerifyKey  # noqa: F401
    except Exception:
        raise SystemExit("release signing/verification needs PyNaCl: pip install pynacl")
    return SigningKey, VerifyKey


def public_from_private(private_path):
    SigningKey, _ = need_nacl()
    text = Path(private_path).read_text(encoding="utf-8").strip()
    token = text.split()[0] if text else ""
    if not re.fullmatch(r"[0-9a-fA-F]{64}", token):
        raise SystemExit("%s: private key must be a 64-hex-char Ed25519 seed" % private_path)
    sk = SigningKey(bytes.fromhex(token))
    return sk, sk.verify_key.encode().hex().lower()


def write_public_key(path, pub_hex):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    obj = {
        "schema": 1,
        "project": "mchouse-jet75-firmware",
        "algorithm": "ed25519",
        "public_key": pub_hex.lower(),
        "usage": "tools/release.py verify --dir <release-dir>",
        "signature_format": "SHA256SUMS.sig = 128 lowercase hex chars (64-byte Ed25519 signature of SHA256SUMS bytes)",
    }
    path.write_text(json.dumps(obj, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def load_public_key(path):
    obj = json.loads(Path(path).read_text(encoding="utf-8"))
    if obj.get("algorithm") != "ed25519" or not re.fullmatch(r"[0-9a-fA-F]{64}", obj.get("public_key", "")):
        raise SystemExit("%s: unsupported public key file (need ed25519 + 64-hex public_key)" % path)
    return bytes.fromhex(obj["public_key"])


def cmd_keygen(args):
    need_nacl()
    from nacl.signing import SigningKey
    priv = Path(args.private_key)
    if priv.exists() and not args.force:
        raise SystemExit("%s already exists (use --force to overwrite)" % priv)
    if ( priv.exists() or Path(args.public_key).exists() ) and args.force:
        stamp = datetime.datetime.now().strftime('%Y%m%d_%H%M%S')
        for pth in (priv, Path(args.public_key)):
            if pth.exists():
                bak = pth.with_name(pth.name + '.bak_' + stamp)
                shutil.copy2(pth, bak)
                log('backup %s -> %s' % (pth, bak))
    try:
        priv.resolve().relative_to(ROOT.resolve())
        log('WARN: private key path is inside the repository (%s); keep it outside git!' % priv)
    except Exception:
        pass
    priv.parent.mkdir(parents=True, exist_ok=True)
    sk = SigningKey.generate()
    seed_hex = bytes(sk).hex()
    priv.write_text(seed_hex + "\n", encoding="utf-8")
    try:
        os.chmod(priv, 0o600)
    except Exception:
        pass
    pub_hex = sk.verify_key.encode().hex()
    pub_path = Path(args.public_key)
    write_public_key(pub_path, pub_hex)
    log("private key: %s (KEEP SECRET, outside git)" % priv)
    log("public key:  %s (%s)" % (pub_path, pub_hex))
    return 0


def _read_git_head():
    """Minimal .git reader so release.py works on Windows without git.exe in PATH."""
    gd = ROOT / ".git"
    if gd.is_file():  # worktree/submodule: "gitdir: path"
        try:
            line = gd.read_text(encoding="utf-8").strip()
            if line.startswith("gitdir:"):
                gd = (ROOT / line.split(":", 1)[1].strip()).resolve()
        except Exception:
            return "", False
    try:
        head = (gd / "HEAD").read_text(encoding="utf-8").strip()
        if head.startswith("ref:"):
            ref = head.split(":", 1)[1].strip()
            rp = gd / ref
            if rp.exists():
                return rp.read_text(encoding="utf-8").strip(), False
            packed = gd / "packed-refs"
            if packed.exists():
                for line in packed.read_text(encoding="utf-8").splitlines():
                    if line.endswith(" " + ref):
                        return line.split()[0].strip(), False
        elif re.fullmatch(r"[0-9a-fA-F]{40}", head):
            return head, False
    except Exception:
        pass
    return "", False


def git_info():
    def run(*a):
        try:
            return subprocess.check_output(["git", "-C", str(ROOT)] + list(a), text=True,
                                           stderr=subprocess.DEVNULL).strip()
        except Exception:
            return ""
    commit = run("rev-parse", "HEAD")
    short = run("rev-parse", "--short=12", "HEAD")
    describe = run("describe", "--tags", "--always", "--dirty")
    dirty = bool(run("status", "--porcelain"))
    if not commit:
        # Windows without git.exe: read refs directly and try WSL git for dirty/describe.
        commit, dirty = _read_git_head()
        short = commit[:12] if commit else ""
        describe = short
        if os.name == "nt":
            try:
                drive = ROOT.drive.rstrip(":").lower()
                unix_root = "/mnt/%s/%s" % (drive, str(ROOT)[len(ROOT.drive) + 1:].replace("\\", "/"))
                out = subprocess.check_output(["wsl.exe", "git", "-C", unix_root, "status", "--porcelain"],
                                              text=True, stderr=subprocess.DEVNULL, timeout=10)
                dirty = bool(out.strip())
                desc = subprocess.check_output(["wsl.exe", "git", "-C", unix_root, "describe", "--tags", "--always", "--dirty"],
                                               text=True, stderr=subprocess.DEVNULL, timeout=10).strip()
                if desc:
                    describe = desc
            except Exception:
                pass
    return (commit or "unknown"), (short or "unknown"), (describe or short or "unknown"), dirty


def extract_unreleased_notes(version=None):
    text = (ROOT / "CHANGELOG.md").read_text(encoding="utf-8")
    if version:
        ver = version[1:] if version.startswith("v") else version
        m = re.search(r"(?ms)^## \[%s\][^\n]*\n(.*?)(?=^## \[|\Z)" % re.escape(ver), text)
        if m and m.group(1).strip():
            return m.group(1).strip()
    m = re.search(r"(?ms)^## \[Unreleased\]\s*(.*?)(?=^## \[|\Z)", text)
    body = m.group(1).strip() if m else ""
    return body


def make_release_notes(version, commit, date_str, notes_body, artifacts):
    lines = [
        "# MCHOSE Jet75-II custom firmware — %s" % version,
        "",
        "- Released (UTC): %s" % date_str,
        "- Commit: `%s`" % commit,
        "",
        "## Changes",
        "",
        notes_body or "_No changelog entries._",
        "",
        "## Artifacts",
        "",
    ]
    for name, size, sha in artifacts:
        lines.append("- `%s` — %d bytes, SHA-256 `%s`" % (name, size, sha))
    lines += [
        "",
        "## Nightly/HIL verification",
        "",
        "- Firmware: `python tools/hil_smoke.py` (GET_INFO/bf=0, PING, READ_FLASH, Hall scan, LED stats,",
        "  lighting/flags, keymap, profiles, macros, virtual axes, OTA guards, GET_USB_POLL).",
        "- Layout: `python tools/layout_map.py` and guided `tools/hil_layout_check.py`.",
        "- Self-OTA: `python tools/ota_cli.py firmware/build/jet75_fw.ota --verify`.",
        "- USB polling latency: `python tools/hid_latency.py --samples 25` (run after changing mode).",
        "",
        "## Verify",
        "",
        "```bash",
        "pip install pynacl",
        "python tools/release.py verify --dir <this-directory>",
        "```",
        "",
        "The bundle is signed with the Ed25519 release key published in",
        "`docs/release-signing-key.pub`; `SHA256SUMS.sig` signs `SHA256SUMS`.",
        "",
    ]
    return "\n".join(lines)


def zip_add_tree(zf, src_dir, arc_prefix=""):
    src_dir = Path(src_dir)
    if not src_dir.exists():
        return
    for p in sorted(src_dir.rglob("*")):
        if p.is_dir() or "__pycache__" in p.parts or p.suffix in (".pyc", ".log"):
            continue
        arc = str(Path(arc_prefix) / p.relative_to(src_dir)).replace("\\", "/")
        zf.write(p, arc)


def cmd_build(args):
    out = Path(args.out).resolve()
    if out.exists() and any(out.iterdir()) and not args.force:
        raise SystemExit("%s is not empty (use --force)" % out)
    out.mkdir(parents=True, exist_ok=True)
    if out.exists():
        for p in list(out.iterdir()):
            if p.is_dir():
                shutil.rmtree(p)
            else:
                p.unlink()

    commit, short, describe, dirty = git_info()
    version = args.version or describe
    date_str = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M UTC")
    SigningKey = None
    priv_path = args.private_key or os.environ.get("RELEASE_SIGNING_KEY", "")
    if not args.no_sign:
        if not priv_path:
            raise SystemExit("signing key required: --private-key PATH or RELEASE_SIGNING_KEY env, or --no-sign")
        SigningKey, pub_hex = public_from_private(priv_path)
        pub_path = Path(args.public_key)
        if not pub_path.exists():
            raise SystemExit("public key file %s is missing (commit docs/release-signing-key.pub; build does not create it)" % pub_path)
        if bytes.fromhex(json.loads(pub_path.read_text(encoding="utf-8"))["public_key"]) != bytes.fromhex(pub_hex):
            raise SystemExit("public key file %s does not match private key" % pub_path)
    else:
        pub_hex = None

    artifacts = []  # (name, path)

    fw_bin = ROOT / "firmware" / "build" / "jet75_fw.bin"
    fw_ota = ROOT / "firmware" / "build" / "jet75_fw.ota"
    for name, src, required in [
        ("jet75_fw.bin", fw_bin, True),
        ("jet75_fw.ota", fw_ota, True),
    ]:
        if src.exists():
            shutil.copy2(src, out / name)
            artifacts.append((name, out / name))
        elif required:
            raise SystemExit("missing %s (build firmware first)" % src)
    # .ota must correspond to the current .bin (raw prefix + CRC32)
    try:
        bin_data = (out / "jet75_fw.bin").read_bytes()
        ota_data = (out / "jet75_fw.ota").read_bytes()
        import struct as _struct, zlib as _zlib
        magic, ver, hsz, raw_len, crc = _struct.unpack_from("<4sHHII", ota_data, 0)
        raw_ota = ota_data[16:]
        if magic != b"J75O" or ver != 1 or hsz != 16 or len(raw_ota) != raw_len or            bin_data[:raw_len] != raw_ota or (_zlib.crc32(raw_ota) & 0xFFFFFFFF) != crc:
            raise SystemExit("firmware .ota does not match .bin (rebuild firmware)")
    except SystemExit:
        raise
    except Exception as e:
        raise SystemExit("cannot cross-check .ota vs .bin: %r" % (e,))

    pub_src = Path(args.public_key)
    if pub_src.exists():
        pub_dst = out / "docs" / "release-signing-key.pub"
        pub_dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(pub_src, pub_dst)
        artifacts.append(("docs/release-signing-key.pub", pub_dst))

    cfgd_exe = ROOT / "cfgd" / "cfgd.exe"
    cfgd_loader = ROOT / "cfgd" / "WebView2Loader.dll"
    if cfgd_exe.exists():
        zpath = out / "cfgd-windows.zip"
        with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as zf:
            zf.write(cfgd_exe, "cfgd.exe")
            if cfgd_loader.exists():
                zf.write(cfgd_loader, "WebView2Loader.dll")
            for sub in ("web", "profiles", "scripts"):
                zip_add_tree(zf, ROOT / "cfgd" / sub, sub)
            if (ROOT / "cfgd" / "README.md").exists():
                zf.write(ROOT / "cfgd" / "README.md", "README.md")
        artifacts.append(("cfgd-windows.zip", zpath))
    else:
        log("WARN: cfgd/cfgd.exe not built; cfgd-windows.zip skipped")

    cfgd_linux = ROOT / "cfgd" / "cfgd"
    if cfgd_linux.exists():
        tpath = out / "cfgd-linux.tar.gz"
        with tarfile.open(tpath, "w:gz") as tf:
            def add_file(path, arc, mode=None):
                ti = tf.gettarinfo(str(path), arcname=arc)
                ti.uid = ti.gid = 0
                ti.uname = ti.gname = "root"
                if mode is not None:
                    ti.mode = mode
                with open(path, "rb") as fh:
                    tf.addfile(ti, fh)
            add_file(cfgd_linux, "cfgd", 0o755)
            for sub in ("web", "profiles", "scripts"):
                base = ROOT / "cfgd" / sub
                for p in sorted(base.rglob("*")):
                    if p.is_dir() or "__pycache__" in p.parts or p.suffix in (".pyc", ".log"):
                        continue
                    add_file(p, str(Path(sub) / p.relative_to(base)).replace("\\", "/"), 0o644)
            if (ROOT / "cfgd" / "README.md").exists():
                add_file(ROOT / "cfgd" / "README.md", "README.md", 0o644)
        artifacts.append(("cfgd-linux.tar.gz", tpath))
    else:
        log("WARN: cfgd/cfgd not built; cfgd-linux.tar.gz skipped")

    tools_zip = out / "jet75-tools.zip"
    with zipfile.ZipFile(tools_zip, "w", zipfile.ZIP_DEFLATED) as zf:
        for p in sorted(HERE.iterdir()):
            if p.is_file() and p.suffix in (".py", ".md"):
                zf.write(p, "tools/" + p.name)
        if pub_src.exists():
            zf.write(pub_src, "docs/release-signing-key.pub")
    artifacts.append(("jet75-tools.zip", tools_zip))

    # Notes need artifact hashes; compute preliminary artifact list first.
    prelim = [(name, path.stat().st_size, sha256_file(path)) for name, path in artifacts]
    notes_body = ""
    if args.notes_file:
        notes_body = Path(args.notes_file).read_text(encoding="utf-8")
    else:
        notes_body = extract_unreleased_notes(version)
    notes_path = out / "RELEASE_NOTES.md"
    notes_path.write_text(make_release_notes(version, commit, date_str, notes_body, prelim), encoding="utf-8")
    artifacts.append(("RELEASE_NOTES.md", notes_path))

    art_list = []
    for name, path in sorted(artifacts):
        art_list.append({"name": name, "size": path.stat().st_size, "sha256": sha256_file(path)})

    manifest = {
        "schema": 1,
        "project": "mchouse-jet75-firmware",
        "version": version,
        "commit": commit,
        "commit_short": short,
        "dirty": dirty,
        "built_utc": date_str,
        "artifacts": art_list,
        "checksums_file": "SHA256SUMS",
        "signing": {
            "algorithm": "ed25519" if SigningKey is not None else None,
            "public_key": pub_hex,
            "public_key_file": "docs/release-signing-key.pub",
            "signature_file": "SHA256SUMS.sig" if SigningKey is not None else None,
        },
    }
    manifest_path = out / "release-manifest.json"
    manifest_path.write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    sums_files = sorted([p for p in out.iterdir() if p.is_file() and p.name not in ("SHA256SUMS", "SHA256SUMS.sig")],
                        key=lambda p: p.name)
    sums_text = "".join("%s  %s\n" % (sha256_file(p), p.name) for p in sums_files)
    sums_path = out / "SHA256SUMS"
    sums_path.write_text(sums_text, encoding="utf-8")

    sig_path = out / "SHA256SUMS.sig"
    if SigningKey is not None:
        sig = SigningKey.sign(sums_path.read_bytes()).signature
        sig_path.write_text(sig.hex() + "\n", encoding="utf-8")
    elif sig_path.exists():
        sig_path.unlink()

    if dirty and not args.allow_dirty:
        raise SystemExit("git worktree is dirty (commit changes or pass --allow-dirty to build anyway)")
    log("release %s -> %s (%d artifacts, commit %s, signed=%s)"
        % (version, out, len(art_list), short, SigningKey is not None))
    for a in art_list:
        log("  %-24s %9d  %s" % (a["name"], a["size"], a["sha256"][:16] + "…"))
    return 0


def cmd_verify(args):
    VerifyKey = need_nacl()[1]
    d = Path(args.dir).resolve()
    if args.public_key:
        pub_path = Path(args.public_key)
    elif (d / "docs" / "release-signing-key.pub").exists():
        pub_path = d / "docs" / "release-signing-key.pub"
    else:
        pub_path = DEFAULT_PUBKEY
    if not pub_path.exists():
        raise SystemExit("public key file not found: %s (copy docs/release-signing-key.pub into the bundle or pass --public-key)" % pub_path)
    if not (d / "SHA256SUMS").exists():
        raise SystemExit("%s: missing SHA256SUMS" % d)
    pub_hex = load_public_key(pub_path).hex()
    sig_path = d / "SHA256SUMS.sig"
    if not sig_path.exists():
        raise SystemExit("%s: missing SHA256SUMS.sig (unsigned bundle)" % d)
    sig_hex = sig_path.read_text(encoding="utf-8").strip()
    if not re.fullmatch(r"[0-9a-fA-F]{128}", sig_hex):
        raise SystemExit("%s: SHA256SUMS.sig must be 128 hex chars" % sig_path)
    sums_bytes = (d / "SHA256SUMS").read_bytes()
    try:
        VerifyKey(bytes.fromhex(pub_hex)).verify(sums_bytes, bytes.fromhex(sig_hex))
    except Exception:
        raise SystemExit("SIGNATURE FAILED: SHA256SUMS.sig does not match %s" % pub_path)
    log("signature OK (ed25519 %s…)" % pub_hex[:16])
    entries = {}
    for line in sums_bytes.decode("utf-8").splitlines():
        if not line.strip():
            continue
        m = re.match(r"^([0-9a-f]{64})  (.+)$", line)
        if not m:
            raise SystemExit("bad SHA256SUMS line: %r" % line)
        name = m.group(2)
        if name.startswith("/") or name.startswith("\\") or ".." in Path(name).parts or "\\" in name:
            raise SystemExit("unsafe path in SHA256SUMS: %r" % name)
        if name in entries:
            raise SystemExit("duplicate entry in SHA256SUMS: %s" % name)
        entries[name] = m.group(1)
    for name, expected in entries.items():
        p = (d / name).resolve()
        try:
            p.relative_to(d)
        except Exception:
            raise SystemExit("artifact path escapes bundle: %s" % name)
        if not p.exists():
            raise SystemExit("missing artifact listed in SHA256SUMS: %s" % name)
        got = sha256_file(p)
        if got != expected:
            raise SystemExit("CHECKSUM FAILED: %s (expected %s, got %s)" % (name, expected, got))
    log("checksums OK (%d files)" % len(entries))
    manifest_path = d / "release-manifest.json"
    if not manifest_path.exists():
        raise SystemExit("%s: missing release-manifest.json" % d)
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    signing = manifest.get("signing", {})
    if signing.get("algorithm") != "ed25519" or        str(signing.get("public_key", "")).lower() != pub_hex.lower():
        raise SystemExit("manifest signing key/algorithm does not match %s" % pub_path)
    for a in manifest.get("artifacts", []):
        if entries.get(a["name"]) != a["sha256"]:
            raise SystemExit("manifest mismatch for %s" % a["name"])
    if set(entries) - {"release-manifest.json"} != set(a["name"] for a in manifest.get("artifacts", [])):
        raise SystemExit("manifest artifact list differs from SHA256SUMS")
    allowed_extra = {"SHA256SUMS", "SHA256SUMS.sig", "release-manifest.json"}
    actual = {p.relative_to(d).as_posix() for p in d.rglob("*") if p.is_file()}
    unexpected = sorted(actual - set(entries) - allowed_extra)
    if unexpected:
        raise SystemExit("unexpected file(s) in bundle: %s" % ", ".join(unexpected[:8]))
    log("manifest OK: version=%s commit=%s artifacts=%d"
        % (manifest.get("version"), manifest.get("commit_short"), len(manifest.get("artifacts", []))))
    log("VERIFIED %s" % d)
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    kg = sub.add_parser("keygen", help="generate an Ed25519 release signing key pair")
    kg.add_argument("--private-key", required=True, help="seed file to write (keep outside repo!)")
    kg.add_argument("--public-key", default=str(DEFAULT_PUBKEY), help="public key JSON to write")
    kg.add_argument("--force", action="store_true")
    kg.set_defaults(func=cmd_keygen)

    b = sub.add_parser("build", help="collect/package artifacts, notes, manifest and sign")
    b.add_argument("--out", required=True, help="output directory")
    b.add_argument("--version", help="release version label (default: git describe --tags --always)")
    b.add_argument("--private-key", help="Ed25519 seed file (or RELEASE_SIGNING_KEY env)")
    b.add_argument("--public-key", default=str(DEFAULT_PUBKEY), help="committed public key JSON")
    b.add_argument("--notes-file", help="override release notes body (default: CHANGELOG Unreleased)")
    b.add_argument("--no-sign", action="store_true", help="unsigned dry run")
    b.add_argument("--allow-dirty", action="store_true")
    b.add_argument("--force", action="store_true", help="overwrite non-empty output directory")
    b.set_defaults(func=cmd_build)

    v = sub.add_parser("verify", help="verify signature, checksums and manifest of a bundle")
    v.add_argument("--dir", required=True, help="release bundle directory")
    v.add_argument("--public-key", help="public key JSON (default: docs/release-signing-key.pub)")
    v.set_defaults(func=cmd_verify)

    args = ap.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
