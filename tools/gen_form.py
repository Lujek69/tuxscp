#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Konwertuje okna .dfm WinSCP do JSON-a czytanego przez DfmForm (mainwindow/src/dfmform.cpp).

Użycie: gen_form.py <upstream/source/forms> <katalog_wyjściowy> Nazwa [Nazwa...]
Zapisuje <katalog_wyjściowy>/<Nazwa>.json. Pomija listy obrazków, akcje i menu
(nie są częścią układu), dekoduje węzły TTreeView (Items.NodeData).
"""
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dfm import parse_file, walk  # noqa: E402

SKIP_CLASSES = {"TPngImageList", "TImageList", "TActionList", "TAction", "TPopupMenu", "TTBXPopupMenu",
                "TMenuItem", "TApplicationEvents", "TTimer", "TOpenDialog", "TSaveDialog", "TFontDialog",
                "TColorDialog", "TFindDialog", "TReplaceDialog"}
SKIP_PROPS = {"TabOrder", "Font.Charset", "ParentFont", "ParentShowHint", "DoubleBuffered", "ParentDoubleBuffered",
              "HelpType", "HelpKeyword", "ExplicitLeft", "ExplicitTop", "ExplicitWidth", "ExplicitHeight",
              "TextHeight", "PixelsPerInch", "OldCreateOrder", "Ctl3D", "ParentCtl3D", "Picture.Data"}


def decode_tree_nodes(hexdata):
    """TTreeNodes.WriteData (format 3): wersja, liczba węzłów, potem rekurencyjnie
    [rozmiar][ImageIndex][SelectedIndex][StateIndex][OverlayIndex][Data:8][Count][?:1][len:1][UTF-16]."""
    data = bytes.fromhex(hexdata)
    pos = 0

    def u8():
        nonlocal pos
        v = data[pos]
        pos += 1
        return v

    def i32():
        nonlocal pos
        v = struct.unpack_from("<i", data, pos)[0]
        pos += 4
        return v

    def node():
        nonlocal pos
        size = i32()
        start = pos
        image, selected, _state, _overlay = i32(), i32(), i32(), i32()
        pos += 8              # Data (wskaźnik)
        count = i32()
        pos += 1              # flagi
        n = u8()
        text = data[pos:pos + 2 * n].decode("utf-16-le")
        pos = start + size
        return {"text": text, "image": image, "tag": selected,
                "children": [node() for _ in range(count)]}

    _version = u8()
    top = i32()
    return [node() for _ in range(top)]


def clean(obj):
    if obj["class"] in SKIP_CLASSES:
        return None
    props = {}
    for k, v in obj["props"].items():
        if k in SKIP_PROPS or k.startswith("On"):
            continue
        if isinstance(v, dict) and "binary" in v:
            if k == "Items.NodeData":
                props["nodes"] = decode_tree_nodes(v["hex"])
            continue
        props[k] = v
    out = {"name": obj["name"], "class": obj["class"], "props": props}
    children = [c for c in (clean(c) for c in obj["children"]) if c]
    if children:
        out["children"] = children
    return out


def form_actions(root):
    """Podpisy i podpowiedzi akcji formularza – dla przycisków z właściwością Action."""
    out = {}
    for o, _ in walk(root):
        if o["class"] == "TAction" and o["name"]:
            p = o["props"]
            out[o["name"]] = {"caption": p.get("Caption", ""), "hint": p.get("Hint", "")}
    return out


def main(forms, out_dir, names):
    os.makedirs(out_dir, exist_ok=True)
    for name in names:
        parsed = parse_file(os.path.join(forms, name + ".dfm"))
        tree = clean(parsed)
        tree["actions"] = form_actions(parsed)
        tree["_source"] = f"Wygenerowane z upstream/source/forms/{name}.dfm przez tools/gen_form.py"
        with open(os.path.join(out_dir, name + ".json"), "w", encoding="utf-8") as f:
            json.dump(tree, f, ensure_ascii=False, separators=(",", ":"))
        print(f"{name}: ok")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2], sys.argv[3:])
