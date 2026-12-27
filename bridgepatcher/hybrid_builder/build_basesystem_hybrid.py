#!/usr/bin/env python3
"""Build a patched BaseSystem.dmg for the Golden Gate hybrid installer.

The patched BaseSystem replaces the Recovery "InstallAssistant" entry point with
our Golden Gate deployment launcher (the Apple binary is kept as
InstallAssistant.apple). It also stores a fallback copy of
deploy-goldengate-hybrid.sh in /usr/local/libexec/golden-gate-hybrid/.

Because the image is modified, the Apple BaseSystem.chunklist no longer matches.
A fresh unsigned CNKL chunklist is generated with the same format used by
hao-patcher (OpenCore with Misc->Security->DmgLoading=Any checks the chunk
hashes and accepts an unsigned chunklist).
"""

from __future__ import annotations

import hashlib
import json
import os
import plistlib
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_INPUT = ROOT / "store/artifacts/goldenbridge-hybrid-prototype/tahoe-donors/out/BaseSystem-x86_64.dmg"
DEFAULT_LAUNCHER_SRC = ROOT / "bridgepatcher/hybrid_builder/golden_gate_launcher.m"
DEFAULT_DEPLOY_SRC = ROOT / "bridgepatcher/hybrid_builder/deploy-goldengate-hybrid.sh"
DEFAULT_OUT_DIR = ROOT / "store/artifacts/goldenbridge-hybrid-prototype/GoldenBridge_GoldenGate_BaseSystem"
CHUNKLIST_PY = ROOT / "third_party/hao-patcher/release/stages/chunklist.py"


def run(cmd, **kw):
    print("+", " ".join(map(str, cmd)), flush=True)
    return subprocess.run(cmd, check=True, **kw)


def detach_force(target) -> None:
    subprocess.run(
        ["/usr/bin/hdiutil", "detach", "-force", str(target)],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
    )


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def compile_launcher(source: Path = DEFAULT_LAUNCHER_SRC, output: Path | None = None) -> Path:
    if output is None:
        output = Path(tempfile.mkdtemp(prefix="gg-launcher-")) / "golden_gate_launcher"
    output.parent.mkdir(parents=True, exist_ok=True)
    clang = shutil.which("clang") or "/usr/bin/clang"
    run([
        clang, "-fobjc-arc", "-arch", "x86_64", "-mmacosx-version-min=10.15",
        "-framework", "Cocoa", "-framework", "Foundation",
        "-o", str(output), str(source),
    ])
    os.chmod(output, 0o755)
    subprocess.run(["/usr/bin/codesign", "--force", "--sign", "-", str(output)], check=True)
    return output


def build_patched_basesystem(
    input_dmg: Path = DEFAULT_INPUT,
    output_dmg: Path = DEFAULT_OUT_DIR / "BaseSystem.dmg",
    output_chunklist: Path = DEFAULT_OUT_DIR / "BaseSystem.chunklist",
    launcher_bin: Path | None = None,
    deploy_src: Path = DEFAULT_DEPLOY_SRC,
) -> dict:
    """Patch BaseSystem.dmg with the deployment launcher and write an unsigned chunklist."""
    for p in (input_dmg, deploy_src, CHUNKLIST_PY):
        if not p.exists():
            raise SystemExit(f"missing required input: {p}")
    if launcher_bin is None:
        launcher_bin = compile_launcher()
    if not launcher_bin.is_file():
        raise SystemExit(f"missing launcher binary: {launcher_bin}")

    work = Path(tempfile.mkdtemp(prefix="gg-basesystem-build-"))
    rw_image = work / "BaseSystem-rw.dmg"
    mount = None
    mounts: list[str] = []
    devs: list[str] = []
    try:
        run(["/usr/bin/hdiutil", "convert", "-format", "UDRW", "-o", str(rw_image), str(input_dmg)], stdout=subprocess.DEVNULL)
        # BaseSystem is an APFS volume group (system + Preboot data). Without
        # -mountpoint hdiutil mounts both volumes; find the one that holds the app.
        attach = subprocess.run(
            ["/usr/bin/hdiutil", "attach", "-readwrite", "-nobrowse", "-plist", str(rw_image)],
            capture_output=True, text=True, check=True
        )
        info = plistlib.loads(attach.stdout.encode())
        for entity in info.get("system-entities", []):
            if entity.get("mount-point"):
                mounts.append(entity["mount-point"])
            if entity.get("dev-entry"):
                devs.append(entity["dev-entry"])
        for mp in mounts:
            candidate = Path(mp)
            if (candidate / "Install macOS Tahoe.app/Contents/MacOS").is_dir():
                mount = candidate
                break
        if mount is None:
            raise SystemExit("unexpected BaseSystem layout: Install macOS Tahoe.app not found on any mounted volume")

        # 1. Replace InstallAssistant and InstallAssistant_springboard with the launcher.
        macos_dir = mount / "Install macOS Tahoe.app/Contents/MacOS"
        for name in ("InstallAssistant", "InstallAssistant_springboard"):
            target = macos_dir / name
            original = macos_dir / (name + ".apple")
            if target.exists() and not original.exists():
                target.rename(original)
            elif target.exists() and original.exists():
                target.unlink()
            shutil.copyfile(launcher_bin, target)
            os.chmod(target, 0o755)

        # 2. Embed the deployment script + marker.
        hybrid_lib = mount / "usr/local/libexec/golden-gate-hybrid"
        hybrid_lib.mkdir(parents=True, exist_ok=True)
        deploy_dst = hybrid_lib / "deploy-goldengate-hybrid.sh"
        shutil.copyfile(deploy_src, deploy_dst)
        os.chmod(deploy_dst, 0o755)
        manifest = {
            "name": "GoldenBridge Golden Gate Hybrid BaseSystem",
            "version": "27.2.1",
            "golden_gate_build": "26B131",
            "tahoe_build": "25G342",
            "entrypoint": "/Install macOS Tahoe.app/Contents/MacOS/InstallAssistant",
            "original_installer": "/Install macOS Tahoe.app/Contents/MacOS/InstallAssistant.apple",
            "deploy_script": str(deploy_dst.relative_to(mount)),
            "chunklist_signed": False,
            "boot_tested": False,
        }
        (hybrid_lib / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")

        # 3. Make the Recovery Springboard installer button use our entry point.
        util_path = mount / "System/Installation/CDIS/Recovery Springboard.app/Contents/Resources/Utilities.plist"
        if util_path.is_file():
            original_mode = util_path.stat().st_mode
            raw = util_path.read_bytes()
            fmt = plistlib.FMT_BINARY if raw.startswith(b"bplist") else plistlib.FMT_XML
            util = plistlib.loads(raw)
            for button in util.get("Buttons", []):
                if isinstance(button, dict) and button.get("IsInstallAssistant"):
                    button["Path"] = "/Install macOS Tahoe.app/Contents/MacOS/InstallAssistant"
                    button["Arguments"] = ["-RunInOSIEnv"]
                    button["TitleKey"] = "Deploy macOS 27 Golden Gate Hybrid"
                    button["DescriptionKey"] = "Deploy the GoldenBridge Golden Gate hybrid system to a target volume"
                    break
            util_path.write_bytes(plistlib.dumps(util, fmt=fmt))
            os.chmod(util_path, original_mode & 0o777)
    except Exception:
        shutil.rmtree(work, ignore_errors=True)
        raise
    finally:
        for mp in reversed(mounts):
            detach_force(mp)
        for dev in reversed(devs):
            detach_force(dev)
        detach_force(rw_image)

    output_dmg.parent.mkdir(parents=True, exist_ok=True)
    if output_dmg.exists():
        output_dmg.unlink()
    try:
        run([
            "/usr/bin/hdiutil", "convert", str(rw_image), "-format", "UDZO",
            "-imagekey", "zlib-level=6", "-o", str(output_dmg)
        ], stdout=subprocess.DEVNULL)
        run(["/usr/bin/hdiutil", "verify", str(output_dmg)], stdout=subprocess.DEVNULL)
        output_chunklist.parent.mkdir(parents=True, exist_ok=True)
        if output_chunklist.exists():
            output_chunklist.unlink()
        run([sys.executable, str(CHUNKLIST_PY), "create", str(output_dmg), str(output_chunklist)])
        verify = subprocess.run([sys.executable, str(CHUNKLIST_PY), "verify", str(output_dmg), str(output_chunklist)], capture_output=True, text=True)
        print(verify.stdout.strip(), flush=True)
        if verify.returncode != 0:
            raise SystemExit("generated BaseSystem.chunklist failed verification")
    finally:
        shutil.rmtree(work, ignore_errors=True)

    header = bytearray(output_chunklist.read_bytes()[:36])
    signature_method = header[10] if len(header) > 10 else 1
    return {
        "input": str(input_dmg),
        "output_dmg": str(output_dmg),
        "output_chunklist": str(output_chunklist),
        "dmg_size": output_dmg.stat().st_size,
        "dmg_sha256": sha256(output_dmg),
        "chunklist_size": output_chunklist.stat().st_size,
        "chunklist_sha256": sha256(output_chunklist),
        "chunklist_signature_method": signature_method,
        "chunklist_unsigned": signature_method == 0,
    }


def main() -> int:
    import argparse

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", type=Path, default=DEFAULT_INPUT)
    parser.add_argument("--output-dmg", type=Path, default=DEFAULT_OUT_DIR / "BaseSystem.dmg")
    parser.add_argument("--output-chunklist", type=Path, default=DEFAULT_OUT_DIR / "BaseSystem.chunklist")
    parser.add_argument("--deploy-script", type=Path, default=DEFAULT_DEPLOY_SRC)
    args = parser.parse_args()
    launcher = compile_launcher()
    result = build_patched_basesystem(
        input_dmg=args.input,
        output_dmg=args.output_dmg,
        output_chunklist=args.output_chunklist,
        launcher_bin=launcher,
        deploy_src=args.deploy_script,
    )
    print(json.dumps(result, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
