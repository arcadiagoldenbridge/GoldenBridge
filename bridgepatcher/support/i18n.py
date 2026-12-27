"""
i18n.py: Interface translation system for GoldenBridge

Translations live in JSON catalogs under ``bridgepatcher/locales/``.  Each
catalog maps a canonical English UI string to its translation, e.g.::

    {"fr": {"Settings": "Réglages"}}

``tr()`` looks up the active language and falls back to the original English
string when no translation is available, so adding a new UI label never breaks
the interface.  ``set_language()`` persists the choice in the global settings
plist shared by the app, the auto-patcher and the LaunchAgents.
"""

import json
import logging
from pathlib import Path

from . import global_settings


LANGUAGES: dict = {
    "en": "English",
    "fr": "Français",
    "zh": "简体中文",
    "de": "Deutsch",
    "es": "Español",
    "it": "Italiano",
}

DEFAULT_LANGUAGE: str = "fr"
SETTINGS_KEY: str = "AppLanguage"
CATALOG_DIR: Path = Path(__file__).resolve().parent.parent / "locales"

_catalog: dict = {}
_current_language: str = DEFAULT_LANGUAGE


def load_catalogs() -> None:
    """Merge every ``*.json`` file in ``CATALOG_DIR`` into the active catalog."""
    global _catalog
    catalog: dict = {code: {} for code in LANGUAGES}
    if CATALOG_DIR.is_dir():
        for path in sorted(CATALOG_DIR.glob("*.json")):
            try:
                with open(path, "r", encoding="utf-8") as f:
                    data = json.load(f)
            except (OSError, ValueError) as e:
                logging.error(f"Could not load translation catalog {path}: {e}")
                continue
            if not isinstance(data, dict):
                logging.error(f"Invalid translation catalog {path}: expected an object")
                continue
            for code, entries in data.items():
                if code in catalog and isinstance(entries, dict):
                    catalog[code].update(entries)
    _catalog = catalog


def language_choices() -> list:
    """Native names of the available languages, for the Settings dropdown."""
    return list(LANGUAGES.values())


def code_for_name(name: str) -> str:
    """Reverse lookup of a language's native name to its code."""
    return next((code for code, label in LANGUAGES.items() if label == name), DEFAULT_LANGUAGE)


def get_language() -> str:
    return _current_language


def set_language(code: str, persist: bool = False) -> str:
    """Activate a language by code (or native name) and optionally save it."""
    global _current_language
    if code in LANGUAGES.values():
        code = code_for_name(code)
    if code not in LANGUAGES:
        logging.warning(f"Unknown language {code!r}, falling back to {DEFAULT_LANGUAGE}")
        code = DEFAULT_LANGUAGE
    _current_language = code
    if persist:
        global_settings.GlobalEnviromentSettings().write_property(SETTINGS_KEY, code)
    return code


def init_language() -> str:
    """Load catalogs and apply the language stored in the global settings."""
    load_catalogs()
    stored = None
    try:
        stored = global_settings.GlobalEnviromentSettings().read_property(SETTINGS_KEY)
    except Exception as e:
        logging.warning(f"Could not read saved language: {e}")
    return set_language(stored or DEFAULT_LANGUAGE)


def tr(text: str, **kwargs) -> str:
    """Translate ``text`` into the active language, with English fallback."""
    translated = _catalog.get(_current_language, {}).get(text, text)
    if kwargs:
        try:
            return translated.format(**kwargs)
        except (KeyError, IndexError, ValueError):
            logging.debug(f"Could not format translation for {text!r}")
            return translated
    return translated


# Short alias used throughout the wx GUI
L = tr
