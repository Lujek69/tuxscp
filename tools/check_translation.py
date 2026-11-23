#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Wypisuje napisy tr("…") z kodu portu, których nie ma w słowniku tłumaczeń.

Użycie: check_translation.py <katalog_src> <słownik.json>
"""
import json
import os
import re
import sys

LITERAL = r'"(?:[^"\\]|\\.)*"'
TR = re.compile(r'\btr\(\s*((?:' + LITERAL + r'\s*)+)[,)]', re.S)


def c_unescape(s):
    return bytes(s, "utf-8").decode("unicode_escape").encode("latin-1").decode("utf-8")


def main(src, dict_path):
    known = json.load(open(dict_path, encoding="utf-8"))
    missing = {}
    for root, _d, files in os.walk(src):
        for fn in sorted(files):
            if not fn.endswith(".cpp"):
                continue
            text = open(os.path.join(root, fn), encoding="utf-8").read()
            for m in TR.finditer(text):
                parts = re.findall(LITERAL, m.group(1))
                s = c_unescape("".join(p[1:-1] for p in parts))
                if s not in known and not s.strip("%0123456789 ").strip() == "":
                    missing.setdefault(s, fn)
    for s, fn in sorted(missing.items(), key=lambda x: x[1]):
        print(f"{fn}: {json.dumps(s, ensure_ascii=False)}")
    print(f"\nBrak tłumaczenia: {len(missing)}", file=sys.stderr)


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
