"""
gui_main_menu.py: Menu principal

Auteur : Gabriel VIENNE
Contributeur : Arcadia
"""

import wx
import wx.html2

import sys
import time
import logging
import markdown2
import threading
import webbrowser
from packaging import version

from ..support import image_handler
from ..support.i18n import tr
from .. import constants

from ..support import (
    updates,
    utilities,
    network_handler,
    endpoint_health
)
from ..datasets import (
    css_data
)
from ..wx_gui import (
    gui_build,
    gui_golden_gate_direct,
    gui_macos_installer_download,
    gui_support,
    gui_settings,
    gui_test_info,
    gui_update,
    gui_oc_settings,
    gui_macos_configeration,
    gui_model_change,
)

MENU_ICON_SIZE = 56
SF_PRO_FAMILIES = (".AppleSystemUIFont", "SF Pro Text", "SF Pro Display", "Helvetica Neue")


def _sf_font(size: int, weight: int = wx.FONTWEIGHT_NORMAL) -> wx.Font:
    """Construit une police SF Pro avec repli propre sur la police système macOS."""
    for face in SF_PRO_FAMILIES:
        font = wx.Font(
            size,
            wx.FONTFAMILY_SWISS,
            wx.FONTSTYLE_NORMAL,
            weight,
            underline=False,
            faceName=face,
        )
        if font.IsOk():
            return font
    return gui_support.font_factory(size, weight)


class MainFrame(wx.Frame):
    def __init__(self, parent: wx.Frame, title: str, global_constants: constants.Constants, screen_location: tuple = None):
        logging.info("Initialisation du menu principal")
        super(MainFrame, self).__init__(parent, title=title, size=(760, 760), style=wx.DEFAULT_FRAME_STYLE & ~(wx.RESIZE_BORDER | wx.MAXIMIZE_BOX))
        gui_support.GenerateMenubar(self, global_constants).generate()

        self.constants: constants.Constants = global_constants
        self.title: str = title

        self.model_button: wx.Button = None
        self.build_button: wx.Button = None

        self.exiting_app: bool = False
        self.active_chatgpt_frame: wx.Frame = None

        self.constants.update_stage = gui_support.AutoUpdateStages.INACTIVE

        self._generate_elements()

        self.Centre()
        self.Show()

        self.update_check_timer = wx.PyTimer(self._on_update_check_timer)
        self.Bind(wx.EVT_WINDOW_DESTROY, self._on_destroy)
        logging.info("Vérification auto désactivée au démarrage")

        self._preflight_checks()

    def _on_appearance_changed(self, event: wx.Event) -> None:
        """
        Met à jour le logo et l'icône du Dock lors d'un changement de thème
        """
        event.Skip()
        try:
            logo = getattr(self, "logo", None)
            icon_path = str(self.constants.in_app_icon_path)
            if logo and icon_path != getattr(self, "_logo_icon_path", None):
                logo.SetBitmap(image_handler.get_bitmap(icon_path))
                logo.SetSize((128, 128))
                logo.SetPosition((-1, 0))
                logo.Centre(wx.HORIZONTAL)
                self._logo_icon_path = icon_path
            gui_support.update_dock_icon(self.constants)
        except Exception:
            logging.exception("Échec de la mise à jour de l'icône")

    def _generate_elements(self) -> None:
        """
        Génère les éléments de l'interface
        """
        # Icône principale (conservée à 128x128)
        logo = wx.StaticBitmap(self, bitmap=image_handler.get_bitmap(self.constants.in_app_icon_path), pos=(-1, 0), size=(128, 128))
        logo.Centre(wx.HORIZONTAL)
        self.logo = logo
        self._logo_icon_path = str(self.constants.in_app_icon_path)
        self.Unbind(wx.EVT_SYS_COLOUR_CHANGED, handler=self._on_appearance_changed)
        self.Bind(wx.EVT_SYS_COLOUR_CHANGED, self._on_appearance_changed)

        # Titre
        title_label = wx.StaticText(self, label=self.constants.patcher_name, pos=(-1, 128))
        title_label.SetFont(_sf_font(25, wx.FONTWEIGHT_BOLD))
        title_label.Centre(wx.HORIZONTAL)

        # Version
        version_label = wx.StaticText(self, label=f"Version {self.constants.patcher_version_label}", pos=(-1, title_label.GetPosition()[1] + 32))
        version_label.SetFont(_sf_font(13, wx.FONTWEIGHT_NORMAL))
        version_label.Centre(wx.HORIZONTAL)
        version_label.SetForegroundColour(wx.Colour(128, 128, 128))

        # Modèle
        try:
            if self.constants.Experimental_Features:
                dev_label = wx.StaticText(self, label=tr("Experimental Mode active"), pos=(-1, version_label.GetPosition()[1] + 20))
                dev_label.SetFont(_sf_font(13, wx.FONTWEIGHT_NORMAL))
                dev_label.Centre(wx.HORIZONTAL)
                dev_label.SetForegroundColour(wx.Colour(100, 196, 102))

                model_Button = wx.Button(self, label=tr("Target machine: {model}", model=self.constants.custom_model or self.constants.computer.real_model), pos=(-1, version_label.GetPosition()[1] + 40))
            else:
                model_Button = wx.Button(self, label=tr("Target machine: {model}", model=self.constants.custom_model or self.constants.computer.real_model), pos=(-1, version_label.GetPosition()[1] + 30))
        except Exception:
            model_Button = wx.Button(self, label=tr("Target machine: {model}", model=self.constants.custom_model or self.constants.computer.real_model), pos=(-1, version_label.GetPosition()[1] + 30))

        model_Button.SetFont(_sf_font(13, wx.FONTWEIGHT_NORMAL))
        model_Button.Centre(wx.HORIZONTAL)
        model_Button.SetToolTip(tr("Change the reference model for preparation"))
        model_Button.Bind(wx.EVT_BUTTON, self.on_edit_model)
        self.model_button = model_Button

        # Boutons principaux (4 sections sur 2 colonnes espacées)
        menu_buttons = {
            "Prepare Bootloader": {
                "function": self.on_oc_settings,
                "description": [
                    "Configure the built-in bootloader and prepare",
                    "your drives to boot macOS."
                ],
                "icon": str(self.constants.app_icons_resource_path / "OC-Build.png"),
            },
            "Settings": {
                "function": self.on_settings,
                "description": [
                    "Adjust general behavior,",
                    "updates and the tool."
                ],
                "icon": str(self.constants.app_icons_resource_path / "Settings.png"),
            },
            "Golden Gate (Experimental)": {
                "function": self.on_golden_gate_direct,
                "description": [
                    "Check the experimental Golden Gate",
                    "hybrid installer status."
                ],
                "icon": str(self.constants.app_icons_resource_path / "OC-Installer.png"),
            },
            "macOS Configuration": {
                "function": self.on_macos_config,
                "description": [
                    "Manage drivers, extensions",
                    "and system hardware patches."
                ],
                "icon": str(self.constants.patch_icon_path),
            },
        }

        DESCRIPTION_MAX_WIDTH = 215
        STANDARD_BUTTON_WIDTH = 215
        icon_offset = MENU_ICON_SIZE + 12
        col_gap = 78
        col_width = icon_offset + STANDARD_BUTTON_WIDTH
        total_grid_width = col_width * 2 + col_gap
        client_w = self.GetClientSize().width
        left_col_x = max(18, (client_w - total_grid_width) // 2)
        right_col_x = left_col_x + col_width + col_gap

        button_x = left_col_x
        start_y = self.model_button.GetPosition()[1] + 42
        button_y = start_y
        rollover = (len(menu_buttons) + 1) // 2
        index = 0
        max_height = 0

        for button_name, button_function in menu_buttons.items():
            if "icon" in button_function:
                bmp = image_handler.get_bitmap(button_function["icon"])
                if bmp.IsOk() and (bmp.GetWidth() != MENU_ICON_SIZE or bmp.GetHeight() != MENU_ICON_SIZE):
                    img = bmp.ConvertToImage().Rescale(MENU_ICON_SIZE, MENU_ICON_SIZE, wx.IMAGE_QUALITY_HIGH)
                    bmp = wx.Bitmap(img)
                wx.StaticBitmap(self, bitmap=bmp, pos=(button_x, button_y), size=(MENU_ICON_SIZE, MENU_ICON_SIZE))

            button = wx.Button(self, label=tr(button_name), pos=(button_x + icon_offset, button_y), size=(STANDARD_BUTTON_WIDTH, 30))
            button.SetFont(_sf_font(12, wx.FONTWEIGHT_NORMAL))
            button.Bind(wx.EVT_BUTTON, lambda event, f=button_function["function"]: f(event))

            if button_name == "Check for updates":
                self.update_button = button

            if button_name == "Prepare Bootloader":
                self.build_button = button
                if not gui_support.CheckProperties(self.constants).host_can_build():
                    button.SetToolTip(
                        tr("Bootloader creation is disabled on this machine.\n"
                           "Enable native models in Settings or choose a compatible model.")
                    )
                    logging.info("Création du chargeur désactivée sur cet hôte.")
                else:
                    button.SetToolTip(tr("Opens the bootloader preparation and installation settings."))

            if "info_tab" in button_function:
                info_btn = wx.Button(self, label="ℹ️", pos=(button_x + icon_offset + STANDARD_BUTTON_WIDTH + 6, button_y), size=(36, 30))
                info_btn.Bind(wx.EVT_BUTTON, lambda event, tab=button_function["info_tab"]: self.on_show_test_info(event, tab))

            description_label = wx.StaticText(
                self,
                label='\n'.join(tr(line) for line in button_function["description"]),
                pos=(button_x + icon_offset + 2, button.GetPosition()[1] + 34)
            )
            description_label.SetFont(_sf_font(10, wx.FONTWEIGHT_NORMAL))
            description_label.Wrap(DESCRIPTION_MAX_WIDTH)

            item_bottom = max(button_y + MENU_ICON_SIZE, description_label.GetPosition()[1] + description_label.GetSize()[1])
            button_y = item_bottom + 14

            if button_y > max_height:
                max_height = button_y

            index += 1
            if index == rollover:
                button_x = right_col_x
                button_y = start_y

        # Copyright unique d'origine (sans doublon)
        copy_label = wx.StaticText(self, label=self.constants.copyright_date, pos=(-1, max_height + 16))
        copy_label.SetFont(_sf_font(10, wx.FONTWEIGHT_NORMAL))
        copy_label.Centre(wx.HORIZONTAL)

        self.SetSize((-1, copy_label.GetPosition()[1] + 54))
        self.Centre()

    def _preflight_checks(self, event: wx.Event = None) -> None:
        try:
            if self.constants.computer.build_model is None:
                self.constants.computer.build_model = self.constants.computer.real_model

            real_model = str(self.constants.computer.real_model).strip()
            build_model = str(self.constants.computer.build_model).strip() if self.constants.computer.build_model else None

            if (
                build_model is not None and
                build_model != real_model and
                self.constants.host_is_hackintosh is False
            ):
                pop_up = wx.MessageDialog(
                    self,
                    tr("The active configuration targets {build_model} instead of {real_model}.\nRebuild and install the matching bootloader.", build_model=build_model, real_model=real_model),
                    tr("Different configuration detected"),
                    style=wx.OK | wx.ICON_EXCLAMATION
                )
                pop_up.ShowModal()
                self.Hide()
                gui_build.BuildFrame(
                    self,
                    self.title,
                    self.constants,
                    self.GetPosition(),
                    install=True,
                )
                return

        except Exception as e:
            logging.error(f"Erreur pré-vérification : {e}")

        if "--update_installed" in sys.argv and self.constants.has_checked_updates is False and gui_support.CheckProperties(self.constants).host_can_build():
            self.constants.has_checked_updates = True
            self.constants.next_update_check_time = time.time() + self.constants.update_check_interval

            if self._start_automatic_updates() is True:
                return

            pop_up = wx.MessageDialog(
                self,
                tr("{app} was updated to version {version}.\nDo you want to update the bootloader and system patches?", app=self.constants.patcher_name, version=self.constants.patcher_version_label),
                tr("Update complete"),
                style=wx.YES_NO | wx.YES_DEFAULT | wx.ICON_INFORMATION
            )
            response = pop_up.ShowModal()
            pop_up.Destroy()

            if response != wx.ID_YES:
                return

            self.constants.update_stage = gui_support.AutoUpdateStages.CHECKING
            self.Hide()
            pos = self.GetPosition()
            gui_build.BuildFrame(
                parent=None,
                title=self.title,
                global_constants=self.constants,
                screen_location=pos,
                install=True
            )
            wx.CallAfter(self.Destroy)
            return

    def _start_update_check(self, periodic: bool = False) -> None:
        self.update_thread = threading.Thread(target=self._check_for_updates, kwargs={"periodic": periodic})
        self.update_thread.daemon = True
        self.update_thread.start()
        self.constants.update_thread = self.update_thread

    def _start_automatic_updates(self) -> bool:
        from ..sys_patch.auto_patcher import auto_update

        if not auto_update.auto_opencore_updates_enabled():
            return False
        if self.constants.launcher_script is not None:
            return False

        root_patches = auto_update.auto_root_patch_updates_enabled()
        try:
            import subprocess
            subprocess.Popen([sys.executable, "--auto_patch"], start_new_session=True)
        except Exception as e:
            logging.error(f"Échec démarrage auto-patcher : {e}")
            return False

        auto_update.AutomaticUpdates(self.constants)._progress(
            tr("{app} {version} is ready. Automatic updates remain enabled.", app=self.constants.patcher_name, version=self.constants.patcher_version_label)
        )
        return True

    def _automatic_check_due(self) -> bool:
        if self.constants.has_checked_updates is False:
            return True
        return updates.update_check_interval_passed(self.constants)

    def _main_menu_idle(self) -> bool:
        if not self or self.exiting_app or gui_support.is_app_exiting() or not self.IsShown():
            return False
        if self.constants.update_stage != gui_support.AutoUpdateStages.INACTIVE:
            return False
        return not any(window is not self and window.IsShown() for window in wx.GetTopLevelWindows())

    def _on_update_check_timer(self) -> None:
        if not self:
            self.update_check_timer.Stop()
            return
        if not self._automatic_check_due() or not self._main_menu_idle():
            return
        thread = getattr(self.constants, "update_thread", None)
        if thread is not None and thread.is_alive():
            return
        self._start_update_check(periodic=True)

    def _offer_periodic_update(self, *args) -> None:
        if not self._main_menu_idle():
            self.constants.next_update_check_time = 0.0
            return
        self.on_update(*args)

    def _on_destroy(self, event: wx.WindowDestroyEvent) -> None:
        if event.GetEventObject() is self or not self:
            self.update_check_timer.Stop()
        event.Skip()

    def _check_for_updates(self, manual: bool = False, include_prerelease: "bool | None" = None, periodic: bool = False):
        if manual is False and not self._automatic_check_due():
            return
        if manual is False and self.constants.update_check_offline is True:
            if not network_handler.NetworkUtilities(self.constants.update_releases_api_url).verify_network_connection():
                return
        self.constants.has_checked_updates = True
        self.constants.next_update_check_time = time.time() + self.constants.update_check_interval

        checker = updates.CheckBinaryUpdates(self.constants)
        try:
            update_dict = checker.check_binary_updates(manual=manual, include_prerelease=include_prerelease)
        except Exception as e:
            logging.error(f"Erreur mise à jour : {e}")
            self._report_manual_check(manual, None, str(e), include_prerelease)
            return

        self.constants.update_check_offline = checker.network_failed

        notice = endpoint_health.pop_notice()
        if notice and not getattr(self, 'exiting_app', False) and not gui_support.is_app_exiting():
            wx.CallAfter(wx.MessageBox, notice, tr("Updates re-enabled"), wx.OK | wx.ICON_WARNING)

        if not update_dict:
            self._report_manual_check(manual, None, checker.last_error, include_prerelease)
            return

        remote_version_str = update_dict["Version"]
        local_version_str = self.constants.patcher_version
        channel_switch = bool(update_dict.get("ChannelSwitch", False))

        if not channel_switch:
            try:
                remote_v = version.parse(str(remote_version_str))
                local_v = version.parse(local_version_str)
                if remote_v <= local_v:
                    self._report_manual_check(manual, None, None, include_prerelease)
                    return
            except version.InvalidVersion:
                if remote_version_str == local_version_str:
                    self._report_manual_check(manual, None, None, include_prerelease)
                    return

        if getattr(self, 'exiting_app', False) or gui_support.is_app_exiting():
            return

        if not manual:
            updates.notify_new_version(self.constants, str(remote_version_str))

        changelog = tr("## Release notes unavailable")
        if update_dict.get("Changelog"):
            changelog = updates.changelog_from_release_notes(
                update_dict["Changelog"], update_dict.get("SHA256"), update_dict.get("Name")
            ) or changelog

        if not getattr(self, 'exiting_app', False) and not gui_support.is_app_exiting():
            self._report_manual_check(manual, str(remote_version_str), None, include_prerelease)
            forced = endpoint_health.updates_forced()
            from_source = self.constants.launcher_script is not None
            ask_first = manual or channel_switch or from_source or (self.constants.auto_update is False and not forced)
            mandatory = not ask_first and (updates.snooze_has_expired() or forced)
            wx.CallAfter(
                self._offer_periodic_update if periodic else self.on_update,
                update_dict["Link"],
                remote_version_str,
                update_dict["Github Link"],
                changelog,
                ask_first,
                channel_switch,
                mandatory,
                update_dict.get("SHA256") or ""
            )

    def _report_manual_check(self, manual: bool, new_version, error, include_prerelease: bool = False) -> None:
        if manual is False:
            return
        wx.CallAfter(self._on_manual_check_finished, new_version, error, include_prerelease)

    def _on_manual_check_finished(self, new_version, error, include_prerelease: bool = False) -> None:
        if getattr(self, 'exiting_app', False) or gui_support.is_app_exiting():
            return

        button = getattr(self, "update_button", None)
        if button is not None:
            try:
                button.SetLabel(tr("Check for updates"))
                button.Enable()
            except RuntimeError:
                return

        if new_version is not None:
            return

        if error:
            wx.MessageBox(tr("Could not check for updates:\n\n{error}", error=error), tr("Error"), wx.OK | wx.ICON_ERROR, self)
            return

        message = tr("You are already using the latest version ({version}).", version=self.constants.patcher_version_label)
        if include_prerelease:
            message += tr(" Pre-releases included.")
        wx.MessageBox(message, tr("Up to date"), wx.OK | wx.ICON_INFORMATION, self)

    def on_update(self, update_url: str, booted_patcher_version: str, update_github_url: str, changelog_text: str, manual: bool = False, channel_switch: bool = False, mandatory: bool = False, sha256: str = ""):
        if not self or gui_support.is_app_exiting():
            return
        host_space = utilities.get_free_space()
        needed_space = 2
        if host_space < needed_space:
            dlg = wx.MessageDialog(
                self.frame_modal,
                tr("Not enough disk space to download the archive ({available} available, {needed} required).", available=utilities.human_fmt(host_space), needed=utilities.human_fmt(needed_space)),
                tr("Insufficient space"),
                wx.OK | wx.ICON_WARNING
            )
            dlg.ShowModal()
            return
        if manual is False:
            self.Hide()
            gui_update.UpdateFrame(
                parent=self,
                title=self.title,
                global_constants=self.constants,
                screen_location=self.GetPosition(),
                url=update_url,
                version_label=booted_patcher_version,
                changelog=changelog_text,
                mandatory=mandatory,
                sha256=sha256
            )
            return

        ID_GITHUB = wx.NewIdRef() if hasattr(wx, "NewIdRef") else wx.NewId()
        ID_UPDATE = wx.NewIdRef() if hasattr(wx, "NewIdRef") else wx.NewId()

        html_markdown = markdown2.markdown(changelog_text, extras=["tables", "cuddled-lists"], safe_mode="escape")
        html_css = css_data.updater_css

        frame = wx.Dialog(self, -1, title="", size=(650, 500))
        frame.SetMinSize((650, 500))
        frame.SetWindowStyle(wx.STAY_ON_TOP)
        panel = wx.Panel(frame)

        if channel_switch:
            self.title_text = wx.StaticText(panel, label=tr("Switch to channel {channel}?", channel=self.constants.update_channel_label))
            self.description = wx.StaticText(panel, label=tr("Version {version} is ready (current: {current}).", version=booted_patcher_version, current=self.constants.patcher_version_label))
        else:
            self.title_text = wx.StaticText(panel, label=tr("New version of {app}", app=self.constants.patcher_name))
            self.description = wx.StaticText(panel, label=tr("Version {version} is available (current: {current}).", version=booted_patcher_version, current=self.constants.patcher_version_label))
        self.title_text.SetFont(_sf_font(19, wx.FONTWEIGHT_BOLD))
        self.description.SetFont(_sf_font(13, wx.FONTWEIGHT_NORMAL))
        self.description.Wrap(600)

        self.web_view = wx.html2.WebView.New(panel, style=wx.BORDER_SUNKEN)
        html_code = f'''
<html>
    <head>
        <style>{html_css}</style>
    </head>
    <body class="markdown-body">
        {html_markdown.replace("<a href=", "<a target='_blank' href=")}
    </body>
</html>
'''
        self.web_view.SetPage(html_code, "")
        self.web_view.Bind(wx.html2.EVT_WEBVIEW_NEWWINDOW, self._onWebviewNav)
        self.web_view.EnableContextMenu(False)

        self.close_button = wx.Button(panel, label=tr("Later"))
        self.close_button.Bind(wx.EVT_BUTTON, lambda event: frame.EndModal(wx.ID_CANCEL))
        self.view_button = wx.Button(panel, ID_GITHUB, label=tr("View on GitHub"))
        self.view_button.Bind(wx.EVT_BUTTON, lambda event: frame.EndModal(ID_GITHUB))
        self.install_button = wx.Button(panel, label=tr("Install now"))
        self.install_button.Bind(wx.EVT_BUTTON, lambda event: frame.EndModal(ID_UPDATE))
        self.install_button.SetDefault()

        buttonsizer = wx.BoxSizer(wx.HORIZONTAL)
        buttonsizer.Add(self.close_button, 0, wx.ALIGN_CENTRE | wx.RIGHT, 5)
        buttonsizer.AddStretchSpacer(1)
        buttonsizer.Add(self.view_button, 0, wx.ALIGN_CENTRE | wx.LEFT | wx.RIGHT, 5)
        buttonsizer.Add(self.install_button, 0, wx.ALIGN_CENTRE | wx.LEFT, 5)

        sizer = wx.BoxSizer(wx.VERTICAL)
        sizer.Add(self.title_text, 0, wx.ALIGN_CENTRE | wx.TOP, 20)
        sizer.Add(self.description, 0, wx.ALIGN_CENTRE | wx.BOTTOM, 20)
        sizer.Add(self.web_view, 1, wx.EXPAND | wx.LEFT | wx.RIGHT, 10)
        sizer.Add(buttonsizer, 0, wx.EXPAND | wx.ALL, 20)
        panel.SetSizer(sizer)
        frame.Centre()

        result = frame.ShowModal()

        if result == ID_GITHUB:
            webbrowser.open(update_github_url)
        elif result == ID_UPDATE:
            gui_update.UpdateFrame(
                parent=self,
                title=self.title,
                global_constants=self.constants,
                screen_location=self.GetPosition(),
                url=update_url,
                version_label=booted_patcher_version,
                changelog=changelog_text,
                sha256=sha256
            )

        frame.Destroy()

    def _onWebviewNav(self, event):
        webbrowser.open(event.GetURL())

    def on_show_test_info(self, event: wx.Event = None, initial_tab: int = 0):
        try:
            dialog = gui_test_info.TestExplanationDialog(self, self.constants, initial_tab=initial_tab)
            dialog.ShowModal()
            dialog.Destroy()
        except Exception as e:
            logging.error(f"Erreur info : {e}")

    def on_build_and_install(self, event: wx.Event = None):
        try:
            self.Hide()
            gui_build.BuildFrame(parent=None, title=self.title, global_constants=self.constants, screen_location=self.GetPosition())
            wx.CallAfter(self.Destroy)
        except Exception as e:
            logging.error(f"Erreur installation : {e}")

    def on_macos_config(self, event: wx.Event = None):
        try:
            gui_macos_configeration.MacosConfigFrame(
                parent=self,
                title=self.title,
                global_constants=self.constants,
                screen_location=self.GetPosition()
            )
        except Exception as e:
            logging.error(f"Erreur config macOS : {e}")
            return

    def on_edit_model(self, event: wx.Event = None):
        try:
            self.Disable()
            gui_model_change.ModelPickerFrame(
                parent=self,
                title=self.title,
                global_constants=self.constants,
                screen_location=self.GetPosition(),
            )
        except Exception as e:
            logging.error(f"Erreur modèle : {e}")

    def on_oc_settings(self, event: wx.Event = None):
        try:
            gui_oc_settings.OCSettingsFrame(
                parent=self,
                title=self.title,
                global_constants=self.constants,
                screen_location=self.GetPosition()
            )
        except Exception as e:
            logging.error(f"Erreur chargeur : {e}")
            return

    def on_golden_gate_direct(self, event: wx.Event = None):
        try:
            gui_golden_gate_direct.GoldenGateDirectInstallFrame(
                parent=self,
                title=self.title,
                global_constants=self.constants,
                screen_location=self.GetPosition(),
            )
        except Exception as e:
            logging.error(f"Erreur Golden Gate : {e}")
            return

    def on_create_macos_installer(self, event: wx.Event = None):
        try:
            gui_macos_installer_download.macOSInstallerDownloadFrame(
                parent=self,
                title=self.title,
                global_constants=self.constants,
                screen_location=self.GetPosition()
            )
        except Exception as e:
            logging.error(f"Erreur téléchargement : {e}")
            return

    def on_settings(self, event: wx.Event = None):
        try:
            gui_settings.SettingsFrame(
                parent=self,
                title=self.title,
                global_constants=self.constants,
                screen_location=self.GetPosition()
            )
        except Exception as e:
            logging.error(f"Erreur réglages : {e}")
            return
