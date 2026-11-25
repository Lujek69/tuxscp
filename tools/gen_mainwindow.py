#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generuje mainwindow.json (menu, paski narzędzi, akcje) z plików .dfm WinSCP.

Użycie: gen_mainwindow.py <upstream/source/forms> <wyjście.json>
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dfm import parse_file, walk  # noqa: E402

# Delphi TShortCut -> tekst QKeySequence
VK = {0x08: "Backspace", 0x09: "Tab", 0x0D: "Return", 0x1B: "Esc", 0x20: "Space",
      0x21: "PgUp", 0x22: "PgDown", 0x23: "End", 0x24: "Home", 0x25: "Left",
      0x26: "Up", 0x27: "Right", 0x28: "Down", 0x2D: "Ins", 0x2E: "Del",
      0x6A: "*", 0x6B: "+", 0x6D: "-", 0x6E: ".", 0x6F: "/",
      0xBA: ";", 0xBB: "=", 0xBC: ",", 0xBD: "-", 0xBE: ".", 0xBF: "/", 0xC0: "`",
      0xDB: "[", 0xDC: "\\", 0xDD: "]", 0xDE: "'"}
for c in range(0x30, 0x3A):
    VK[c] = chr(c)
for c in range(0x41, 0x5B):
    VK[c] = chr(c)
for n in range(24):
    VK[0x70 + n] = f"F{n + 1}"
for n in range(10):
    VK[0x60 + n] = f"Num+{n}"


def shortcut(v):
    if not isinstance(v, int) or v == 0:
        return None
    key = VK.get(v & 0xFF)
    if key is None:
        return None
    mods = ""
    if v & 0x4000:
        mods += "Ctrl+"
    if v & 0x8000:
        mods += "Alt+"
    if v & 0x2000:
        mods += "Shift+"
    return mods + key


def ident(v):
    return v["ident"] if isinstance(v, dict) and "ident" in v else v


def action_name(v):
    a = ident(v)
    return a.split(".")[-1] if isinstance(a, str) else None


def load_actions(forms):
    actions = {}
    root = parse_file(os.path.join(forms, "NonVisual.dfm"))
    for o, _ in walk(root):
        if o["class"] != "TAction" or not o["name"]:
            continue
        p = o["props"]
        hint = p.get("Hint", "")
        short, _, long_ = hint.partition("|")
        a = {"caption": p.get("Caption", ""), "hint": short, "statusTip": long_ or short}
        if "ImageIndex" in p:
            a["image"] = p["ImageIndex"]
        sc = shortcut(p.get("ShortCut"))
        if sc:
            a["shortcut"] = sc
        sec = p.get("SecondaryShortCuts")
        if isinstance(sec, dict) and "list" in sec:
            a["secondaryShortcuts"] = sec["list"]
        for k_in, k_out in (("Category", "category"), ("GroupIndex", "group"),
                            ("AutoCheck", "autoCheck"), ("Checked", "checked"),
                            ("Visible", "visible"), ("Enabled", "enabled")):
            if k_in in p:
                a[k_out] = p[k_in]
        actions[o["name"]] = a
    return actions


def item(o):
    """Element TB2K/TBX -> słownik."""
    cls, p = o["class"], o["props"]
    it = {}
    if o["name"]:
        it["name"] = o["name"]
    if cls == "TTBXSeparatorItem" or p.get("Caption") == "-":
        return {"type": "separator"}
    if cls == "TTBXLabelItem":
        it["type"] = "label"
    elif cls in ("TTBXComboBoxItem", "TTBXDropDownItem", "TTBXEditItem"):
        it["type"] = "combo"
    elif cls == "TTBXColorItem":
        it["type"] = "color"
    elif cls in ("TTBXSubmenuItem", "TTBSubmenuItem"):
        it["type"] = "submenu"
    else:
        it["type"] = "item"
    if "Action" in p:
        it["action"] = action_name(p["Action"])
    if "Caption" in p:
        it["caption"] = p["Caption"]
    if "Hint" in p:
        it["hint"] = p["Hint"].partition("|")[0]
    if "ImageIndex" in p:
        it["image"] = p["ImageIndex"]
    sc = shortcut(p.get("ShortCut"))
    if sc:
        it["shortcut"] = sc
    if ident(p.get("DisplayMode")) == "nbdmImageAndText":
        it["showText"] = True
    if p.get("DropdownCombo"):
        it["split"] = True
    if "tboDropdownArrow" in (p.get("Options") or {}).get("set", []):
        it["dropdownArrow"] = True
    if p.get("RadioItem"):
        it["radio"] = True
    if p.get("Visible") is False:
        it["visible"] = False
    if "EditWidth" in p:
        it["width"] = p["EditWidth"]
    if it["type"] == "combo" and "Width" in p:
        it["width"] = p["Width"]
    children = [item(c) for c in o["children"]]
    if children:
        it["items"] = children
        if it["type"] == "item":
            it["type"] = "submenu"
    return it


def toolbar(o):
    p = o["props"]
    return {
        "name": o["name"],
        "caption": p.get("Caption", o["name"]),
        "items": [item(c) for c in o["children"]],
        "stretch": bool(p.get("Stretch", False)),
    }


# ScpCommander.ToolbarsLayout z WinConfiguration.cpp (domyślny układ):
# nazwa=widoczny:dok:rząd+pozycja
DEFAULT_LAYOUT = (
    "Queue=1::0+-1,Menu=1:TopDock:0+0,Preferences=1:TopDock:1+228,Session=0:TopDock:1+602,"
    "Sort=0:TopDock:2+0,Commands=1:TopDock:1+0,Updates=1:TopDock:1+596,Transfer=1:TopDock:1+341,"
    "CustomCommands=0:TopDock:3+0,RemoteHistory=1:RemoteTopDock:0+172,"
    "RemoteNavigation=1:RemoteTopDock:0+252,RemotePath=1:RemoteTopDock:0+0,"
    "RemoteFile=1:RemoteTopDock:1+0,RemoteSelection=1:RemoteTopDock:1+345,"
    "LocalHistory=1:LocalTopDock:0+207,LocalNavigation=1:LocalTopDock:0+287,"
    "LocalPath=1:LocalTopDock:0+0,LocalFile=1:LocalTopDock:1+0,LocalSelection=1:LocalTopDock:1+329,"
    "Toolbar2=0:BottomDock:1+0,CommandLine=0:BottomDock:0+0")


# ScpExplorer.ToolbarsLayout z WinConfiguration.cpp (interfejs Explorer)
EXPLORER_LAYOUT = (
    "Queue=1::0+-1,Menu=1:TopDock:0+0,Buttons=1:TopDock:2+0,Selection=0:TopDock:3+0,Session=0:TopDock:6+0,"
    "Preferences=1:TopDock:4+0,Sort=0:TopDock:5+0,Address=1:TopDock:1+0,Updates=1:TopDock:4+393,"
    "Transfer=1:TopDock:4+171,CustomCommands=0:TopDock:7+0")


def layout(text=DEFAULT_LAYOUT):
    out = {}
    for entry in text.split(","):
        if not entry:
            continue
        name, _, rest = entry.partition("=")
        vis, dock, pos = rest.split(":")
        row, _, x = pos.partition("+")
        out[name] = {"visible": vis == "1", "dock": dock, "row": int(row), "pos": int(x)}
    return out


def layout_key(toolbar_name):
    # SessionToolbar2 -> Session, Toolbar2Toolbar -> Toolbar2, QueueToolbar -> Queue
    n = toolbar_name
    if n.endswith("Toolbar2"):
        n = n[:-len("Toolbar2")]
    elif n.endswith("Toolbar"):
        n = n[:-len("Toolbar")]
    return n


def build(roots, lay):
    """Menu i paski z formularzy (kolejne nadpisują wcześniejsze o tej samej nazwie)."""
    docks = {}
    menubar = None
    seen = {}
    for root in roots:
        for o, parent in walk(root):
            if o["class"] != "TTBXToolbar" or not parent or parent["class"] != "TTBXDock":
                continue
            if o["props"].get("MenuBar"):
                menubar = [item(c) for c in o["children"]]
                continue
            tb = toolbar(o)
            if not tb["items"]:
                continue
            key = layout_key(o["name"])
            tb.update(lay.get(key, {"visible": True, "dock": parent["name"], "row": 0, "pos": 0}))
            if not tb["dock"]:
                tb["dock"] = parent["name"]
            if o["name"] in seen:   # pasek odziedziczony i zmieniony w formularzu potomnym
                old = seen[o["name"]]
                docks[old["dock"]].remove(old)
            seen[o["name"]] = tb
            docks.setdefault(tb["dock"], []).append(tb)
    for tbs in docks.values():
        tbs.sort(key=lambda t: (t["row"], t["pos"]))
    return menubar, docks


def main(forms, out_path):
    actions = load_actions(forms)
    commander = parse_file(os.path.join(forms, "ScpCommander.dfm"))
    explorer = parse_file(os.path.join(forms, "ScpExplorer.dfm"))
    base = parse_file(os.path.join(forms, "CustomScpExplorer.dfm"))
    menubar, docks = build((base, commander), layout())
    explorer_menubar, explorer_docks = build((base, explorer), layout(EXPLORER_LAYOUT))

    used = set()

    def collect(items):
        for it in items:
            if it.get("action"):
                used.add(it["action"])
            collect(it.get("items", []))
    for mb, dk in ((menubar, docks), (explorer_menubar, explorer_docks)):
        collect(mb)
        for tbs in dk.values():
            for tb in tbs:
                collect(tb["items"])

    data = {
        "_source": "Wygenerowane z upstream/source/forms/{ScpCommander,ScpExplorer,CustomScpExplorer,NonVisual}.dfm "
                   "przez tools/gen_mainwindow.py – nie edytować ręcznie.",
        "actions": dict(sorted(actions.items())),   # także akcje do menu budowanych w kodzie
        "menubar": menubar,
        "docks": docks,
        # Interfejs Explorer (ScpExplorer.dfm): jeden panel zdalny z drzewem, pasek adresu
        "explorer": {"menubar": explorer_menubar, "docks": explorer_docks},
    }
    with open(out_path, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=1, ensure_ascii=False)
    missing = sorted(a for a in used if a not in actions)
    print(f"akcje: {len(data['actions'])}, paski: "
          f"{sum(len(v) for v in docks.values())}, brakujące akcje: {missing}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
