"""
gui_golden_gate_direct.py: Install macOS Golden Gate directly to a dedicated internal volume.

Replaces the old "Create macOS Installer" (USB createinstallmedia) flow for Golden Gate:
picks a dedicated internal partition, runs deploy-goldengate-hybrid.sh as root, enables
Golden_Gate_Hybrid_Mode and offers to build/install the custom boot manager EFI.
"""

import logging
import json
import plistlib
import shutil
import subprocess
import sys
import threading
from pathlib import Path

import wx

from .. import constants
from ..support import global_settings, subprocess_wrapper
from ..support import image_handler
from ..wx_gui import gui_build, gui_support
from ..support.i18n import tr

MIN_TARGET_BYTES = 30 * 1024 ** 3  # 30 GiB, same minimum as deploy-goldengate-hybrid.sh
EXCLUDED_CONTENTS = {
    "Apple_APFS",
    "Apple_Boot",
    "Apple_KernelCoreDump",
    "Apple_CoreStorage",
    "Microsoft Reserved",
    "Apple_APFS_Container",
    "Apple_APFS_Recovery",
}


def _run_plist(argv: list) -> dict:
    result = subprocess.run(argv, capture_output=True, timeout=30)
    if result.returncode != 0:
        raise RuntimeError(f"{' '.join(map(str, argv))} failed ({result.returncode})")
    return plistlib.loads(result.stdout)


def _disk_info(device: str) -> dict:
    return _run_plist(["/usr/sbin/diskutil", "info", "-plist", device])


def _human_size(size) -> str:
    try:
        value = float(size)
    except Exception:
        return "?"
    for unit in ("B", "KiB", "MiB", "GiB", "TiB"):
        if value < 1024 or unit == "TiB":
            return f"{value:.1f} {unit}" if unit not in ("B", "KiB") else f"{value:.0f} {unit}"
        value /= 1024
    return "?"


def find_python() -> str | None:
    """Locate a python3 that has plistlib and ctypes (the deploy script needs both)."""
    candidates = []
    if not getattr(sys, "frozen", False) and sys.executable:
        candidates.append(sys.executable)
    candidates += [
        shutil.which("python3"),
        "/usr/bin/python3",
        "/usr/local/bin/python3",
        "/opt/homebrew/bin/python3",
    ]
    try:
        repo = Path(constants.__file__).resolve().parents[2]
        candidates.append(str(repo / ".bridgepatcher-venv/bin/python3"))
    except Exception:
        pass
    try:
        if getattr(sys, "frozen", False):
            candidates.append(str(Path(sys.executable).resolve().parents[4] / ".bridgepatcher-venv/bin/python3"))
    except Exception:
        pass
    seen = set()
    for candidate in candidates:
        if not candidate or candidate in seen:
            continue
        seen.add(candidate)
        if not Path(candidate).is_file():
            continue
        try:
            probe = subprocess.run([candidate, "-c", "import plistlib, ctypes"], capture_output=True, timeout=10)
            if probe.returncode == 0:
                return candidate
        except Exception:
            continue
    return None


class GoldenGateDirectInstallFrame(wx.Frame):
    """Select a dedicated internal volume and deploy Golden Gate 27 directly to it."""

    def __init__(self, parent: wx.Frame, title: str, global_constants: constants.Constants, screen_location: tuple = None):
        logging.info("Initializing Golden Gate Direct Install Frame")
        super(GoldenGateDirectInstallFrame, self).__init__(
            parent, title=title, size=(620, 520),
            style=wx.DEFAULT_FRAME_STYLE & ~(wx.RESIZE_BORDER | wx.MAXIMIZE_BOX),
        )
        gui_support.GenerateMenubar(self, global_constants).generate()

        self.constants: constants.Constants = global_constants
        self.title: str = title
        self.parent: wx.Frame = parent
        self.targets: list[dict] = []
        self.installing: bool = False
        self._timer: wx.Timer | None = None

        self._generate_elements()
        self.Bind(wx.EVT_CLOSE, self.on_close)
        self._refresh_targets()

    # ------------------------------------------------------------------ UI
    def _generate_elements(self) -> None:
        margin = 20
        title_label = wx.StaticText(self, label=tr("Install macOS Golden Gate (Direct to Volume)"), pos=(margin, 15))
        title_label.SetFont(gui_support.font_factory(17, wx.FONTWEIGHT_BOLD))

        info = wx.StaticText(
            self,
            pos=(margin, 50),
            label=tr(
                "Golden Gate 27 hybrid installation is not available yet. The installer image and post-install path have not passed boot validation.\n"
                "No partition can be erased from this screen until a complete, boot-tested installer is available."
            ),
        )
        info.SetFont(gui_support.font_factory(11, wx.FONTWEIGHT_NORMAL))

        locked = wx.StaticText(
            self,
            pos=(margin, 108),
            label=tr("Locked: / and /System/Volumes/Data (current macOS) — never selectable."),
        )
        locked.SetFont(gui_support.font_factory(11, wx.FONTWEIGHT_BOLD))
        locked.SetForegroundColour(wx.Colour(160, 90, 0))

        self.volume_list = wx.ListCtrl(self, pos=(margin, 135), size=(580, 180), style=wx.LC_REPORT | wx.LC_SINGLE_SEL)
        self.volume_list.InsertColumn(0, tr("Device"), width=90)
        self.volume_list.InsertColumn(1, tr("Volume / Partition"), width=170)
        self.volume_list.InsertColumn(2, tr("Size"), width=90)
        self.volume_list.InsertColumn(3, tr("Format"), width=100)
        self.volume_list.InsertColumn(4, tr("Disk"), width=100)

        self.status_label = wx.StaticText(self, label=tr("Select a dedicated internal partition."), pos=(margin, 325))
        self.status_label.SetFont(gui_support.font_factory(11, wx.FONTWEIGHT_NORMAL))

        self.gauge = wx.Gauge(self, pos=(margin, 350), size=(580, 16), range=100, style=wx.GA_HORIZONTAL | wx.GA_SMOOTH)
        self.gauge.SetValue(0)

        self.log_box = wx.TextCtrl(
            self, pos=(margin, 375), size=(580, 70),
            style=wx.TE_MULTILINE | wx.TE_READONLY | wx.TE_DONTWRAP,
        )

        self.refresh_button = wx.Button(self, label=tr("Refresh"), pos=(margin, 460), size=(110, 32))
        self.refresh_button.Bind(wx.EVT_BUTTON, self.on_refresh)

        self.install_button = wx.Button(self, label=tr("Install Golden Gate to Selected Volume"), pos=(margin + 120, 460), size=(280, 32))
        self.install_button.Bind(wx.EVT_BUTTON, self.on_install)
        self.install_button.Disable()

        self.efi_button = wx.Button(self, label=tr("Install EFI..."), pos=(margin + 410, 460), size=(170, 32))
        self.efi_button.Bind(wx.EVT_BUTTON, self.on_install_efi)
        self.efi_button.Disable()
        self.efi_button.SetToolTip(tr("EFI installation for Golden Gate stays unavailable until the hybrid installer passes boot validation."))

        self.return_button = wx.Button(self, label=tr("Return to Main Menu"), pos=(margin, 498), size=(170, 28))
        self.return_button.Bind(wx.EVT_BUTTON, self.on_return)

        self.volume_list.Bind(wx.EVT_LIST_ITEM_SELECTED, self.on_select)
        self.volume_list.Bind(wx.EVT_LIST_ITEM_DESELECTED, self.on_select)

    def _set_status(self, text: str) -> None:
        self.status_label.SetLabel(text)
        self.Layout()

    def _log(self, text: str) -> None:
        lines = [line for line in (text or "").splitlines() if line.strip()]
        tail = "\n".join(lines[-25:])
        self.log_box.SetValue(tail)
        self.log_box.ShowPosition(self.log_box.GetLastPosition())

    # ------------------------------------------------------- target scan
    def _boot_devices(self) -> set:
        protected = set()
        for path in ("/", "/System/Volumes/Data"):
            try:
                info = _disk_info(path)
                for key in ("DeviceIdentifier", "APFSContainerReference", "ParentWholeDisk"):
                    if info.get(key):
                        protected.add(str(info[key]))
            except Exception:
                continue
        try:
            boot_container = _disk_info("/").get("APFSContainerReference")
            if boot_container:
                plist = _run_plist(["/usr/sbin/diskutil", "apfs", "list", "-plist", boot_container])
                for container in plist.get("Containers", []):
                    for store in container.get("PhysicalStores", []):
                        if store.get("DeviceIdentifier"):
                            protected.add(str(store["DeviceIdentifier"]))
                for path in ("/", "/System/Volumes/Data"):
                    pass
        except Exception:
            pass
        return protected

    def _refresh_targets(self) -> None:
        self.volume_list.DeleteAllItems()
        self.targets = []
        self.install_button.Disable()
        protected = self._boot_devices()
        try:
            listing = _run_plist(["/usr/sbin/diskutil", "list", "-plist", "physical"])
        except Exception as error:
            self._set_status(tr("Unable to list disks: {error}", error=error))
            return

        row = 0
        for whole in listing.get("AllDisksAndPartitions", []):
            disk = whole.get("DeviceIdentifier")
            if not disk:
                continue
            try:
                disk_info = _disk_info(disk)
            except Exception:
                continue
            if not disk_info.get("Internal"):
                continue
            if disk_info.get("Content") == "Apple_APFS":
                continue  # APFS containers are handled by their partitions only when dedicated
            for part in whole.get("Partitions", []):
                device = part.get("DeviceIdentifier")
                if not device:
                    continue
                if device in protected:
                    continue
                content = str(part.get("Content", ""))
                if content in EXCLUDED_CONTENTS:
                    continue
                try:
                    info = _disk_info(device)
                except Exception:
                    continue
                mount = str(info.get("MountPoint") or "")
                if mount == "/" or mount.startswith("/System/Volumes/"):
                    continue
                if not info.get("Internal"):
                    continue
                if info.get("Content") in EXCLUDED_CONTENTS:
                    continue
                try:
                    size = int(info.get("Size") or part.get("Size") or 0)
                except Exception:
                    size = 0
                if size < MIN_TARGET_BYTES:
                    continue
                name = str(info.get("VolumeName") or tr("(no name)"))
                self.volume_list.InsertItem(row, device)
                self.volume_list.SetItem(row, 1, name)
                self.volume_list.SetItem(row, 2, _human_size(size))
                self.volume_list.SetItem(row, 3, str(info.get("Content") or content or "Free"))
                self.volume_list.SetItem(row, 4, str(info.get("ParentWholeDisk") or disk))
                self.targets.append({
                    "device": device,
                    "name": name,
                    "size": size,
                    "content": str(info.get("Content") or content or "Free"),
                    "disk": str(info.get("ParentWholeDisk") or disk),
                    "mount": mount,
                })
                row += 1

        if not self.targets:
            self._set_status(tr("No dedicated internal partition of at least 30 GiB is available."))
        else:
            self._set_status(tr("{count} dedicated internal partition(s) found.", count=len(self.targets)))

    # ------------------------------------------------------------ events
    def on_refresh(self, event: wx.Event = None) -> None:
        if not self.installing:
            self._refresh_targets()

    def on_select(self, event: wx.Event = None) -> None:
        index = self.volume_list.GetFirstSelected()
        if index == -1:
            self.install_button.Disable()
            return
        target = self.targets[index]
        ready = self._payload_paths(show_error=False) is not None
        self.install_button.Enable(ready)
        if ready:
            self._set_status(tr("Selected {device} ({name}, {size}). This partition will be erased after confirmation.", device=target['device'], name=target['name'], size=_human_size(target['size'])))
        else:
            self._set_status(tr("Golden Gate installation is locked: no boot-tested hybrid installer is available. No disk will be erased."))

    def _payload_paths(self, show_error: bool = True) -> tuple[Path, Path] | None:
        payload = Path(getattr(self.constants, "golden_gate_payload_dir", ""))
        script = payload / "deploy-goldengate-hybrid.sh"
        if not script.is_file():
            try:
                repo = Path(__file__).resolve().parents[2]
                script = repo / "bridgepatcher/hybrid_builder/deploy-goldengate-hybrid.sh"
            except Exception:
                pass
        manifest_candidates = (
            payload / "golden_gate_hybrid_manifest.json",
            payload / "installer-app-manifest.json",
            payload.parent / "golden_gate_hybrid_manifest.json",
            payload.parent / "installer-app-manifest.json",
        )
        verified_manifest = False
        for manifest_path in manifest_candidates:
            try:
                manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
            except (OSError, ValueError):
                continue
            if manifest.get("bootable_installer") is True and manifest.get("boot_tested") is True:
                verified_manifest = True
                break

        if not (payload / "rootfs.dmg").is_file() or not script.is_file() or not verified_manifest:
            if show_error:
                wx.MessageBox(
                    tr("Golden Gate installation is unavailable. A complete payload and a manifest confirming a successful boot test are required."),
                    "Golden Gate", wx.OK | wx.ICON_ERROR, self,
                )
            return None
        return payload, script

    def on_install(self, event: wx.Event = None) -> None:
        if self.installing:
            return
        index = self.volume_list.GetFirstSelected()
        if index == -1 or index >= len(self.targets):
            return
        target = self.targets[index]
        paths = self._payload_paths()
        if paths is None:
            return
        payload, script = paths
        python = find_python()
        if python is None:
            wx.MessageBox(
                tr("A working python3 (with plistlib and ctypes) is required. Install the Xcode Command Line Tools."),
                "Golden Gate", wx.OK | wx.ICON_ERROR, self,
            )
            return

        confirm = wx.MessageDialog(
            self,
            tr(
                "ERASE {device} ({name}, {size}) and install macOS Golden Gate 27.2.1 on it?\n\n"
                "This destroys all data on that partition. The running macOS volume (/) and /System/Volumes/Data are locked and will not be touched.",
                device=target['device'], name=target['name'], size=_human_size(target['size']),
            ),
            caption=tr("Erase partition and install Golden Gate?"),
            style=wx.YES_NO | wx.NO_DEFAULT | wx.ICON_WARNING,
        )
        confirm.SetYesNoLabels(tr("Erase and install"), tr("Cancel"))
        answer = confirm.ShowModal()
        confirm.Destroy()
        if answer != wx.ID_YES:
            return

        self.installing = True
        self.install_button.Disable()
        self.refresh_button.Disable()
        self.return_button.Disable()
        self.volume_list.Disable()
        self.gauge.Pulse()
        self._timer = wx.Timer(self)
        self.Bind(wx.EVT_TIMER, lambda evt: self.gauge.Pulse(), self._timer)
        self._timer.Start(120)
        self._set_status(tr("Deploying Golden Gate to {device} as administrator... (this can take a while)", device=target['device']))
        self._log(f"Payload: {payload}\nScript: {script}\nTarget: {target['device']}\nPython: {python}")

        threading.Thread(target=self._run_deploy, args=(target, payload, script, python), daemon=True).start()

    def _run_deploy(self, target: dict, payload: Path, script: Path, python: str) -> None:
        result = None
        error = None
        try:
            result = subprocess_wrapper.run_as_root(
                ["/bin/bash", str(script), target["device"], str(payload), python],
                capture_output=True, text=True, timeout=7200,
            )
        except Exception as exc:
            error = exc
        wx.CallAfter(self._deploy_finished, target, result, error)

    def _deploy_finished(self, target: dict, result, error) -> None:
        self.installing = False
        if self._timer:
            self._timer.Stop()
            self._timer = None
        self.gauge.SetValue(0)
        selected = self.volume_list.GetFirstSelected() != -1
        self.install_button.Enable(selected and self._payload_paths(show_error=False) is not None)
        self.refresh_button.Enable()
        self.return_button.Enable()
        self.volume_list.Enable()

        output = ""
        if result is not None:
            output = (result.stdout or "") + ("\n" + result.stderr if result.stderr else "")
        if error is None and result is not None and result.returncode == 0:
            self._set_status(tr("Golden Gate installed on {device}. Golden Gate Hybrid Mode is enabled.", device=target['device']))
            self._log(output)
            self.constants.golden_gate_hybrid_mode = True
            try:
                global_settings.GlobalEnviromentSettings().write_property("Golden_Gate_Hybrid_Mode", True)
            except Exception as exc:
                logging.error(f"Failed to persist Golden_Gate_Hybrid_Mode: {exc}")
            dialog = wx.MessageDialog(
                self,
                tr(
                    "macOS 27 Golden Gate was deployed successfully.\n\n"
                    "Golden Gate Hybrid Mode is now enabled. Build and install the custom boot manager EFI now?"
                ),
                caption=tr("Golden Gate installed"), style=wx.YES_NO | wx.ICON_INFORMATION,
            )
            dialog.SetYesNoLabels(tr("Build and install boot manager"), tr("Later"))
            answer = dialog.ShowModal()
            dialog.Destroy()
            if answer == wx.ID_YES:
                self.on_install_efi()
        else:
            code = result.returncode if result is not None else "exception"
            self._set_status(tr("Golden Gate deployment failed (exit {code}). See log below.", code=code))
            self._log(output or (str(error) if error else "Unknown error"))
            wx.MessageBox(
                tr("Golden Gate deployment failed (exit {code}).\n\n{details}", code=code, details=(output or str(error or ''))[-1500:]),
                "Golden Gate", wx.OK | wx.ICON_ERROR, self,
            )

    def on_install_efi(self, event: wx.Event = None) -> None:
        try:
            self.constants.golden_gate_hybrid_mode = True
            try:
                global_settings.GlobalEnviromentSettings().write_property("Golden_Gate_Hybrid_Mode", True)
            except Exception:
                pass
            gui_build.BuildFrame(
                parent=self,
                title=self.title,
                global_constants=self.constants,
                screen_location=self.GetPosition(),
                install=True,
            )
        except Exception as exc:
            logging.error(f"Failed to start boot manager build: {exc}")
            logging.exception("Stack Trace:")
            wx.MessageBox(tr("Failed to start boot manager build: {error}", error=exc), "Golden Gate", wx.OK | wx.ICON_ERROR, self)

    def on_return(self, event: wx.Event = None) -> None:
        self.on_close(event)

    def on_close(self, event: wx.Event = None) -> None:
        if self.installing:
            wx.MessageBox(
                tr("Golden Gate deployment is still running. Wait for it to finish."),
                "Golden Gate", wx.OK | wx.ICON_WARNING, self,
            )
            if event:
                event.Veto()
            return
        if self._timer:
            self._timer.Stop()
            self._timer = None
        self.Destroy()
        if self.parent:
            self.parent.Show()
