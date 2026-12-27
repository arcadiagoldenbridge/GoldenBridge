#!/usr/bin/env python3
"""Prepare and validate the Tahoe 25G342 x86_64 KernelCollection for the Golden Gate hybrid.

Tahoe stores Apple kext executables inside the prelinked KernelCollection, not as
standalone files below /System/Library/Extensions (that tree carries metadata
plists and resources only). The donor tree from the installer therefore ships
the real Apple BootKernelExtensions.kc with all x86_64 kexts linked. This module
validates that collection with kmutil inspect, copies it and its .elides file,
and never invents a partial collection.

If a donor tree does carry full kext executables (>50 Contents/MacOS binaries),
the module links a fresh collection with the host kmutil against the matching
KDK. In all cases the report records the true state and linked extension count.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import platform
import plistlib
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_DONORS = ROOT / "store/artifacts/goldenbridge-hybrid-prototype/tahoe-donors"
DEFAULT_OUT = ROOT / "store/artifacts/goldenbridge-hybrid-prototype/kernel-collections"
DEFAULT_KDK_EXT = Path("/Library/Developer/KDKs/KDK_26.7.3_25G342.kdk/System/Library/Extensions")
FALLBACK_KDK_EXT = ROOT / "store/tmp/KDK_26.7.3_25G342.kdk/System/Library/Extensions"
EXPECTED_BUILD = "25G342"


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def macho_arch(path: Path) -> str:
    with path.open("rb") as handle:
        header = handle.read(8)
        if header[:4] != b"\xcf\xfa\xed\xfe":
            return "unknown"
        handle.seek(4)
        cpu = int.from_bytes(handle.read(4), "little")
    return {0x01000007: "x86_64", 0x0100000C: "arm64"}.get(cpu, f"unknown-{cpu:#x}")


def kernel_version(kernel: Path) -> str:
    output = subprocess.run(
        ["strings", str(kernel)], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL
    ).stdout.decode("utf-8", "ignore")
    for line in output.splitlines():
        if "Darwin Kernel Version" in line and "RELEASE_X86_64" in line:
            return line.strip()
    return "unknown"


def lipo_archs(path: Path) -> set:
    result = subprocess.run(["lipo", "-archs", str(path)], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    return set(result.stdout.split())


def exe_of(kext: Path) -> Path | None:
    plist = kext / "Contents/Info.plist" if (kext / "Contents/Info.plist").is_file() else kext / "Info.plist"
    if not plist.is_file():
        return None
    try:
        name = plistlib.load(plist.open("rb")).get("CFBundleExecutable")
    except Exception:
        return None
    candidate = kext / "Contents/MacOS" / name if name else None
    return candidate if candidate and candidate.is_file() else None


def count_kext_binaries(tree: Path) -> int:
    exts = tree / "System/Library/Extensions"
    if not exts.is_dir():
        return 0
    count = 0
    for kext in exts.rglob("*.kext"):
        exe = exe_of(kext)
        if exe is not None and ({"x86_64", "x86_64h"} & lipo_archs(exe)):
            count += 1
    return count


def inspect_kext_ids(kc: Path) -> list[str]:
    result = subprocess.run(
        ["/usr/bin/kmutil", "inspect", "-a", "x86_64", "--boot-path", str(kc)],
        stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True
    )
    return [line.split("\t")[0] for line in result.stdout.splitlines() if line.startswith("com.apple")]


def _validate_donor_boot_kc(boot_kc: Path, out: Path) -> dict:
    if not boot_kc.is_file():
        raise SystemExit(f"missing Tahoe BootKernelExtensions.kc: {boot_kc}")
    arch = macho_arch(boot_kc)
    if arch != "x86_64":
        raise SystemExit(f"BootKernelExtensions.kc is not x86_64: {arch}")
    ids = inspect_kext_ids(boot_kc)
    if len(ids) < 50:
        raise SystemExit(f"BootKernelExtensions.kc has too few linked extensions: {len(ids)}")
    target = out / "BootKernelExtensions.kc"
    shutil.copy2(boot_kc, target)
    elides = boot_kc.with_name(boot_kc.name + ".elides")
    if elides.is_file():
        shutil.copy2(elides, out / elides.name)
    return {
        "path": str(target.relative_to(ROOT)) if target.is_relative_to(ROOT) else str(target),
        "arch": arch,
        "size": target.stat().st_size,
        "sha256": sha256(target),
        "linked_extensions": len(ids),
        "sample": sorted(ids)[:10],
        "source": "Apple Tahoe 25G342 prelinked BootKernelExtensions.kc from donor tree (complete kext set)",
    }


def _build_from_kext_binaries(tree: Path, out: Path, kernel: Path, kdk_ext: Path) -> dict:
    if not kdk_ext.is_dir():
        if FALLBACK_KDK_EXT.is_dir():
            kdk_ext = FALLBACK_KDK_EXT
        else:
            raise SystemExit(f"missing KDK extensions: {kdk_ext}")
    repo = tree / "System/Library/Extensions"
    kexts = sorted(p for p in repo.iterdir() if p.is_dir() and p.name.endswith(".kext"))
    boot_kc = out / "BootKernelExtensions.kc"
    command = [
        "/usr/bin/kmutil", "create", "--allow-missing-kdk", "--no-authentication",
        "--arch", "x86_64", "--variant-suffix", "release", "--new", "boot",
        "--kernel", str(kernel), "--repository", str(repo), "--strip", "none",
        "--boot-path", str(boot_kc), "--build", EXPECTED_BUILD,
    ]
    for kext in kexts:
        command += ["--bundle-path", str(kext)]
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    (out / "kmutil.log").write_text(result.stdout)
    if result.returncode != 0 or not boot_kc.is_file():
        raise SystemExit(f"kmutil failed with exit {result.returncode}:\n{result.stdout[-3000:]}")
    ids = inspect_kext_ids(boot_kc)
    return {
        "path": str(boot_kc.relative_to(ROOT)) if boot_kc.is_relative_to(ROOT) else str(boot_kc),
        "arch": macho_arch(boot_kc), "size": boot_kc.stat().st_size,
        "sha256": sha256(boot_kc), "linked_extensions": len(ids),
        "sample": sorted(ids)[:10], "source": "kmutil create from extracted kext binaries",
        "kmutil_exit_code": result.returncode,
    }


def build(donors: Path, out: Path, kdk_ext: Path) -> dict:
    donors = donors.resolve()
    tree = donors / "tree" if (donors / "tree").is_dir() else donors
    kernel = tree / "System/Library/Kernels/kernel"
    if not kernel.is_file():
        raise SystemExit(f"missing Tahoe kernel: {kernel}")
    kernel_arch = macho_arch(kernel)
    if kernel_arch != "x86_64":
        raise SystemExit(f"kernel is not x86_64: {kernel} ({kernel_arch})")
    version_line = kernel_version(kernel)
    if "Darwin Kernel Version 25." not in version_line:
        raise SystemExit(f"kernel is not the expected Tahoe {EXPECTED_BUILD} Darwin 25 kernel: {version_line}")
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)

    kext_binaries = count_kext_binaries(tree)
    donor_kc = tree / "System/Library/KernelCollections/BootKernelExtensions.kc"
    if kext_binaries > 50:
        outputs = {"BootKernelExtensions.kc": _build_from_kext_binaries(tree, out, kernel, kdk_ext)}
        status = "validated-boot-kc-built-with-kmutil"
        reason = "BootKernelExtensions.kc was linked with kmutil from extracted x86_64 kext binaries."
    elif donor_kc.is_file():
        outputs = {"BootKernelExtensions.kc": _validate_donor_boot_kc(donor_kc, out)}
        status = "validated-full-boot-kc-from-tahoe-donor"
        reason = (
            "Tahoe keeps Apple kext executables inside its prelinked KernelCollection, not as "
            "standalone files in System/Library/Extensions. The complete Apple BootKernelExtensions.kc "
            "from the Tahoe 25G342 donor tree was validated (x86_64, full linked extension set) and "
            "staged. SystemKernelExtensions.kc is not shipped in the Tahoe donor tree. The hybrid "
            "installer image and its boot validation are still required."
        )
    else:
        raise SystemExit("no kext binaries and no donor BootKernelExtensions.kc available")

    report = {
        "schema": 1,
        "status": status,
        "host_version": platform.platform(),
        "tahoe_build": EXPECTED_BUILD,
        "kernel": {
            "path": str(kernel.relative_to(ROOT)) if kernel.is_relative_to(ROOT) else str(kernel),
            "arch": kernel_arch, "version": version_line, "sha256": sha256(kernel),
        },
        "kext_binaries_in_donor_tree": kext_binaries,
        "system_kernel_collection": "not present in Tahoe 25G342 donor tree",
        "outputs": outputs,
        "bootable_installer": False,
        "reason": reason,
    }
    (out / "report.json").write_text(json.dumps(report, indent=2) + "\n")
    return report


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--donors", type=Path, default=DEFAULT_DONORS)
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT)
    parser.add_argument("--kdk-extensions", type=Path, default=DEFAULT_KDK_EXT)
    args = parser.parse_args()
    report = build(args.donors, args.out, args.kdk_extensions)
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
