#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Buduje słownik tłumaczeń angielski -> inny język z tłumaczeń WinSCP.

WinSCP trzyma tłumaczenia w upstream/translations/XX.ini:
  [Okno.dfm]      Ścieżka.Kontrolki.Caption="…", .Hint, .Items.Strings.N
  [TextsWin1.rc]  IDENTYFIKATOR="…"   (komunikaty z plików zasobów)
Angielskie oryginały są w upstream/source/forms/*.dfm i source/resource/*.rc.
Łącząc je po kluczu dostajemy pary (angielski, polski), których Qt użyje jak
zwykłego tłumaczenia tr() – bez ręcznego tłumaczenia każdego napisu.

Użycie: gen_translation.py <upstream> <XX> <wyjście.json> [dodatkowe.json]
"""
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dfm import parse_file, walk  # noqa: E402

PRINTF = re.compile(r"%(?:\.\d+)?[-+ #0]*\d*(?:\.\d+)?[sdxXuc]")


def unescape(s):
    """Napisy w .ini i .rc: \\n, \\t, \\\\, \\", ""."""
    out, i = [], 0
    while i < len(s):
        c = s[i]
        if c == "\\" and i + 1 < len(s):
            n = s[i + 1]
            out.append({"n": "\n", "r": "\r", "t": "\t", "\\": "\\", '"': '"'}.get(n, "\\" + n))
            i += 2
            continue
        out.append(c)
        i += 1
    return "".join(out).replace('""', '"')


def normalize(s):
    """Postać używana w kodzie portu: %1, %2… zamiast %s/%d, bez znaczników ** (MainInstructions)."""
    n = 0

    def rep(_m):
        nonlocal n
        n += 1
        return f"%{n}"
    s = s.replace("%%", "\0")
    s = PRINTF.sub(rep, s)
    return s.replace("\0", "%").replace("**", "")


def read_ini(path):
    sections, cur = {}, None
    with open(path, encoding="utf-8-sig", errors="replace") as f:
        for line in f:
            line = line.rstrip("\r\n")
            if line.startswith("[") and line.endswith("]"):
                cur = sections.setdefault(line[1:-1], {})
            elif cur is not None and "=" in line:
                k, _, v = line.partition("=")
                if v.startswith('"') and v.endswith('"'):
                    v = v[1:-1]
                cur[k] = unescape(v)
    return sections


def read_rc(path):
    out = {}
    text = open(path, encoding="utf-8", errors="replace").read()
    # Napis może być sklejony z kilku "…" w kolejnych wierszach; \s* tylko przed kolejnym cudzysłowem,
    # żeby nie zjeść początku następnego wiersza (co psuło dopasowanie ^ dla co drugiej pozycji)
    # TextsCore2.rc: identyfikator w osobnym wierszu, napis od następnego ("ID,\n  "…"\n  "…"")
    for m in re.finditer(r'^[ \t]*([A-Z_][A-Z_0-9]*)[ \t]*,[ \t]*\n?[ \t]*((?:"(?:[^"\\]|\\.|"")*"(?:\s*(?="))?)+)', text, re.M):
        parts = re.findall(r'"((?:[^"\\]|\\.|"")*)"', m.group(2))
        out[m.group(1)] = unescape("".join(parts))
    return out


# Stałe VCL (Vcl.Consts) – nie ma ich w repozytorium WinSCP, a tłumaczenia są w [WinSCP_DRC.rc]
VCL_CONSTS = {
    "Vcl_Consts_SMsgDlgAbort": "&Abort", "Vcl_Consts_SMsgDlgAll": "&All", "Vcl_Consts_SMsgDlgCancel": "Cancel",
    "Vcl_Consts_SMsgDlgClose": "&Close", "Vcl_Consts_SMsgDlgConfirm": "Confirm", "Vcl_Consts_SMsgDlgError": "Error",
    "Vcl_Consts_SMsgDlgHelp": "&Help", "Vcl_Consts_SMsgDlgIgnore": "&Ignore",
    "Vcl_Consts_SMsgDlgInformation": "Information", "Vcl_Consts_SMsgDlgNo": "&No",
    "Vcl_Consts_SMsgDlgNoToAll": "N&o to All", "Vcl_Consts_SMsgDlgOK": "OK", "Vcl_Consts_SMsgDlgRetry": "&Retry",
    "Vcl_Consts_SMsgDlgWarning": "Warning", "Vcl_Consts_SMsgDlgYes": "&Yes", "Vcl_Consts_SMsgDlgYesToAll": "Yes to &All",
    "Vcl_Consts_SCancelButton": "Cancel", "Vcl_Consts_SOKButton": "OK",
}


def read_pas_resourcestrings(source_dir):
    """resourcestring z plików .pas: klucz jak w [WinSCP_DRC.rc] – Unit_SNazwa (Unit z wielkiej litery)."""
    out = dict(VCL_CONSTS)
    for root, _dirs, files in os.walk(source_dir):
        for fn in files:
            if not fn.lower().endswith(".pas"):
                continue
            unit = os.path.splitext(fn)[0].capitalize()
            text = open(os.path.join(root, fn), encoding="utf-8", errors="replace").read()
            for block in re.finditer(r"^resourcestring\s*(.*?)^(?:implementation|const|type|var|function|procedure|interface|uses)\b",
                                     text, re.M | re.S | re.I):
                for m in re.finditer(r"^\s*(\w+)\s*=\s*((?:'(?:[^']|'')*'\s*\+?\s*)+);", block.group(1), re.M):
                    value = "".join(p.replace("''", "'") for p in re.findall(r"'((?:[^']|'')*)'", m.group(2)))
                    out[f"{unit}_{m.group(1)}"] = value
    return out


def dfm_values(form_path):
    """{(nazwa_komponentu, właściwość): angielski} oraz właściwości formularza."""
    root = parse_file(form_path)
    values = {}
    for o, _ in walk(root):
        name = o["name"] if o is not root else ""
        for k, v in o["props"].items():
            if isinstance(v, str):
                values[(name, k)] = v
            elif isinstance(v, dict) and "collection" in v:
                # Kolumny list / panele paska stanu: klucz "Komponent.itemN.Caption"
                for i, item in enumerate(v["collection"]):
                    for ck, cv in item.items():
                        if isinstance(cv, str):
                            values[(name, f"item{i}.{ck}")] = cv
            elif isinstance(v, dict) and "list" in v and k.endswith(".Strings"):
                for i, item in enumerate(v["list"]):
                    if isinstance(item, str):
                        values[(name, f"{k}.{i}")] = item
    return root, values


def vote(pairs, e, t, weight):
    """Głos na tłumaczenie: ten sam angielski tekst bywa w kilku miejscach przetłumaczony różnie
    (słownik nie zna kontekstu) – wygrywa najczęstsze, a przy remisie wyższa waga (.rc przed .dfm)."""
    pairs.setdefault(e, {})
    pairs[e][t] = pairs[e].get(t, 0) + weight


def add(pairs, en, tr, weight=2):
    if not en or not tr or en == tr:
        return
    # Wieloczęściowe: "Krótki|Długi" (Hint) i "Tekst|&Przycisk1|&Przycisk2" (komunikaty)
    en_parts, tr_parts = en.split("|"), tr.split("|")
    candidates = [(en, tr)]
    if len(en_parts) == len(tr_parts) and len(en_parts) > 1:
        candidates += list(zip(en_parts, tr_parts))
    for e, t in candidates:
        e, t = normalize(e), normalize(t)
        if e and t and e != t:
            vote(pairs, e, t, weight)
            # Znacznik "X" WinSCP (napis ustawiany w kodzie): "&LocalX" -> "&Local"
            if re.search(r"[a-z.)]X$", e) and t.endswith("X"):
                vote(pairs, e[:-1], t[:-1], weight)
            # Bez klawiszy skrótu (np. tekst w drzewie, w tytule okna)
            e2, t2 = e.replace("&&", "\0").replace("&", "").replace("\0", "&"), \
                t.replace("&&", "\0").replace("&", "").replace("\0", "&")
            if e2 != e:
                vote(pairs, e2, t2, weight - 1)
            # Bez końcowego dwukropka/wielokropka (etykiety używane w innym miejscu)
            if e2.endswith(":") and t2.endswith(":"):
                vote(pairs, e2[:-1], t2[:-1], weight - 1)


def resolve(pairs):
    """Pierwsze napotkane tłumaczenie (kolejność sekcji w pliku tłumaczenia)."""
    return {e: next(iter(ts)) for e, ts in pairs.items()}


# Napisy ustawiane w kodzie WinSCP na kontrolkach okna głównego (np. ScpCommander.cpp: LocalMenuButton->
# Caption = LoadStr(LOCAL_MENU_CAPTION)) – ich tłumaczenie z .rc ma pierwszeństwo przed tym samym
# angielskim tekstem w innym oknie (np. "&Local" na przycisku kierunku synchronizacji)
RC_PRIORITY = {"LOCAL_MENU_CAPTION", "REMOTE_MENU_CAPTION", "LEFT_MENU_CAPTION", "RIGHT_MENU_CAPTION"}


def main(upstream, lang, out_path, extra_path=None):
    forms = os.path.join(upstream, "source", "forms")
    ini = read_ini(os.path.join(upstream, "translations", f"{lang}.ini"))
    pairs, priority = {}, {}
    stats = {"dfm": 0, "rc": 0, "missing": 0}
    for section, entries in ini.items():
        if section.endswith(".dfm"):
            path = os.path.join(forms, section)
            if not os.path.exists(path):
                continue
            _root, values = dfm_values(path)
            for key, translated in entries.items():
                parts = key.split(".")
                # Ścieżka.Komponentu.Właściwość[.Strings.N]
                if len(parts) >= 3 and re.fullmatch(r"item\d+", parts[-2]):
                    comp, prop = parts[-3], ".".join(parts[-2:])
                elif len(parts) >= 3 and parts[-2] == "Strings":
                    comp, prop = (parts[-4] if len(parts) >= 4 else ""), ".".join(parts[-3:])
                elif len(parts) >= 2:
                    comp, prop = parts[-2], parts[-1]
                else:
                    comp, prop = "", parts[0]
                en = values.get((comp, prop))
                if en is None:
                    stats["missing"] += 1
                    continue
                add(pairs, en, translated)
                stats["dfm"] += 1
        elif section == "WinSCP_DRC.rc":
            english = read_pas_resourcestrings(os.path.join(upstream, "source"))
            for key, translated in entries.items():
                if key in english:
                    add(pairs, english[key], translated.replace("\r\n", "\n"), 3)
                    stats["rc"] += 1
        elif section.endswith(".rc"):
            rc = os.path.join(upstream, "source", "resource", section)
            if not os.path.exists(rc):
                continue
            english = read_rc(rc)
            for key, translated in entries.items():
                if key in english:
                    add(pairs, english[key], translated, 3)
                    if key in RC_PRIORITY:
                        add(priority, english[key], translated, 3)
                    stats["rc"] += 1
    pairs = resolve(pairs)
    pairs.update(resolve(priority))
    if extra_path and os.path.exists(extra_path):
        with open(extra_path, encoding="utf-8") as f:
            for e, t in json.load(f).items():
                pairs[e] = t    # tłumaczenia napisów portu (nie ma ich w WinSCP)
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        json.dump(pairs, f, ensure_ascii=False, indent=0, sort_keys=True)
    print(f"{lang}: {len(pairs)} par (z .dfm: {stats['dfm']}, z .rc: {stats['rc']}, "
          f"bez angielskiego odpowiednika: {stats['missing']})")


if __name__ == "__main__":
    main(*sys.argv[1:5])
