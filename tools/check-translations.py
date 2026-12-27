#!/usr/bin/env python3
"""
Check GUI translation coverage across all locale catalogs.

Usage: python3 tools/check-translations.py
"""

import ast
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GUI_DIR = ROOT / "bridgepatcher" / "wx_gui"
LOCALES_DIR = ROOT / "bridgepatcher" / "locales"
LANGUAGES = ("fr", "zh", "de", "es", "it")


def catalog() -> dict:
    merged = {code: {} for code in LANGUAGES}
    for path in sorted(LOCALES_DIR.glob("*.json")):
        with open(path, "r", encoding="utf-8") as f:
            data = json.load(f)
        for code, entries in data.items():
            if code in merged:
                merged[code].update(entries)
    return merged


def wrapped_strings() -> set:
    strings = set()
    for path in sorted(GUI_DIR.glob("*.py")):
        tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
        for node in ast.walk(tree):
            if not isinstance(node, ast.Call):
                continue
            fn = node.func
            name = fn.id if isinstance(fn, ast.Name) else (fn.attr if isinstance(fn, ast.Attribute) else "")
            if name not in ("tr", "L") or not node.args:
                continue
            arg = node.args[0]
            if isinstance(arg, ast.Constant) and isinstance(arg.value, str):
                strings.add(arg.value)
    return strings


def main() -> int:
    cat = catalog()
    strings = wrapped_strings()
    print(f"{len(strings)} translated UI strings, {len(cat['fr'])} entries in FR catalog")
    missing = {code: sorted(s for s in strings if s not in cat[code]) for code in LANGUAGES}
    bad_keys = sorted(set(cat["fr"]) - strings)
    if bad_keys:
        print(f"\n{len(bad_keys)} catalog entries not found as tr() literals (check for typos):")
        for s in bad_keys[:40]:
            print(f"  - {s!r}")
    total_missing = 0
    for code, items in missing.items():
        total_missing += len(items)
        print(f"\n{code}: {len(items)} missing")
        for s in items[:25]:
            print(f"  - {s!r}")
    return 1 if total_missing or bad_keys else 0


if __name__ == "__main__":
    sys.exit(main())
