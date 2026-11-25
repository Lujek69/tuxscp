#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Lista ikon LinuxSCP → atlasy 4×4 dla generatora obrazów, prompty (PROMPTS.md) i manifest (icons.json).

Każda ikona: nazwa, opis motywu (po angielsku – do promptu), opis po polsku, indeksy ImageIndex z WinSCP
(GlyphsModule.ExplorerImages) i nazwy z motywu, które zastępuje w kodzie.
Uruchom: python3 -I art/icons/gen_prompts.py
"""
import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))

# (nazwa, motyw EN, opis PL, [ImageIndex], [nazwy z motywu używane w kodzie])
GROUPS = [
  ("Operacje na plikach", [
    ("delete", "a bold red X cross", "Usuń", [2], ["edit-delete"]),
    ("rename", "a white document with a small blue text cursor / pencil underline", "Zmień nazwę", [3], []),
    ("properties", "a white document with a small gray gear or list lines and a blue 'i' badge", "Właściwości", [4], ["document-properties"]),
    ("new-folder", "a yellow folder with a green plus badge", "Utwórz katalog", [5], ["folder-new"]),
    ("new-file", "a white document with a green plus badge", "Nowy plik", [77], ["document-new"]),
    ("edit", "a white document with a diagonal yellow pencil", "Edytuj", [57], ["accessories-text-editor"]),
    ("open", "a white document with a small blue arrow pointing out to the upper right", "Otwórz (aplikacja skojarzona)", [58], ["document-open"]),
    ("copy", "two overlapping white documents", "Kopiuj", [78, 112], ["edit-copy"]),
    ("move", "a white document with a blue arrow pointing right", "Przenieś", [100, 113], []),
    ("copy-clipboard", "a white document over a brown clipboard, small arrow into the clipboard", "Kopiuj do schowka", [111], []),
    ("paste", "a brown clipboard with a white document on it", "Wklej ze schowka", [75], ["edit-paste"]),
    ("link", "a white document with a small curved blue shortcut arrow badge in the corner", "Dowiązanie / skrót", [60], ["insert-link"]),
    ("upload", "a white document with a bold green arrow pointing up", "Wyślij", [88], ["document-send"]),
    ("download", "a white document with a bold blue arrow pointing down", "Pobierz", [89], ["emblem-downloads"]),
    ("upload-delete", "a bold green arrow pointing up with a small red X badge", "Wyślij i usuń", [98], []),
    ("download-delete", "a bold blue arrow pointing down with a small red X badge", "Pobierz i usuń", [97], []),
  ]),
  ("Kolejka i transfer w tle", [
    ("upload-background", "a bold green arrow pointing up with a small clock badge", "Wyślij w tle", [108], []),
    ("download-background", "a bold blue arrow pointing down with a small clock badge", "Pobierz w tle", [107], []),
    ("queue", "a vertical list of three rows with small arrows on the left of each row", "Kolejka", [74], []),
    ("play", "a green right-pointing triangle (play)", "Wykonaj teraz / Wznów / Przetwarzaj", [70, 85, 96], ["media-playback-start"]),
    ("pause", "two vertical orange bars (pause)", "Wstrzymaj", [83, 84], ["media-playback-pause"]),
    ("cancel", "a red circle with a white X", "Anuluj element", [71], ["process-stop"]),
    ("cancel-all", "a vertical list of rows with a red circle X badge", "Anuluj wszystkie", [106], []),
    ("move-up", "a bold blue arrow pointing up", "Przesuń w górę", [72], []),
    ("move-down", "a bold blue arrow pointing down", "Przesuń w dół", [73], []),
    ("delete-completed", "a vertical list of rows with green check marks and a small red X badge", "Usuń ukończone", [99], ["edit-clear-all"]),
    ("show-query", "a white speech bubble with a blue question mark", "Pokaż pytanie", [67], ["dialog-question"]),
    ("show-error", "a red circle with a white exclamation mark", "Pokaż błąd", [68], ["dialog-error"]),
    ("show-prompt", "a yellow key", "Pokaż monit (hasło)", [69], ["dialog-password"]),
    ("once-empty", "an hourglass", "Po opróżnieniu kolejki", [94], []),
    ("shutdown", "a red power button symbol", "Wyłącz komputer", [93], ["system-shutdown"]),
    ("sleep", "a blue crescent moon", "Uśpij komputer", [105], []),
  ]),
  ("Nawigacja po katalogach", [
    ("back", "a bold blue arrow pointing left", "Wstecz", [6], ["go-previous"]),
    ("forward", "a bold blue arrow pointing right", "Dalej", [7], ["go-next"]),
    ("parent-dir", "a yellow folder with a green arrow curving up and to the left", "Katalog nadrzędny", [12], ["go-up"]),
    ("root-dir", "a yellow folder with a small slash symbol badge, arrow up to the top", "Katalog główny", [13, 14], ["go-top"]),
    ("home-dir", "a small house with a red roof", "Katalog domowy", [15], ["go-home"]),
    ("refresh", "two green circular arrows forming a circle", "Odśwież", [16], ["view-refresh"]),
    ("open-dir", "an open yellow folder with a small red bookmark ribbon", "Otwórz katalog/zakładkę", [18], ["folder-open"]),
    ("add-bookmark", "a red bookmark ribbon with a green plus badge", "Dodaj do zakładek", [54], ["bookmark-new"]),
    ("change-dir", "a yellow folder with a small down-pointing triangle beside it", "Zmień katalog", [29], ["folder"]),
    ("change-drive", "a gray hard disk drive", "Zmień dysk", [30], ["drive-harddisk"]),
    ("explore-dir", "an open yellow folder with a magnifying glass", "Otwórz w menedżerze plików", [56], ["system-file-manager"]),
    ("tree", "a small directory tree: three yellow folders connected by lines", "Drzewo katalogów", [76], ["view-restore"]),
    ("filter", "a blue funnel", "Filtr", [92], ["edit-find"]),
    ("find-files", "a magnifying glass over a white document", "Znajdź pliki", [95], ["system-search"]),
    ("sync-browsing", "two yellow folders linked by a chain link", "Synchronizuj przeglądanie", [59], ["network-transmit-receive"]),
    ("terminal", "a dark console window with a white '>_' prompt", "Otwórz terminal", [55], ["utilities-terminal"]),
  ]),
  ("Zaznaczanie i widok", [
    ("select", "a bold green plus sign over a small dotted selection rectangle", "Zaznacz pliki", [19], ["list-add"]),
    ("unselect", "a bold red minus sign over a small dotted selection rectangle", "Odznacz pliki", [20], ["list-remove"]),
    ("select-all", "three stacked rows all highlighted in blue", "Zaznacz wszystko", [21], ["edit-select-all"]),
    ("invert-selection", "three stacked rows alternately highlighted blue and white, with a small curved two-way arrow", "Odwróć zaznaczenie", [22], []),
    ("clear-selection", "three stacked white rows with a small eraser", "Wyczyść zaznaczenie", [23], ["edit-clear"]),
    ("restore-selection", "three stacked rows, two highlighted, with a small yellow curved undo arrow", "Odnów zaznaczenie", [86], ["edit-undo"]),
    ("view-large", "four large squares in a 2x2 grid", "Duże ikony", [8], []),
    ("view-small", "nine small squares in a 3x3 grid", "Małe ikony", [9], []),
    ("view-list", "small squares each followed by a line, in two columns", "Lista", [10], []),
    ("view-details", "rows of small squares followed by long lines, with a header row", "Szczegóły", [11], ["format-justify-fill"]),
    ("compare-dirs", "two side-by-side panels with a not-equal sign between them", "Porównaj katalogi", [52], ["edit-find-replace"]),
    ("synchronize", "two side-by-side panels with green circular arrows between them", "Synchronizuj", [66], ["media-playlist-repeat"]),
    ("keep-up-to-date", "a clock face with a small green circular arrow badge", "Utrzymuj aktualny katalog zdalny", [53], ["appointment-soon"]),
    ("custom-command", "a dark console window with a small yellow lightning bolt badge", "Polecenie własne (wpisz)", [90], []),
    ("preferences", "a gray gear wheel", "Preferencje / Konfiguruj", [28], ["preferences-system"]),
    ("server-info", "a blue server tower with a white 'i' badge", "Informacje o serwerze/protokole", [17], ["dialog-information"]),
  ]),
  ("Sortowanie i kolumny", [
    ("sort-name", "the letters 'A' above 'Z' with a small down arrow", "Sortuj wg nazwy / kolumna Nazwa", [31, 44], []),
    ("sort-ext", "a dot followed by three small letters with a down arrow (file extension)", "Sortuj wg rozszerzenia / kolumna", [32, 45], []),
    ("sort-date", "a small calendar page with a down arrow", "Sortuj wg daty / kolumna", [33, 48], []),
    ("sort-type", "a white document and a small image icon with a down arrow", "Sortuj wg typu / kolumna", [34, 46], []),
    ("sort-size", "three bars of increasing height with a down arrow", "Sortuj wg rozmiaru / kolumna", [35, 47], []),
    ("sort-rights", "a small padlock with 'rwx'-like dots and a down arrow", "Sortuj wg uprawnień / kolumna", [36, 49], []),
    ("sort-owner", "a single person silhouette with a down arrow", "Sortuj wg właściciela / kolumna", [38, 50], []),
    ("sort-group", "two person silhouettes with a down arrow", "Sortuj wg grupy / kolumna", [39, 51], []),
    ("sort-toggle", "an up arrow and a down arrow side by side", "Rosnąco/malejąco", [37], ["view-sort-ascending"]),
    ("sort-ascending", "bars of increasing length stacked top to bottom with an up arrow", "Sortuj rosnąco", [41], []),
    ("sort-descending", "bars of decreasing length stacked top to bottom with a down arrow", "Sortuj malejąco", [40], []),
    ("link-target", "a curved blue shortcut arrow pointing to a small document", "Kolumna Cel dowiązania", [82], []),
    ("local-tab", "a desktop computer monitor with a small green plus badge", "Nowa karta lokalna", [115], ["tab-new"]),
    ("remote-tab", "a blue server tower with a small green plus badge", "Nowa karta zdalna", [25], []),
    ("close-tab", "a browser-like tab shape with a small red X", "Zamknij kartę", [26], ["window-close"]),
    ("duplicate-tab", "two overlapping tab shapes", "Duplikuj kartę", [91], ["window-new"]),
  ]),
  ("Sesje i program", [
    ("sites", "a blue globe in front of a small server tower", "Strony (otwórz stronę)", [27], ["folder-remote"]),
    ("opened-tabs", "three stacked tab shapes with a small list", "Otwarte karty", [62], []),
    ("save-site", "a blue floppy disk", "Zapisz sesję jako stronę / Zapisz", [43], ["document-save"]),
    ("workspaces", "three overlapping window frames", "Przestrzenie robocze", [101], ["preferences-desktop"]),
    ("save-workspace", "a blue floppy disk with three small overlapping windows", "Zapisz przestrzeń roboczą", [102], ["document-save-as"]),
    ("disconnect", "a power plug and socket pulled apart, with a small red X", "Rozłącz sesję", [87, 116], ["network-offline"]),
    ("connect", "a power plug and socket joined together, green", "Zaloguj / połącz", [], ["network-connect"]),
    ("putty", "a dark console window with a small blue globe badge", "Otwórz w kliencie SSH", [64], []),
    ("quit", "an open door with a green arrow going out", "Zakończ", [61], ["system-log-out"]),
    ("about", "a blue circle with a white 'i'", "O programie", [65], ["help-about"]),
    ("help", "a blue book with a white question mark", "Spis treści pomocy", [79], ["help-contents"]),
    ("homepage", "a blue globe", "Strona domowa", [42], ["applications-internet"]),
    ("check-updates", "a blue globe with a small green circular arrow badge", "Sprawdź aktualizacje", [63], ["system-software-update"]),
    ("tips", "a yellow light bulb", "Pokaż porady", [110], ["dialog-information"]),
    ("computer", "a desktop computer monitor", "Komputer lokalny (karta)", [], ["computer"]),
    ("server", "a blue server tower", "Serwer (strona, karta sesji)", [], ["network-server"]),
  ]),
  ("Pozostałe", [
    ("folder", "a plain closed yellow folder", "Katalog", [], ["folder"]),
    ("lock", "a yellow padlock, closed", "Sesja szyfrowana (pasek stanu)", [], []),
    ("ok", "a bold green check mark", "Zgodne / OK", [], ["emblem-default"]),
    ("favorite", "a yellow star", "Zakładka", [], ["emblem-favorite"]),
    ("new-site", "a blue server tower with a small green star badge", "Nowa strona", [], ["list-add"]),
    ("upload-new", "a white document with a green star badge and a green right arrow", "Synchronizacja: nowy plik do wysłania", [], ["go-next"]),
    ("upload-update", "a white document with a green right arrow and a small circular refresh badge", "Synchronizacja: zaktualizuj zdalny", [], ["go-last"]),
    ("download-new", "a white document with a blue star badge and a blue left arrow", "Synchronizacja: nowy plik do pobrania", [], ["go-previous"]),
    ("download-update", "a white document with a blue left arrow and a small circular refresh badge", "Synchronizacja: zaktualizuj lokalny", [], ["go-first"]),
  ]),
  ("Edytor wbudowany", [
    ("cut", "a pair of open scissors with red handles", "Wytnij", [], ["edit-cut"]),
    ("undo", "a bold yellow curved arrow turning back to the left", "Cofnij", [], ["edit-undo"]),
    ("redo", "a bold yellow curved arrow turning forward to the right", "Ponów", [], ["edit-redo"]),
    ("select-all-text", "a white document whose text lines are all highlighted in blue", "Zaznacz wszystko (tekst)", [], ["edit-select-all"]),
    ("find-replace", "a magnifying glass with a small blue two-way arrow badge", "Zamień", [], ["edit-find-replace"]),
    ("find-next", "a magnifying glass with a small blue down arrow badge", "Znajdź następny", [], ["go-down"]),
    ("go-to-line", "a white document with a blue right arrow pointing at one highlighted line", "Idź do wiersza", [], ["go-jump"]),
    ("save-as", "a blue floppy disk with a small yellow pencil", "Zapisz jako", [], ["document-save-as"]),
    ("help-browser", "a blue circle with a white question mark", "Pomoc", [], ["help-browser"]),
  ]),
]

# Atlas poprawek: ikony blade w 16 px (dużo bieli, cienkie szare linie) – nowe motywy z grubszymi
# konturami i pełnymi kolorami. atlas/fix-1.png zastępuje te ikony (komórki w tej kolejności).
FIXES = [
  ("rename", "a white document with a THICK dark outline, and a LARGE bold blue text cursor 'I-beam' with a thick blue underline covering the lower half of the document"),
  ("open", "a white document with a THICK dark outline and a LARGE bold blue arrow, as wide as half the icon, pointing out of the document toward the upper right corner"),
  ("copy", "two overlapping documents with THICK dark outlines, the back one filled light blue, the front one white, clearly offset diagonally"),
  ("link", "a white document with a THICK dark outline and a LARGE solid blue curved shortcut arrow in a white rounded square badge covering the lower right third"),
  ("sort-ext", "a white document with a THICK dark outline and a LARGE solid orange tag/label shape on its lower half (meaning file extension), with a bold blue down arrow on the right; no text"),
  ("sort-size", "three SOLID BLUE vertical bars of increasing height with thick dark outlines, and a bold blue down arrow on the right"),
  ("sort-ascending", "three SOLID BLUE horizontal bars of increasing length from top to bottom with thick dark outlines, and a bold blue up arrow on the right"),
  ("sort-descending", "three SOLID BLUE horizontal bars of decreasing length from top to bottom with thick dark outlines, and a bold blue down arrow on the right"),
  ("close-tab", "a SOLID BLUE rounded browser-tab shape with a thick dark outline and a LARGE red circle with a white X on its right side"),
  ("duplicate-tab", "two overlapping SOLID BLUE rounded browser-tab shapes with thick dark outlines, the back one lighter blue, clearly offset"),
  ("disconnect", "a LARGE solid dark-gray power plug and a separate socket pulled apart with a visible gap, thick outlines, and a LARGE red circle with a white X between them"),
]

STYLE = (
  "A cohesive set of original desktop application toolbar icons for a two-panel file transfer program. "
  "Style: clean semi-flat icons in the spirit of classic desktop office/file-manager toolbars, bright friendly colors, "
  "subtle vertical gradient allowed, a thin darker outline around every shape, simple bold silhouettes that stay readable "
  "when scaled down to 16x16 pixels, minimal detail, front view (no perspective), consistent line weight and lighting "
  "across all icons. Fixed palette: folders warm yellow, documents white with gray outline, servers and network blue, "
  "positive/upload/play green, delete/stop/error red, navigation arrows blue. "
  "Background: fully transparent (or plain pure white if transparency is impossible). "
  "No text, no captions, no numbers, no letters (unless the description explicitly asks for a letter), "
  "no grid lines, no frames, no drop shadows."
)


def main():
  out = ["# Ikony LinuxSCP – atlasy do wygenerowania", "",
         "Każdy atlas to osobna rozmowa / osobne polecenie w ChatGPT. Wklej cały blok promptu.",
         "Gotowy obraz zapisz jako `art/icons/atlas/atlas-N.png` (N = numer atlasu).",
         "Jeśli ikona wyjdzie źle, wygeneruj tylko ją (prompt „pojedyncza ikona” na końcu) i zapisz jako",
         "`art/icons/atlas/<nazwa>.png` – skrypt wycinający bierze ją zamiast tej z atlasu.", "",
         "Wskazówki:",
         "- format kwadratowy 1024×1024, przezroczyste tło (jeśli opcja jest dostępna),",
         "- jeśli GPT doda napisy pod ikonami albo linie siatki – poproś „the same image without any text and grid lines”,",
         "- kolejność ikon w siatce ma znaczenie: od lewej do prawej, rząd po rzędzie.", ""]
  manifest = []
  for n, (title, icons) in enumerate(GROUPS, 1):
    cols = 4
    rows = (len(icons) + cols - 1) // cols
    out += [f"## Atlas {n}: {title} ({len(icons)} ikon, siatka {cols}×{rows})", ""]
    out += ["| # | nazwa | co przedstawia | w programie |", "|---|---|---|---|"]
    for i, (name, motif, pl, idx, theme) in enumerate(icons, 1):
      out.append(f"| {i} | `{name}` | {motif} | {pl} |")
      manifest.append({"atlas": n, "cell": i, "name": name, "motif": motif, "label": pl,
                       "imageIndex": idx, "themeNames": theme})
    lines = "\n".join(f"{i}. {motif}" for i, (_n, motif, *_r) in enumerate(icons, 1))
    out += ["", "Prompt:", "", "```",
            f"Create a single square image (1024x1024) containing exactly {len(icons)} icons arranged in a regular "
            f"grid of {cols} columns and {rows} rows, read left to right, top to bottom. Each icon is centered in its "
            f"own equal-sized cell with generous empty padding around it; icons must not touch or overlap each other "
            f"or the image edge." + (f" Leave the remaining {cols * rows - len(icons)} cell(s) at the end empty." if cols * rows != len(icons) else ""),
            "", STYLE, "", "Icons, in order:", lines, "```", ""]
  cols = 4
  rows = (len(FIXES) + cols - 1) // cols
  out += [f"## Atlas poprawek: blade ikony ({len(FIXES)} ikon, siatka {cols}×{rows})", "",
          "Ikony, które w 16 px wychodzą blade. Dołącz do rozmowy `atlas-1.png` (styl) i wklej prompt;",
          "wynik zapisz jako `art/icons/atlas/fix-1.png` – skrypt zastąpi nim te ikony.", "",
          "| # | nazwa | było | teraz |", "|---|---|---|---|"]
  motifs = {m["name"]: m["motif"] for m in manifest}
  for i, (name, motif) in enumerate(FIXES, 1):
    out.append(f"| {i} | `{name}` | {motifs[name]} | {motif} |")
  lines = "\n".join(f"{i}. {motif}" for i, (_n, motif) in enumerate(FIXES, 1))
  out += ["", "Prompt:", "", "```",
          f"Create a single square image (1024x1024) containing exactly {len(FIXES)} icons arranged in a regular "
          f"grid of {cols} columns and {rows} rows, read left to right, top to bottom. Each icon is centered in its "
          f"own equal-sized cell with generous empty padding around it; icons must not touch or overlap each other "
          f"or the image edge. Leave the remaining {cols * rows - len(FIXES)} cell(s) at the end empty.", "",
          STYLE, "",
          "These icons must stay clearly readable at 16x16 pixels: use THICK dark outlines (about twice as thick as "
          "usual), large solid saturated color areas, the key symbol filling most of the icon, and no thin light-gray "
          "lines or large empty white areas. Match the style of the attached icon atlas exactly.", "",
          "Icons, in order:", lines, "```", ""]
  out += ["## Pojedyncza ikona (poprawki)", "", "```",
          "Create a single square image (1024x1024) with exactly one icon, centered, with generous empty padding: "
          "<OPIS Z TABELI>.", "", STYLE,
          "Match the style of the attached icon atlas exactly.", "```", "",
          "(Dołącz do rozmowy któryś z gotowych atlasów, żeby styl się zgadzał.)", "",
          "## Logo programu", "", "```",
          "Design an original application logo icon for 'LinuxSCP', a desktop file transfer program (SFTP/FTP) with "
          "two file panels. Concept: two side-by-side panels or folders exchanging files, with a pair of opposite "
          "arrows (one green up/right, one blue down/left) between them; optionally a subtle hint of a server. "
          "Style: modern, friendly, slightly glossy semi-flat app icon, rounded square or no background shape, "
          "strong simple silhouette that is still recognizable at 16x16 pixels and looks rich at 256x256. "
          "Transparent background. No text, no letters. Do not imitate any existing product's logo.",
          "```", "",
          "Wygeneruj 3–4 warianty, wybierz najlepszy i zapisz jako `art/icons/atlas/logo.png`.", ""]
  with open(os.path.join(HERE, "PROMPTS.md"), "w", encoding="utf-8") as f:
    f.write("\n".join(out))
  with open(os.path.join(HERE, "icons.json"), "w", encoding="utf-8") as f:
    json.dump({"icons": manifest, "fixes": [n for n, _m in FIXES]}, f, ensure_ascii=False, indent=1)
    f.write("\n")
  used = sorted({i for m in manifest for i in m["imageIndex"]})
  print(f"{len(manifest)} ikon w {len(GROUPS)} atlasach, ImageIndex: {len(used)}")


if __name__ == "__main__":
  main()
