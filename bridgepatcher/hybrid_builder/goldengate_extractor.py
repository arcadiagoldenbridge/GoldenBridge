#!/usr/bin/env python3
"""Build the experimental Golden Gate userland payload and Tahoe Intel donors.

This stages the two independently sourced parts used by the experimental
hybrid work. It does not claim that a GoldenBridge/T2 bootable installer has
been assembled; EFI and hardware-specific root patches still need a Golden
Gate image recipe and target validation.
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
HAO_RUNTIME = ROOT / "third_party/hao-runtime"
HAO_PATCHER = ROOT / "third_party/hao-patcher"
DEFAULT_USERSPACE = ROOT / "store/artifacts/golden-gate-userspace-26B131-20261111-233e85a09887/payload"
DEFAULT_INSTALLER = ROOT / "store/installers/25G342/InstallAssistant.pkg"
DEFAULT_KDK = ROOT / "store/inputs/kdk-25G342/Kernel_Debug_Kit_26.7.3_build_25G342.dmg"
DEFAULT_OUT = ROOT / "store/artifacts/goldenbridge-hybrid-build"


def run(command: list[str]) -> None:
    print("+", " ".join(map(str, command)), flush=True)
    subprocess.run(command, cwd=ROOT, check=True)


def mount(image: Path, mountpoint: Path) -> None:
    mountpoint.mkdir(parents=True, exist_ok=True)
    run(["hdiutil", "attach", "-readonly", "-nobrowse", "-mountpoint", str(mountpoint), str(image)])


def detach(mountpoint: Path) -> None:
    subprocess.run(["hdiutil", "detach", str(mountpoint)], check=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--userspace", type=Path, default=DEFAULT_USERSPACE,
                        help="unpacked Golden Gate IPSW payload directory")
    parser.add_argument("--installer", type=Path, default=DEFAULT_INSTALLER,
                        help="Tahoe InstallAssistant.pkg")
    parser.add_argument("--kdk", type=Path, default=DEFAULT_KDK, help="matching Tahoe Kernel Debug Kit")
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT, help="output directory (must not exist)")
    args = parser.parse_args()
    userspace = args.userspace.resolve()
    installer = args.installer.resolve()
    kdk = args.kdk.resolve()
    out = args.out.resolve()
    for path in (userspace / "filesystem.dmg", userspace / "os.dmg", userspace / "app.dmg",
                 userspace / "rosetta.dmg", installer, kdk):
        if not path.is_file():
            parser.error(f"required local input is missing: {path}")
    if out.exists():
        parser.error(f"output already exists: {out} (choose a new --out path)")
    if not (HAO_RUNTIME / "tools/hao-image-payload").is_file():
        parser.error(f"vendored hao-runtime source missing: {HAO_RUNTIME}")

    out.mkdir(parents=True)
    mounts: list[Path] = []
    try:
        with tempfile.TemporaryDirectory(prefix="goldenbridge-golden-") as temp:
            temp_root = Path(temp)
            system, os_cryptex, app_cryptex, rosetta = (temp_root / name for name in
                                                        ("system", "os", "app", "rosetta"))
            for image, point in ((userspace / "filesystem.dmg", system), (userspace / "os.dmg", os_cryptex),
                                 (userspace / "app.dmg", app_cryptex), (userspace / "rosetta.dmg", rosetta)):
                mount(image, point)
                mounts.append(point)
            runtime = out / "runtime-payload"
            run([str(HAO_RUNTIME / "tools/hao-image-payload"), "--source", str(HAO_RUNTIME),
                 "--x86-cache", str(rosetta / "System/Library/dyld"),
                 "--cryptex", f"OS={os_cryptex}", "--cryptex", f"App={app_cryptex}",
                 str(runtime), str(system)])
    finally:
        for point in reversed(mounts):
            detach(point)

    requirements = HAO_PATCHER / "release/host-tools/tahoe-donors/recipes/intel-donors.json"
    hybrid_requirements = out / "tahoe-hybrid-requirements.json"
    recipe = json.loads(requirements.read_text())
    kernel_path = "System/Library/Kernels/kernel"
    if kernel_path not in recipe["system_roots"]:
        recipe["system_roots"].append(kernel_path)
    recipe["boot_layout"] = str((requirements.parent / recipe["boot_layout"]).resolve())
    hybrid_requirements.write_text(json.dumps(recipe, indent=2) + "\n")
    donors = out / "tahoe-intel-donors"
    run(["python3.14", "-I", str(HAO_PATCHER / "release/unpack/donor-inputs"), str(installer), str(donors),
         "--requirements", str(hybrid_requirements), "--kdk", str(kdk)])
    kernel_found = (donors / "tree" / kernel_path).is_file()
    ext_dir = donors / "tree" / "System/Library/Extensions"
    kext_binaries = 0
    if ext_dir.is_dir():
        for exe in ext_dir.rglob("Contents/MacOS/*"):
            if exe.is_file() and exe.parent.parent.parent.name.endswith(".kext"):
                kext_binaries += 1
    boot_kc = donors / "tree" / "System/Library/KernelCollections/BootKernelExtensions.kc"
    collections_report = None
    if kernel_found:
        kc_out = out / "kernel-collections"
        run(["python3", str(ROOT / "bridgepatcher/hybrid_builder/kc_builder.py"),
             "--donors", str(donors), "--out", str(kc_out)])
        collections_report = json.loads((kc_out / "report.json").read_text())
    report = {
        "build_type": "experimental-hybrid-inputs-only",
        "golden_gate_build": "26B131",
        "tahoe_kdk": kdk.name,
        "runtime_payload": str(runtime.relative_to(ROOT)),
        "tahoe_donors": str(donors.relative_to(ROOT)),
        "bootable_installer": False,
        "tahoe_kernel_found": kernel_found,
        "kext_binaries_in_donor_tree": kext_binaries,
        "tahoe_boot_kernel_collection": str(boot_kc.relative_to(ROOT)) if boot_kc.is_file() else None,
        "kext_storage_note": (
            "Tahoe stores Apple kext executables inside its prelinked KernelCollection; "
            "System/Library/Extensions in the installer system volume carries metadata and resources only. "
            "The complete BootKernelExtensions.kc from the donor tree provides the real x86_64 kext set."
        ),
        "kernel_collections": collections_report.get("outputs") if collections_report else None,
        "reason": "This stages the Tahoe kernel, full donor tree and validated BootKernelExtensions.kc, but does not yet compose the Golden Gate system and EFI into a bootable installable image.",
    }
    (out / "staging.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
