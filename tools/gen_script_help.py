#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Pomoc poleceń skryptowych z WinSCP (TScript/TManagementScript::Register w core/Script.cpp,
opisy i pomoc w resource/TextsCore1.rc i TextsCore2.rc) -> JSON dla trybu skryptowego portu.

Użycie: gen_script_help.py <upstream> <wyjście.json>
"""
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gen_translation import read_rc  # noqa: E402


def main(upstream, out_path):
    src = os.path.join(upstream, "source")
    texts = {}
    for rc in ("TextsCore1.rc", "TextsCore2.rc"):
        texts.update(read_rc(os.path.join(src, "resource", rc)))
    script = open(os.path.join(src, "core", "Script.cpp"), encoding="utf-8", errors="replace").read()
    commands = []
    for m in re.finditer(r'Register\((?:L"([^"]+)"|([A-Z_]+_COMMAND)),\s*(\w+),\s*(\w+),', script):
        name = m.group(1) or {"EXIT_COMMAND": "exit", "COPYID_COMMAND": "copyid"}.get(m.group(2), "")
        if not name:
            continue
        desc = texts.get(m.group(3), "") if m.group(3) != "0" else ""
        commands.append({"name": name, "desc": desc, "help": texts.get(m.group(4), "")})
    with open(out_path, "w", encoding="utf-8") as f:
        json.dump(commands, f, ensure_ascii=False, indent=0)
    print(f"{len(commands)} poleceń")


if __name__ == "__main__":
    main(*sys.argv[1:3])
