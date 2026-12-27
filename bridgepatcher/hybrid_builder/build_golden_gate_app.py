#!/usr/bin/env python3
"""Build the standalone experimental "Install macOS Golden Gate.app" bundle.

Structure
---------
Install macOS Golden Gate.app               Tahoe 25G342 InstallAssistant skeleton
  Contents/Info.plist                       CFBundleDisplayName/version 27.2.1
  Contents/Resources/createinstallmedia     genuine Apple tool (ad-hoc sealed with the app)
  Contents/Resources/golden_gate_postflash.sh   run by GoldenBridge after createinstallmedia
  Contents/SharedSupport/BaseSystem.dmg     patched Tahoe 25G342 x86_64 BaseSystem
  Contents/SharedSupport/BaseSystem.chunklist  unsigned chunklist for the patched BaseSystem
  Contents/SharedSupport/SharedSupport.dmg  Tahoe asset zip + Hybrid/ + SFR index

The patched BaseSystem replaces the Recovery InstallAssistant entry point with
our Golden Gate deployment launcher (the Apple binary is kept as
InstallAssistant.apple). At USB boot, the installer environment starts the
launcher and immediately offers deploy-goldengate-hybrid.sh instead of letting
Apple OSInstaller reject the modified SharedSupport.dmg. OpenCore must use
Misc->Security->DmgLoading=Any (set automatically in Golden Gate Hybrid Mode).

Inside SharedSupport.dmg
------------------------
  com_apple_MobileAsset_MacSoftwareUpdate/   Tahoe SFR index (XML + json)
      + goldengate-hybrid-*.json             Golden Gate SFR entries
  Hybrid/rootfs.dmg                          Golden Gate 27.2.1 (26B131) rootfs
  Hybrid/hao-runtime/                        extracted hao-runtime payload
  Hybrid/System/Library/Kernels/kernel       Tahoe x86_64 kernel
  Hybrid/System/Library/KernelCollections/BootKernelExtensions.kc (+ .elides)
  Hybrid/tahoe-donors/tree/                  Tahoe donor tree
  Hybrid/BaseSystem.dmg (+ chunklist)        patched BaseSystem copy
  Hybrid/deploy-goldengate-hybrid.sh         deployment script for the target disk
  Hybrid/rootfs-info.json, README.txt

The bundle is verified structurally only. No boot test is performed here.
"""

from __future__ import annotations

import base64
import hashlib
import json
import os
import plistlib
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_basesystem_hybrid import build_patched_basesystem, compile_launcher  # noqa: E402

TAHOE_APP = ROOT / "store/tmp/ia-full/Payload/Applications/Install macOS Tahoe.app"
TAHOE_SHARED = ROOT / "store/tmp/ia-full/SharedSupport.dmg"
GG_OUT = ROOT / "store/artifacts/Install macOS Golden Gate.app"
ROOTFS = ROOT / "store/artifacts/golden-gate-userspace-26B131-20261111-233e85a09887/payload/filesystem.dmg"
RUNTIME_ZIP = ROOT / "bridgepatcher/payloads/golden-gate-hybrid/runtime-payload.zip"
DONORS = ROOT / "store/artifacts/goldenbridge-hybrid-prototype/tahoe-donors/tree"
KERNEL = DONORS / "System/Library/Kernels/kernel"
KC = ROOT / "store/artifacts/goldenbridge-hybrid-prototype/kernel-collections/BootKernelExtensions.kc"
BASESYSTEM = ROOT / "store/artifacts/goldenbridge-hybrid-prototype/tahoe-donors/out/BaseSystem-x86_64.dmg"
CHUNKLIST = ROOT / "store/tmp/gg-basesystem/AssetData/Restore/BaseSystem.chunklist"
DEPLOY_SRC = ROOT / "bridgepatcher/hybrid_builder/deploy-goldengate-hybrid.sh"
POSTFLASH_SRC = ROOT / "bridgepatcher/hybrid_builder/golden_gate_postflash.sh"
LAUNCHER_SRC = ROOT / "bridgepatcher/hybrid_builder/golden_gate_launcher.m"
CHUNKLIST_PY = ROOT / "third_party/hao-patcher/release/stages/chunklist.py"
WORK = Path("/tmp/gg-app-build")
RW_IMAGE = WORK / "SharedSupport-rw.dmg"
MOUNT = WORK / "shared-support"
MANIFEST_OUT = ROOT / "store/artifacts/goldenbridge-hybrid-prototype/installer-app-manifest.json"


def run(cmd, **kw):
    print("+", " ".join(map(str, cmd)), flush=True)
    return subprocess.run(cmd, check=True, **kw)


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


def detach(path):
    subprocess.run(
        ["/usr/bin/hdiutil", "detach", "-force", str(path)],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
    )


def update_info_plist(app: Path) -> None:
    plist_path = app / "Contents/Info.plist"
    with plist_path.open("rb") as f:
        pl = plistlib.load(f)
    pl["CFBundleDisplayName"] = "Install macOS Golden Gate"
    pl["CFBundleName"] = "Install macOS Golden Gate"
    pl["CFBundleGetInfoString"] = "Install macOS Golden Gate (Experimental Hybrid), based on macOS 27.2.1 Golden Gate 26B131 and macOS Tahoe 25G342"
    pl["CFBundleShortVersionString"] = "27.2.1"
    pl["CFBundleVersion"] = "27.2.1"
    pl["CFBundleIdentifier"] = "com.goldenbridge.InstallAssistant.macOSGoldenGate"
    pl["LSHasLocalizedDisplayName"] = False
    with plist_path.open("wb") as f:
        plistlib.dump(pl, f)


def main() -> int:
    for p in (TAHOE_APP, TAHOE_SHARED, ROOTFS, RUNTIME_ZIP, DONORS, KERNEL, KC, BASESYSTEM, CHUNKLIST,
              DEPLOY_SRC, POSTFLASH_SRC, LAUNCHER_SRC, CHUNKLIST_PY):
        if not p.exists():
            raise SystemExit(f"missing required input: {p}")

    if WORK.exists():
        detach(MOUNT)
        detach(RW_IMAGE)
        run(["rm", "-rf", str(WORK)])
    WORK.mkdir(parents=True)

    # 1. Build the patched BaseSystem (deployment launcher + unsigned chunklist).
    launcher_bin = compile_launcher(LAUNCHER_SRC, WORK / "golden_gate_launcher")
    patched_bs_dmg = WORK / "BaseSystem.dmg"
    patched_bs_chunklist = WORK / "BaseSystem.chunklist"
    bs_info = build_patched_basesystem(
        input_dmg=BASESYSTEM,
        output_dmg=patched_bs_dmg,
        output_chunklist=patched_bs_chunklist,
        launcher_bin=launcher_bin,
        deploy_src=DEPLOY_SRC,
    )

    # 2. Assemble the app bundle skeleton.
    if GG_OUT.exists():
        run(["rm", "-rf", str(GG_OUT)])
    GG_OUT.parent.mkdir(parents=True, exist_ok=True)
    run(["cp", "-Rc", str(TAHOE_APP), str(GG_OUT)])
    shared_dst = GG_OUT / "Contents/SharedSupport"
    shared_dst.mkdir(parents=True, exist_ok=True)
    res_dst = GG_OUT / "Contents/Resources"
    run(["cp", "-c", str(patched_bs_dmg), str(shared_dst / "BaseSystem.dmg")])
    run(["cp", "-c", str(patched_bs_chunklist), str(shared_dst / "BaseSystem.chunklist")])
    run(["cp", "-c", str(POSTFLASH_SRC), str(res_dst / "golden_gate_postflash.sh")])
    os.chmod(res_dst / "golden_gate_postflash.sh", 0o755)
    update_info_plist(GG_OUT)

    # 3. Build SharedSupport.dmg read-write from the Tahoe image.
    run(["hdiutil", "convert", "-format", "UDRW", "-o", str(RW_IMAGE), str(TAHOE_SHARED)], stdout=subprocess.DEVNULL)
    run(["hdiutil", "resize", "-size", "48g", str(RW_IMAGE)], stdout=subprocess.DEVNULL)
    MOUNT.mkdir(parents=True)
    run(["hdiutil", "attach", "-readwrite", "-nobrowse", "-mountpoint", str(MOUNT), str(RW_IMAGE)], stdout=subprocess.DEVNULL)
    try:
        hybrid = MOUNT / "Hybrid"
        hybrid.mkdir(parents=True, exist_ok=True)

        # Hybrid payload
        run(["cp", "-c", str(ROOTFS), str(hybrid / "rootfs.dmg")])
        runtime_dir = hybrid / "hao-runtime"
        runtime_dir.mkdir(parents=True, exist_ok=True)
        run(["unzip", "-q", "-o", str(RUNTIME_ZIP), "-d", str(runtime_dir)])
        kernel_dst = hybrid / "System/Library/Kernels/kernel"
        kernel_dst.parent.mkdir(parents=True, exist_ok=True)
        run(["cp", "-c", str(KERNEL), str(kernel_dst)])
        kc_dir = hybrid / "System/Library/KernelCollections"
        kc_dir.mkdir(parents=True, exist_ok=True)
        run(["cp", "-c", str(KC), str(kc_dir / "BootKernelExtensions.kc")])
        if KC.with_name(KC.name + ".elides").is_file():
            run(["cp", "-c", str(KC.with_name(KC.name + ".elides")), str(kc_dir / "BootKernelExtensions.kc.elides")])
        donors_dst = hybrid / "tahoe-donors/tree"
        donors_dst.parent.mkdir(parents=True, exist_ok=True)
        run(["cp", "-Rc", str(DONORS), str(donors_dst)])
        run(["cp", "-c", str(patched_bs_dmg), str(hybrid / "BaseSystem.dmg")])
        run(["cp", "-c", str(patched_bs_chunklist), str(hybrid / "BaseSystem.chunklist")])
        run(["cp", "-c", str(DEPLOY_SRC), str(hybrid / "deploy-goldengate-hybrid.sh")])
        os.chmod(hybrid / "deploy-goldengate-hybrid.sh", 0o755)
        run(["cp", "-c", str(POSTFLASH_SRC), str(hybrid / "golden_gate_postflash.sh")])
        os.chmod(hybrid / "golden_gate_postflash.sh", 0o755)

        (hybrid / "rootfs-info.json").write_text(json.dumps({
            "rootfs_file": "Hybrid/rootfs.dmg",
            "description": "Golden Gate IPSW filesystem.dmg (arm64e userland) with hao-runtime, Tahoe x86_64 kernel/KC and donors",
            "version": "27.2.1",
            "build": "26B131",
            "tahoe_build": "25G342",
            "base_system": "Hybrid/BaseSystem.dmg",
            "deploy_script": "Hybrid/deploy-goldengate-hybrid.sh",
            "base_system_boot_hook": True,
            "base_system_chunklist_signed": False,
        }, indent=2) + "\n")
        (hybrid / "README.txt").write_text(
            "GoldenGate Hybrid Installer (experimental)\n"
            "Tahoe 25G342 InstallAssistant skeleton + patched BaseSystem (x86_64, BootKernelExtensions.kc 231 extensions, "
            "deployment launcher at boot) + Golden Gate 27.2.1 (26B131) rootfs + hao-runtime + Tahoe x86_64 kernel/KC + Tahoe donors.\n"
            "After createinstallmedia, run: sudo /Volumes/<USB>/GoldenGate_Hybrid/deploy-goldengate-hybrid.sh /Volumes/<target>\n"
            "Or boot the USB with OpenCore (DmgLoading=Any): the BaseSystem launcher offers the deployment immediately.\n"
            "Experimental and NOT boot tested.\n"
        )

        # SFR index: add Golden Gate hybrid assets to the MobileAsset index.
        sfr_dir = MOUNT / "com_apple_MobileAsset_MacSoftwareUpdate"
        hybrid_assets = {
            "rootfs.dmg": hybrid / "rootfs.dmg",
            "BaseSystem.dmg": hybrid / "BaseSystem.dmg",
            "System/Library/Kernels/kernel": hybrid / "System/Library/Kernels/kernel",
            "System/Library/KernelCollections/BootKernelExtensions.kc": hybrid / "System/Library/KernelCollections/BootKernelExtensions.kc",
            "deploy-goldengate-hybrid.sh": hybrid / "deploy-goldengate-hybrid.sh",
        }
        index_entries = []
        for rel, path in hybrid_assets.items():
            entry = {
                "AssetType": "com.apple.MobileAsset.MacSoftwareUpdate",
                "Build": "26B131",
                "OSVersion": "27.2.1",
                "SUProductSystemName": "macOS",
                "SUDocumentationID": "GoldenGateHybridExperimental",
                "SUPublisher": "GoldenBridge Experimental",
                "ContainsSFRContent": True,
                "InstallationSize": str(path.stat().st_size),
                "_DownloadSize": path.stat().st_size,
                "_UnarchivedSize": path.stat().st_size,
                "_MeasurementAlgorithm": "SHA-256",
                "_Measurement-SHA256": base64.b64encode(bytes.fromhex(sha256(path))).decode(),
                "__RelativePath": f"Hybrid/{rel}",
                "__CanUseLocalCacheServer": True,
            }
            index_entries.append(entry)
            name = "goldengate-hybrid-" + hashlib.sha1(rel.encode()).hexdigest()[:16] + ".json"
            (sfr_dir / name).write_text(json.dumps(entry, indent=2) + "\n")
        index_entries.append({
            "AssetType": "com.apple.MobileAsset.MacSoftwareUpdate",
            "Build": "26B131",
            "OSVersion": "27.2.1",
            "SUProductSystemName": "macOS",
            "SUDocumentationID": "GoldenGateHybridExperimental",
            "ContainsSFRContent": True,
            "__RelativePath": "Hybrid/rootfs.dmg",
            "__CanUseLocalCacheServer": True,
            "HybridIndex": "goldengate-hybrid-sfr.json",
        })
        (sfr_dir / "goldengate-hybrid-sfr.json").write_text(json.dumps({
            "schema": 1,
            "name": "macOS 27.0 Golden Gate [Experimental Hybrid]",
            "golden_gate_build": "26B131",
            "golden_gate_version": "27.2.1",
            "tahoe_build": "25G342",
            "assets": index_entries,
        }, indent=2) + "\n")
        xml_path = sfr_dir / "com_apple_MobileAsset_MacSoftwareUpdate.xml"
        if xml_path.is_file():
            with xml_path.open("rb") as f:
                xml = plistlib.load(f)
            assets = xml.setdefault("Assets", [])
            assets.append({
                "AssetType": "com.apple.MobileAsset.MacSoftwareUpdate",
                "Build": "26B131",
                "OSVersion": "27.2.1",
                "SUProductSystemName": "macOS",
                "SUDocumentationID": "GoldenGateHybridExperimental",
                "ContainsSFRContent": True,
                "__RelativePath": "Hybrid/rootfs.dmg",
                "__CanUseLocalCacheServer": True,
                "_DownloadSize": (hybrid / "rootfs.dmg").stat().st_size,
            })
            with xml_path.open("wb") as f:
                plistlib.dump(xml, f, fmt=plistlib.FMT_XML)
    finally:
        detach(MOUNT)

    out_shared = shared_dst / "SharedSupport.dmg"
    if out_shared.exists():
        out_shared.unlink()
    run(["hdiutil", "convert", str(RW_IMAGE), "-format", "UDZO", "-o", str(out_shared),
         "-imagekey", "zlib-level=0"], stdout=subprocess.DEVNULL)
    detach(RW_IMAGE)
    run(["rm", "-rf", str(WORK)])
    # Disk image tools attach FinderInfo/recent-checksum xattrs to the DMGs; those
    # block ad-hoc codesign ("resource fork, Finder information ... not allowed").
    subprocess.run(["/usr/bin/xattr", "-cr", str(GG_OUT)], check=False)

    # 4. Structural verification by mounting the final SharedSupport.dmg read-only.
    verify = Path("/tmp/gg-app-verify")
    detach(verify)
    if verify.exists():
        run(["rm", "-rf", str(verify)])
    verify.mkdir(parents=True)
    checks = {}
    run(["hdiutil", "attach", "-readonly", "-nobrowse", "-mountpoint", str(verify), str(out_shared)], stdout=subprocess.DEVNULL)
    try:
        h = verify / "Hybrid"
        checks["install_assistant_app"] = (GG_OUT / "Contents/Info.plist").is_file()
        checks["rootfs_present"] = (h / "rootfs.dmg").is_file()
        checks["hao_runtime"] = (h / "hao-runtime/hao_fat.py").is_file()
        checks["tahoe_kernel"] = (h / "System/Library/Kernels/kernel").is_file() and macho_arch(h / "System/Library/Kernels/kernel") == "x86_64"
        kc_path = h / "System/Library/KernelCollections/BootKernelExtensions.kc"
        checks["boot_kernel_collection"] = kc_path.is_file() and macho_arch(kc_path) == "x86_64"
        out = subprocess.run(["/usr/bin/kmutil", "inspect", "-a", "x86_64", "--boot-path", str(kc_path)],
                             capture_output=True, text=True).stdout
        checks["kc_linked_extensions"] = sum(1 for line in out.splitlines() if line.startswith("com.apple"))
        checks["kc_valid"] = checks["kc_linked_extensions"] >= 200
        checks["tahoe_donors"] = (h / "tahoe-donors/tree/System/Library/Extensions").is_dir()
        checks["base_system_present"] = (h / "BaseSystem.dmg").is_file()
        checks["deploy_script"] = (h / "deploy-goldengate-hybrid.sh").is_file()
        checks["sfr_hybrid_json"] = (verify / "com_apple_MobileAsset_MacSoftwareUpdate/goldengate-hybrid-sfr.json").is_file()
        xml_path = verify / "com_apple_MobileAsset_MacSoftwareUpdate/com_apple_MobileAsset_MacSoftwareUpdate.xml"
        if xml_path.is_file():
            with xml_path.open("rb") as f:
                xml = plistlib.load(f)
            checks["sfr_xml_has_hybrid"] = any(a.get("Build") == "26B131" for a in xml.get("Assets", []))
        else:
            checks["sfr_xml_has_hybrid"] = False
        base_kc_sha = sha256(KC)
    finally:
        detach(verify)
        if verify.exists():
            run(["rm", "-rf", str(verify)])

    # 5. Verify the patched BaseSystem inside the app bundle.
    bs_mount = Path("/tmp/gg-app-bs-verify")
    detach(bs_mount)
    if bs_mount.exists():
        run(["rm", "-rf", str(bs_mount)])
    bs_mount.mkdir(parents=True)
    checks["base_system_kc_matches_validated"] = False
    checks["base_system_boot_hook"] = False
    checks["base_system_chunklist_valid"] = False
    checks["base_system_chunklist_unsigned"] = False
    checks["base_system_version"] = "unknown"
    bs_mounts = []
    bs_devs = []
    try:
        out = subprocess.run(["/usr/bin/hdiutil", "attach", "-readonly", "-nobrowse", "-plist", str(shared_dst / "BaseSystem.dmg")],
                             capture_output=True, text=True, check=True).stdout
        info = plistlib.loads(out.encode())
        for ent in info.get("system-entities", []):
            if ent.get("mount-point"):
                bs_mounts.append(ent["mount-point"])
            if ent.get("dev-entry"):
                bs_devs.append(ent["dev-entry"])
        for mnt in bs_mounts:
            mnt_path = Path(mnt)
            kc = mnt_path / "System/Library/KernelCollections/BootKernelExtensions.kc"
            if kc.is_file():
                checks["base_system_kc_matches_validated"] = sha256(kc) == base_kc_sha
                sv = mnt_path / "System/Library/CoreServices/SystemVersion.plist"
                if sv.is_file():
                    svp = plistlib.load(sv.open("rb"))
                    checks["base_system_version"] = f"{svp.get('ProductVersion')} ({svp.get('ProductBuildVersion')})"
                lib = mnt_path / "usr/local/libexec/golden-gate-hybrid"
                launcher = mnt_path / "Install macOS Tahoe.app/Contents/MacOS/InstallAssistant"
                original = mnt_path / "Install macOS Tahoe.app/Contents/MacOS/InstallAssistant.apple"
                util_path = mnt_path / "System/Installation/CDIS/Recovery Springboard.app/Contents/Resources/Utilities.plist"
                util_ok = False
                if util_path.is_file():
                    try:
                        util = plistlib.loads(util_path.read_bytes())
                        util_ok = any(
                            isinstance(b, dict) and b.get("IsInstallAssistant") and
                            b.get("TitleKey") == "Deploy macOS 27 Golden Gate Hybrid"
                            for b in util.get("Buttons", [])
                        )
                    except Exception:
                        util_ok = False
                checks["base_system_boot_hook"] = (
                    (lib / "manifest.json").is_file()
                    and (lib / "deploy-goldengate-hybrid.sh").is_file()
                    and launcher.is_file() and original.is_file()
                    and launcher.stat().st_size != original.stat().st_size
                    and util_ok
                )
                break
    finally:
        for mnt in reversed(bs_mounts):
            detach(mnt)
        for dev in reversed(bs_devs):
            detach(dev)
        detach(bs_mount)
        if bs_mount.exists():
            run(["rm", "-rf", str(bs_mount)])

    chunk_verify = subprocess.run(
        [sys.executable, str(CHUNKLIST_PY), "verify", str(shared_dst / "BaseSystem.dmg"), str(shared_dst / "BaseSystem.chunklist")],
        capture_output=True, text=True
    )
    checks["base_system_chunklist_valid"] = chunk_verify.returncode == 0
    try:
        header = (shared_dst / "BaseSystem.chunklist").read_bytes()[:36]
        checks["base_system_chunklist_unsigned"] = len(header) > 10 and header[10] == 0
    except Exception:
        checks["base_system_chunklist_unsigned"] = False

    checks["postflash_script"] = False
    try:
        postflash_text = (res_dst / "golden_gate_postflash.sh").read_text()
        checks["postflash_script"] = "GoldenGate_Hybrid" in postflash_text and "deploy-goldengate-hybrid.sh" in postflash_text
    except Exception:
        pass

    checks["install_app_infoplist"] = False
    try:
        pl = plistlib.load((GG_OUT / "Contents/Info.plist").open("rb"))
        checks["install_app_infoplist"] = (
            pl.get("CFBundleDisplayName") == "Install macOS Golden Gate"
            and pl.get("CFBundleShortVersionString") == "27.2.1"
        )
    except Exception:
        pass
    checks["createinstallmedia_present"] = (GG_OUT / "Contents/Resources/createinstallmedia").is_file()

    required = ["install_assistant_app", "rootfs_present", "hao_runtime", "tahoe_kernel",
                "boot_kernel_collection", "kc_valid", "tahoe_donors", "base_system_present", "deploy_script",
                "sfr_hybrid_json", "sfr_xml_has_hybrid", "base_system_kc_matches_validated",
                "base_system_boot_hook", "base_system_chunklist_valid", "base_system_chunklist_unsigned",
                "postflash_script", "install_app_infoplist", "createinstallmedia_present"]
    ok = all(checks.get(k) is True for k in required)

    manifest = {
        "schema": 1,
        "name": "Install macOS Golden Gate.app",
        "bundle_path": str(GG_OUT),
        "version": "27.2.1",
        "golden_gate_build": "26B131",
        "tahoe_build": "25G342",
        "bootable_installer": bool(ok),
        "image_verified": bool(ok),
        "boot_tested": False,
        "verification_scope": "structural-integrity-only",
        "note": "Experimental hybrid. Structural checks only; no boot test was done on real hardware or VM.",
        "shared_support": {
            "path": str(out_shared),
            "size": out_shared.stat().st_size if out_shared.is_file() else 0,
        },
        "base_system": {
            "path": str(shared_dst / "BaseSystem.dmg"),
            "size": (shared_dst / "BaseSystem.dmg").stat().st_size,
            "sha256": sha256(shared_dst / "BaseSystem.dmg"),
            "boot_kernel_collection_sha256": base_kc_sha,
            "boot_hook": True,
            "chunklist_signed": False,
            "open_core_dmg_loading": "Any",
            "build": bs_info,
        },
        "rootfs": {
            "size": ROOTFS.stat().st_size,
        },
        "checks": checks,
    }
    MANIFEST_OUT.write_text(json.dumps(manifest, indent=2) + "\n")
    (GG_OUT / "Contents/Resources/golden_gate_hybrid_manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(json.dumps(manifest, indent=2))
    if not ok:
        raise SystemExit("structural verification failed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
