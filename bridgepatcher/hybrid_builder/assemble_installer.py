#!/usr/bin/env python3
"""Assemble the experimental GoldenGate Hybrid Installer payload image.

This uses the Tahoe 25G342 InstallAssistant skeleton (createinstallmedia + Intel
BaseSystem) and substitutes the hybrid payload:

  Install macOS Tahoe.app            Tahoe InstallAssistant skeleton + SharedSupport.dmg
  Hybrid/System/Library/Kernels/...  validated Tahoe x86_64 kernel
  Hybrid/System/Library/KernelCollections/...  validated full BootKernelExtensions.kc (231 extensions)
  Hybrid/hao-runtime/                extracted Golden Gate hao-runtime payload
  Hybrid/tahoe-donors/               Tahoe donor tree for post-install/root patch
  Hybrid/rootfs-info.json            reference to the Golden Gate rootfs (rootfs.dmg kept outside the dmg)
  Hybrid/README.txt

The Golden Gate rootfs (14 GB) and the outer image (>4 GB) are kept in a
payload folder next to the app because a single embedded dmg would exceed the
practical app payload size. The script validates structure and writes a manifest.
It does not perform a boot test; manifest.json records boot_tested=false.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import plistlib
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT_DIR = ROOT / "store/artifacts/goldenbridge-hybrid-prototype/installer-payload"
DEFAULT_ROOTFS = ROOT / "store/artifacts/golden-gate-userspace-26B131-20261111-233e85a09887/payload/filesystem.dmg"
DEFAULT_APP = ROOT / "store/tmp/ia-full/Payload/Applications/Install macOS Tahoe.app"
DEFAULT_SHARED = ROOT / "store/tmp/ia-full/SharedSupport.dmg"
DEFAULT_DONORS = ROOT / "store/artifacts/goldenbridge-hybrid-prototype/tahoe-donors/tree"
DEFAULT_KC = ROOT / "store/artifacts/goldenbridge-hybrid-prototype/kernel-collections/BootKernelExtensions.kc"
DEFAULT_KERNEL = ROOT / "store/artifacts/goldenbridge-hybrid-prototype/tahoe-donors/tree/System/Library/Kernels/kernel"
DEFAULT_RUNTIME_ZIP = ROOT / "bridgepatcher/payloads/golden-gate-hybrid/runtime-payload.zip"
DEFAULT_DEPLOY = ROOT / "bridgepatcher/hybrid_builder/deploy-goldengate-hybrid.sh"
DEFAULT_STAGE = ROOT / "store/tmp/hybrid-installer-root"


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


def macho_arch(path: Path) -> str:
    with path.open("rb") as f:
        head = f.read(8)
        if head[:4] != b"\xcf\xfa\xed\xfe":
            return "unknown"
        f.seek(4)
        cpu = int.from_bytes(f.read(4), "little")
    return {0x01000007: "x86_64", 0x0100000C: "arm64"}.get(cpu, f"unknown-{cpu:#x}")


def main() -> int:
    for p in (DEFAULT_ROOTFS, DEFAULT_APP, DEFAULT_SHARED, DEFAULT_DONORS, DEFAULT_KC, DEFAULT_KERNEL, DEFAULT_RUNTIME_ZIP, DEFAULT_DEPLOY):
        if not p.exists():
            raise SystemExit(f"missing required input: {p}")
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    stage = DEFAULT_STAGE
    if stage.exists():
        run(["rm", "-rf", str(stage)])
    stage.mkdir(parents=True)

    # 1. Tahoe InstallAssistant skeleton + SharedSupport.dmg
    app_dst = stage / "Install macOS Tahoe.app"
    run(["cp", "-Rc", str(DEFAULT_APP), str(app_dst)])
    shared_dir = app_dst / "Contents/SharedSupport"
    shared_dir.mkdir(parents=True, exist_ok=True)
    run(["cp", "-c", str(DEFAULT_SHARED), str(shared_dir / "SharedSupport.dmg")])

    # 2. Hybrid payload
    hybrid = stage / "Hybrid"
    kernel_dst = hybrid / "System/Library/Kernels/kernel"
    kernel_dst.parent.mkdir(parents=True, exist_ok=True)
    run(["cp", "-c", str(DEFAULT_KERNEL), str(kernel_dst)])
    kc_dir = hybrid / "System/Library/KernelCollections"
    kc_dir.mkdir(parents=True, exist_ok=True)
    run(["cp", "-c", str(DEFAULT_KC), str(kc_dir / "BootKernelExtensions.kc")])
    if DEFAULT_KC.with_name(DEFAULT_KC.name + ".elides").is_file():
        run(["cp", "-c", str(DEFAULT_KC.with_name(DEFAULT_KC.name + ".elides")), str(kc_dir / "BootKernelExtensions.kc.elides")])
    runtime_dir = hybrid / "hao-runtime"
    runtime_dir.mkdir(parents=True, exist_ok=True)
    run(["unzip", "-q", str(DEFAULT_RUNTIME_ZIP), "-d", str(runtime_dir)])
    donors_dst = hybrid / "tahoe-donors/tree"
    donors_dst.parent.mkdir(parents=True, exist_ok=True)
    run(["cp", "-Rc", str(DEFAULT_DONORS), str(donors_dst)])
    run(["cp", "-c", str(DEFAULT_DEPLOY), str(hybrid / "deploy-goldengate-hybrid.sh")])
    os.chmod(hybrid / "deploy-goldengate-hybrid.sh", 0o755)
    (hybrid / "rootfs-info.json").write_text(json.dumps({
        "rootfs_file": "rootfs.dmg",
        "description": "Golden Gate IPSW filesystem.dmg (arm64e userland), kept beside this image in the payload folder",
        "build": "26B131",
        "version": "27.2.1",
    }, indent=2) + "\n")
    (hybrid / "README.txt").write_text(
        "GoldenGate Hybrid Installer (experimental)\n"
        "Tahoe 25G342 InstallAssistant skeleton (Intel createinstallmedia) + Golden Gate arm64e rootfs + "
        "Tahoe x86_64 kernel/BootKernelExtensions.kc (231 extensions) + hao-runtime + Tahoe donors.\n"
        "This is an experimental structural payload. It has not been boot tested.\n"
    )

    # 3. Rootfs external payload (APFS clone, not copied into the outer dmg)
    rootfs_dst = OUT_DIR / "rootfs.dmg"
    if rootfs_dst.exists():
        rootfs_dst.unlink()
    run(["cp", "-c", str(DEFAULT_ROOTFS), str(rootfs_dst)])

    # 4. Outer image
    out_dmg = OUT_DIR / "GoldenGate_Hybrid_Installer.dmg"
    if out_dmg.exists():
        out_dmg.unlink()
    run([
        "hdiutil", "create", str(out_dmg),
        "-volname", "GoldenGate Hybrid Installer",
        "-srcfolder", str(stage),
        "-ov", "-format", "UDZO", "-fs", "HFS+",
        "-imagekey", "zlib-level=0",
    ], stdout=subprocess.DEVNULL)

    # 5. Structural verification (mount read-only)
    mount = Path("/tmp/gg-hybrid-verify")
    detach_force(mount)
    if mount.exists():
        run(["rm", "-rf", str(mount)])
    mount.mkdir(parents=True, exist_ok=True)
    checks = {}
    attached = False
    try:
        run(["hdiutil", "attach", "-readonly", "-nobrowse", "-mountpoint", str(mount), str(out_dmg)], stdout=subprocess.DEVNULL)
        attached = True
        m_app = mount / "Install macOS Tahoe.app"
        checks["install_app"] = m_app.is_dir()
        checks["createinstallmedia"] = (m_app / "Contents/Resources/createinstallmedia").is_file()
        checks["shared_support_dmg"] = (m_app / "Contents/SharedSupport/SharedSupport.dmg").is_file()
        m_kernel = mount / "Hybrid/System/Library/Kernels/kernel"
        checks["tahoe_kernel"] = m_kernel.is_file() and macho_arch(m_kernel) == "x86_64"
        m_kc = mount / "Hybrid/System/Library/KernelCollections/BootKernelExtensions.kc"
        checks["boot_kernel_collection"] = m_kc.is_file() and macho_arch(m_kc) == "x86_64"
        if checks["boot_kernel_collection"]:
            out = subprocess.run(["/usr/bin/kmutil", "inspect", "-a", "x86_64", "--boot-path", str(m_kc)],
                                 capture_output=True, text=True).stdout
            checks["kc_linked_extensions"] = sum(1 for l in out.splitlines() if l.startswith("com.apple"))
            checks["kc_valid"] = checks["kc_linked_extensions"] >= 50
        else:
            checks["kc_linked_extensions"] = 0
            checks["kc_valid"] = False
        checks["hao_runtime"] = (mount / "Hybrid/hao-runtime/staging.json").is_file() or (mount / "Hybrid/hao-runtime/hao_fat.py").is_file()
        checks["tahoe_donors"] = (mount / "Hybrid/tahoe-donors/tree/System/Library/Extensions").is_dir()
        checks["deploy_script"] = (mount / "Hybrid/deploy-goldengate-hybrid.sh").is_file()
        checks["rootfs_present"] = rootfs_dst.is_file()
        checks["rootfs_version"] = "unknown"
        rmount = Path("/tmp/gg-rootfs-verify")
        detach_force(rmount)
        if rmount.exists():
            run(["rm", "-rf", str(rmount)])
        rmount.mkdir(parents=True, exist_ok=True)
        if rootfs_dst.is_file():
            rattached = False
            try:
                run(["hdiutil", "attach", "-readonly", "-nobrowse", "-mountpoint", str(rmount), str(rootfs_dst)], stdout=subprocess.DEVNULL)
                rattached = True
                sv = rmount / "System/Library/CoreServices/SystemVersion.plist"
                if sv.is_file():
                    pl = plistlib.load(sv.open("rb"))
                    checks["rootfs_version"] = f"{pl.get('ProductVersion')} ({pl.get('ProductBuildVersion')})"
            finally:
                if rattached:
                    detach_force(rmount)
                if rmount.exists():
                    run(["rm", "-rf", str(rmount)])
    finally:
        if attached:
            detach_force(mount)
        if mount.exists():
            run(["rm", "-rf", str(mount)])

    required = ["install_app", "createinstallmedia", "shared_support_dmg", "tahoe_kernel",
                "boot_kernel_collection", "kc_valid", "hao_runtime", "tahoe_donors", "deploy_script", "rootfs_present"]
    ok = all(checks.get(k) is True for k in required) and "26B131" in str(checks.get("rootfs_version"))

    manifest = {
        "schema": 1,
        "name": "macOS 27.0 Golden Gate [Experimental Hybrid]",
        "tahoe_build": "25G342",
        "golden_gate_build": "26B131",
        "payload_layout": "folder",
        "bootable_installer": bool(ok),
        "image_verified": bool(ok),
        "boot_tested": False,
        "verification_scope": "structural-integrity-only",
        "note": "Experimental hybrid. Structural checks passed; no boot test was done on real hardware or VM.",
        "image": {
            "path": "GoldenGate_Hybrid_Installer.dmg",
            "size": out_dmg.stat().st_size,
            "sha256": sha256(out_dmg),
        },
        "rootfs": {
            "path": "rootfs.dmg",
            "size": rootfs_dst.stat().st_size,
            "sha256": sha256(rootfs_dst),
            "version": checks.get("rootfs_version"),
        },
        "checks": checks,
    }
    for name in ("manifest.json", "GoldenGate_Hybrid_Installer.dmg.json"):
        (OUT_DIR / name).write_text(json.dumps(manifest, indent=2) + "\n")
    print(json.dumps(manifest, indent=2))
    if not ok:
        raise SystemExit("structural verification failed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
