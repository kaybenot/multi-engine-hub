#!/usr/bin/env python3
"""Every tr("...") / trf("...") text in src/app has a translation in each locales/<code>.json, with the same
"{}" placeholders, and no translation is left over. Run by CI: python3 scripts/check_locales.py"""
import json
import re
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[1]
keys = set()
for f in (root / "src" / "app").glob("*.cpp"):
    for m in re.finditer(r'\btrf?\(\s*"((?:[^"\\]|\\.)*)"', f.read_text(encoding="utf-8")):
        keys.add(bytes(m.group(1), "utf-8").decode("unicode_escape"))
ok = True
for loc in sorted((root / "locales").glob("*.json")):
    strings = json.loads(loc.read_text(encoding="utf-8")).get("strings", {})
    for k in sorted(keys - strings.keys()):
        print(f"{loc.name}: missing {k!r}")
        ok = False
    for k in sorted(strings.keys() - keys):
        print(f"{loc.name}: unused {k!r}")
        ok = False
    for k, v in strings.items():
        if k in keys and k.count("{}") != v.count("{}"):
            print(f"{loc.name}: placeholders differ in {k!r}")
            ok = False
print(f"{len(keys)} texts checked" if ok else "ERROR: translations are out of date")
sys.exit(0 if ok else 1)
