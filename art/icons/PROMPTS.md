# Ikony TuxSCP – atlasy do wygenerowania

Każdy atlas to osobna rozmowa / osobne polecenie w ChatGPT. Wklej cały blok promptu.
Gotowy obraz zapisz jako `art/icons/atlas/atlas-N.png` (N = numer atlasu).
Jeśli ikona wyjdzie źle, wygeneruj tylko ją (prompt „pojedyncza ikona” na końcu) i zapisz jako
`art/icons/atlas/<nazwa>.png` – skrypt wycinający bierze ją zamiast tej z atlasu.

Wskazówki:
- format kwadratowy 1024×1024, przezroczyste tło (jeśli opcja jest dostępna),
- jeśli GPT doda napisy pod ikonami albo linie siatki – poproś „the same image without any text and grid lines”,
- kolejność ikon w siatce ma znaczenie: od lewej do prawej, rząd po rzędzie.

## Atlas 1: Operacje na plikach (16 ikon, siatka 4×4)

| # | nazwa | co przedstawia | w programie |
|---|---|---|---|
| 1 | `delete` | a bold red X cross | Usuń |
| 2 | `rename` | a white document with a small blue text cursor / pencil underline | Zmień nazwę |
| 3 | `properties` | a white document with a small gray gear or list lines and a blue 'i' badge | Właściwości |
| 4 | `new-folder` | a yellow folder with a green plus badge | Utwórz katalog |
| 5 | `new-file` | a white document with a green plus badge | Nowy plik |
| 6 | `edit` | a white document with a diagonal yellow pencil | Edytuj |
| 7 | `open` | a white document with a small blue arrow pointing out to the upper right | Otwórz (aplikacja skojarzona) |
| 8 | `copy` | two overlapping white documents | Kopiuj |
| 9 | `move` | a white document with a blue arrow pointing right | Przenieś |
| 10 | `copy-clipboard` | a white document over a brown clipboard, small arrow into the clipboard | Kopiuj do schowka |
| 11 | `paste` | a brown clipboard with a white document on it | Wklej ze schowka |
| 12 | `link` | a white document with a small curved blue shortcut arrow badge in the corner | Dowiązanie / skrót |
| 13 | `upload` | a white document with a bold green arrow pointing up | Wyślij |
| 14 | `download` | a white document with a bold blue arrow pointing down | Pobierz |
| 15 | `upload-delete` | a bold green arrow pointing up with a small red X badge | Wyślij i usuń |
| 16 | `download-delete` | a bold blue arrow pointing down with a small red X badge | Pobierz i usuń |

Prompt:

```
Create a single square image (1024x1024) containing exactly 16 icons arranged in a regular grid of 4 columns and 4 rows, read left to right, top to bottom. Each icon is centered in its own equal-sized cell with generous empty padding around it; icons must not touch or overlap each other or the image edge.

A cohesive set of original desktop application toolbar icons for a two-panel file transfer program. Style: clean semi-flat icons in the spirit of classic desktop office/file-manager toolbars, bright friendly colors, subtle vertical gradient allowed, a thin darker outline around every shape, simple bold silhouettes that stay readable when scaled down to 16x16 pixels, minimal detail, front view (no perspective), consistent line weight and lighting across all icons. Fixed palette: folders warm yellow, documents white with gray outline, servers and network blue, positive/upload/play green, delete/stop/error red, navigation arrows blue. Background: fully transparent (or plain pure white if transparency is impossible). No text, no captions, no numbers, no letters (unless the description explicitly asks for a letter), no grid lines, no frames, no drop shadows.

Icons, in order:
1. a bold red X cross
2. a white document with a small blue text cursor / pencil underline
3. a white document with a small gray gear or list lines and a blue 'i' badge
4. a yellow folder with a green plus badge
5. a white document with a green plus badge
6. a white document with a diagonal yellow pencil
7. a white document with a small blue arrow pointing out to the upper right
8. two overlapping white documents
9. a white document with a blue arrow pointing right
10. a white document over a brown clipboard, small arrow into the clipboard
11. a brown clipboard with a white document on it
12. a white document with a small curved blue shortcut arrow badge in the corner
13. a white document with a bold green arrow pointing up
14. a white document with a bold blue arrow pointing down
15. a bold green arrow pointing up with a small red X badge
16. a bold blue arrow pointing down with a small red X badge
```

## Atlas 2: Kolejka i transfer w tle (16 ikon, siatka 4×4)

| # | nazwa | co przedstawia | w programie |
|---|---|---|---|
| 1 | `upload-background` | a bold green arrow pointing up with a small clock badge | Wyślij w tle |
| 2 | `download-background` | a bold blue arrow pointing down with a small clock badge | Pobierz w tle |
| 3 | `queue` | a vertical list of three rows with small arrows on the left of each row | Kolejka |
| 4 | `play` | a green right-pointing triangle (play) | Wykonaj teraz / Wznów / Przetwarzaj |
| 5 | `pause` | two vertical orange bars (pause) | Wstrzymaj |
| 6 | `cancel` | a red circle with a white X | Anuluj element |
| 7 | `cancel-all` | a vertical list of rows with a red circle X badge | Anuluj wszystkie |
| 8 | `move-up` | a bold blue arrow pointing up | Przesuń w górę |
| 9 | `move-down` | a bold blue arrow pointing down | Przesuń w dół |
| 10 | `delete-completed` | a vertical list of rows with green check marks and a small red X badge | Usuń ukończone |
| 11 | `show-query` | a white speech bubble with a blue question mark | Pokaż pytanie |
| 12 | `show-error` | a red circle with a white exclamation mark | Pokaż błąd |
| 13 | `show-prompt` | a yellow key | Pokaż monit (hasło) |
| 14 | `once-empty` | an hourglass | Po opróżnieniu kolejki |
| 15 | `shutdown` | a red power button symbol | Wyłącz komputer |
| 16 | `sleep` | a blue crescent moon | Uśpij komputer |

Prompt:

```
Create a single square image (1024x1024) containing exactly 16 icons arranged in a regular grid of 4 columns and 4 rows, read left to right, top to bottom. Each icon is centered in its own equal-sized cell with generous empty padding around it; icons must not touch or overlap each other or the image edge.

A cohesive set of original desktop application toolbar icons for a two-panel file transfer program. Style: clean semi-flat icons in the spirit of classic desktop office/file-manager toolbars, bright friendly colors, subtle vertical gradient allowed, a thin darker outline around every shape, simple bold silhouettes that stay readable when scaled down to 16x16 pixels, minimal detail, front view (no perspective), consistent line weight and lighting across all icons. Fixed palette: folders warm yellow, documents white with gray outline, servers and network blue, positive/upload/play green, delete/stop/error red, navigation arrows blue. Background: fully transparent (or plain pure white if transparency is impossible). No text, no captions, no numbers, no letters (unless the description explicitly asks for a letter), no grid lines, no frames, no drop shadows.

Icons, in order:
1. a bold green arrow pointing up with a small clock badge
2. a bold blue arrow pointing down with a small clock badge
3. a vertical list of three rows with small arrows on the left of each row
4. a green right-pointing triangle (play)
5. two vertical orange bars (pause)
6. a red circle with a white X
7. a vertical list of rows with a red circle X badge
8. a bold blue arrow pointing up
9. a bold blue arrow pointing down
10. a vertical list of rows with green check marks and a small red X badge
11. a white speech bubble with a blue question mark
12. a red circle with a white exclamation mark
13. a yellow key
14. an hourglass
15. a red power button symbol
16. a blue crescent moon
```

## Atlas 3: Nawigacja po katalogach (16 ikon, siatka 4×4)

| # | nazwa | co przedstawia | w programie |
|---|---|---|---|
| 1 | `back` | a bold blue arrow pointing left | Wstecz |
| 2 | `forward` | a bold blue arrow pointing right | Dalej |
| 3 | `parent-dir` | a yellow folder with a green arrow curving up and to the left | Katalog nadrzędny |
| 4 | `root-dir` | a yellow folder with a small slash symbol badge, arrow up to the top | Katalog główny |
| 5 | `home-dir` | a small house with a red roof | Katalog domowy |
| 6 | `refresh` | two green circular arrows forming a circle | Odśwież |
| 7 | `open-dir` | an open yellow folder with a small red bookmark ribbon | Otwórz katalog/zakładkę |
| 8 | `add-bookmark` | a red bookmark ribbon with a green plus badge | Dodaj do zakładek |
| 9 | `change-dir` | a yellow folder with a small down-pointing triangle beside it | Zmień katalog |
| 10 | `change-drive` | a gray hard disk drive | Zmień dysk |
| 11 | `explore-dir` | an open yellow folder with a magnifying glass | Otwórz w menedżerze plików |
| 12 | `tree` | a small directory tree: three yellow folders connected by lines | Drzewo katalogów |
| 13 | `filter` | a blue funnel | Filtr |
| 14 | `find-files` | a magnifying glass over a white document | Znajdź pliki |
| 15 | `sync-browsing` | two yellow folders linked by a chain link | Synchronizuj przeglądanie |
| 16 | `terminal` | a dark console window with a white '>_' prompt | Otwórz terminal |

Prompt:

```
Create a single square image (1024x1024) containing exactly 16 icons arranged in a regular grid of 4 columns and 4 rows, read left to right, top to bottom. Each icon is centered in its own equal-sized cell with generous empty padding around it; icons must not touch or overlap each other or the image edge.

A cohesive set of original desktop application toolbar icons for a two-panel file transfer program. Style: clean semi-flat icons in the spirit of classic desktop office/file-manager toolbars, bright friendly colors, subtle vertical gradient allowed, a thin darker outline around every shape, simple bold silhouettes that stay readable when scaled down to 16x16 pixels, minimal detail, front view (no perspective), consistent line weight and lighting across all icons. Fixed palette: folders warm yellow, documents white with gray outline, servers and network blue, positive/upload/play green, delete/stop/error red, navigation arrows blue. Background: fully transparent (or plain pure white if transparency is impossible). No text, no captions, no numbers, no letters (unless the description explicitly asks for a letter), no grid lines, no frames, no drop shadows.

Icons, in order:
1. a bold blue arrow pointing left
2. a bold blue arrow pointing right
3. a yellow folder with a green arrow curving up and to the left
4. a yellow folder with a small slash symbol badge, arrow up to the top
5. a small house with a red roof
6. two green circular arrows forming a circle
7. an open yellow folder with a small red bookmark ribbon
8. a red bookmark ribbon with a green plus badge
9. a yellow folder with a small down-pointing triangle beside it
10. a gray hard disk drive
11. an open yellow folder with a magnifying glass
12. a small directory tree: three yellow folders connected by lines
13. a blue funnel
14. a magnifying glass over a white document
15. two yellow folders linked by a chain link
16. a dark console window with a white '>_' prompt
```

## Atlas 4: Zaznaczanie i widok (16 ikon, siatka 4×4)

| # | nazwa | co przedstawia | w programie |
|---|---|---|---|
| 1 | `select` | a bold green plus sign over a small dotted selection rectangle | Zaznacz pliki |
| 2 | `unselect` | a bold red minus sign over a small dotted selection rectangle | Odznacz pliki |
| 3 | `select-all` | three stacked rows all highlighted in blue | Zaznacz wszystko |
| 4 | `invert-selection` | three stacked rows alternately highlighted blue and white, with a small curved two-way arrow | Odwróć zaznaczenie |
| 5 | `clear-selection` | three stacked white rows with a small eraser | Wyczyść zaznaczenie |
| 6 | `restore-selection` | three stacked rows, two highlighted, with a small yellow curved undo arrow | Odnów zaznaczenie |
| 7 | `view-large` | four large squares in a 2x2 grid | Duże ikony |
| 8 | `view-small` | nine small squares in a 3x3 grid | Małe ikony |
| 9 | `view-list` | small squares each followed by a line, in two columns | Lista |
| 10 | `view-details` | rows of small squares followed by long lines, with a header row | Szczegóły |
| 11 | `compare-dirs` | two side-by-side panels with a not-equal sign between them | Porównaj katalogi |
| 12 | `synchronize` | two side-by-side panels with green circular arrows between them | Synchronizuj |
| 13 | `keep-up-to-date` | a clock face with a small green circular arrow badge | Utrzymuj aktualny katalog zdalny |
| 14 | `custom-command` | a dark console window with a small yellow lightning bolt badge | Polecenie własne (wpisz) |
| 15 | `preferences` | a gray gear wheel | Preferencje / Konfiguruj |
| 16 | `server-info` | a blue server tower with a white 'i' badge | Informacje o serwerze/protokole |

Prompt:

```
Create a single square image (1024x1024) containing exactly 16 icons arranged in a regular grid of 4 columns and 4 rows, read left to right, top to bottom. Each icon is centered in its own equal-sized cell with generous empty padding around it; icons must not touch or overlap each other or the image edge.

A cohesive set of original desktop application toolbar icons for a two-panel file transfer program. Style: clean semi-flat icons in the spirit of classic desktop office/file-manager toolbars, bright friendly colors, subtle vertical gradient allowed, a thin darker outline around every shape, simple bold silhouettes that stay readable when scaled down to 16x16 pixels, minimal detail, front view (no perspective), consistent line weight and lighting across all icons. Fixed palette: folders warm yellow, documents white with gray outline, servers and network blue, positive/upload/play green, delete/stop/error red, navigation arrows blue. Background: fully transparent (or plain pure white if transparency is impossible). No text, no captions, no numbers, no letters (unless the description explicitly asks for a letter), no grid lines, no frames, no drop shadows.

Icons, in order:
1. a bold green plus sign over a small dotted selection rectangle
2. a bold red minus sign over a small dotted selection rectangle
3. three stacked rows all highlighted in blue
4. three stacked rows alternately highlighted blue and white, with a small curved two-way arrow
5. three stacked white rows with a small eraser
6. three stacked rows, two highlighted, with a small yellow curved undo arrow
7. four large squares in a 2x2 grid
8. nine small squares in a 3x3 grid
9. small squares each followed by a line, in two columns
10. rows of small squares followed by long lines, with a header row
11. two side-by-side panels with a not-equal sign between them
12. two side-by-side panels with green circular arrows between them
13. a clock face with a small green circular arrow badge
14. a dark console window with a small yellow lightning bolt badge
15. a gray gear wheel
16. a blue server tower with a white 'i' badge
```

## Atlas 5: Sortowanie i kolumny (16 ikon, siatka 4×4)

| # | nazwa | co przedstawia | w programie |
|---|---|---|---|
| 1 | `sort-name` | the letters 'A' above 'Z' with a small down arrow | Sortuj wg nazwy / kolumna Nazwa |
| 2 | `sort-ext` | a dot followed by three small letters with a down arrow (file extension) | Sortuj wg rozszerzenia / kolumna |
| 3 | `sort-date` | a small calendar page with a down arrow | Sortuj wg daty / kolumna |
| 4 | `sort-type` | a white document and a small image icon with a down arrow | Sortuj wg typu / kolumna |
| 5 | `sort-size` | three bars of increasing height with a down arrow | Sortuj wg rozmiaru / kolumna |
| 6 | `sort-rights` | a small padlock with 'rwx'-like dots and a down arrow | Sortuj wg uprawnień / kolumna |
| 7 | `sort-owner` | a single person silhouette with a down arrow | Sortuj wg właściciela / kolumna |
| 8 | `sort-group` | two person silhouettes with a down arrow | Sortuj wg grupy / kolumna |
| 9 | `sort-toggle` | an up arrow and a down arrow side by side | Rosnąco/malejąco |
| 10 | `sort-ascending` | bars of increasing length stacked top to bottom with an up arrow | Sortuj rosnąco |
| 11 | `sort-descending` | bars of decreasing length stacked top to bottom with a down arrow | Sortuj malejąco |
| 12 | `link-target` | a curved blue shortcut arrow pointing to a small document | Kolumna Cel dowiązania |
| 13 | `local-tab` | a desktop computer monitor with a small green plus badge | Nowa karta lokalna |
| 14 | `remote-tab` | a blue server tower with a small green plus badge | Nowa karta zdalna |
| 15 | `close-tab` | a browser-like tab shape with a small red X | Zamknij kartę |
| 16 | `duplicate-tab` | two overlapping tab shapes | Duplikuj kartę |

Prompt:

```
Create a single square image (1024x1024) containing exactly 16 icons arranged in a regular grid of 4 columns and 4 rows, read left to right, top to bottom. Each icon is centered in its own equal-sized cell with generous empty padding around it; icons must not touch or overlap each other or the image edge.

A cohesive set of original desktop application toolbar icons for a two-panel file transfer program. Style: clean semi-flat icons in the spirit of classic desktop office/file-manager toolbars, bright friendly colors, subtle vertical gradient allowed, a thin darker outline around every shape, simple bold silhouettes that stay readable when scaled down to 16x16 pixels, minimal detail, front view (no perspective), consistent line weight and lighting across all icons. Fixed palette: folders warm yellow, documents white with gray outline, servers and network blue, positive/upload/play green, delete/stop/error red, navigation arrows blue. Background: fully transparent (or plain pure white if transparency is impossible). No text, no captions, no numbers, no letters (unless the description explicitly asks for a letter), no grid lines, no frames, no drop shadows.

Icons, in order:
1. the letters 'A' above 'Z' with a small down arrow
2. a dot followed by three small letters with a down arrow (file extension)
3. a small calendar page with a down arrow
4. a white document and a small image icon with a down arrow
5. three bars of increasing height with a down arrow
6. a small padlock with 'rwx'-like dots and a down arrow
7. a single person silhouette with a down arrow
8. two person silhouettes with a down arrow
9. an up arrow and a down arrow side by side
10. bars of increasing length stacked top to bottom with an up arrow
11. bars of decreasing length stacked top to bottom with a down arrow
12. a curved blue shortcut arrow pointing to a small document
13. a desktop computer monitor with a small green plus badge
14. a blue server tower with a small green plus badge
15. a browser-like tab shape with a small red X
16. two overlapping tab shapes
```

## Atlas 6: Sesje i program (16 ikon, siatka 4×4)

| # | nazwa | co przedstawia | w programie |
|---|---|---|---|
| 1 | `sites` | a blue globe in front of a small server tower | Strony (otwórz stronę) |
| 2 | `opened-tabs` | three stacked tab shapes with a small list | Otwarte karty |
| 3 | `save-site` | a blue floppy disk | Zapisz sesję jako stronę / Zapisz |
| 4 | `workspaces` | three overlapping window frames | Przestrzenie robocze |
| 5 | `save-workspace` | a blue floppy disk with three small overlapping windows | Zapisz przestrzeń roboczą |
| 6 | `disconnect` | a power plug and socket pulled apart, with a small red X | Rozłącz sesję |
| 7 | `connect` | a power plug and socket joined together, green | Zaloguj / połącz |
| 8 | `putty` | a dark console window with a small blue globe badge | Otwórz w kliencie SSH |
| 9 | `quit` | an open door with a green arrow going out | Zakończ |
| 10 | `about` | a blue circle with a white 'i' | O programie |
| 11 | `help` | a blue book with a white question mark | Spis treści pomocy |
| 12 | `homepage` | a blue globe | Strona domowa |
| 13 | `check-updates` | a blue globe with a small green circular arrow badge | Sprawdź aktualizacje |
| 14 | `tips` | a yellow light bulb | Pokaż porady |
| 15 | `computer` | a desktop computer monitor | Komputer lokalny (karta) |
| 16 | `server` | a blue server tower | Serwer (strona, karta sesji) |

Prompt:

```
Create a single square image (1024x1024) containing exactly 16 icons arranged in a regular grid of 4 columns and 4 rows, read left to right, top to bottom. Each icon is centered in its own equal-sized cell with generous empty padding around it; icons must not touch or overlap each other or the image edge.

A cohesive set of original desktop application toolbar icons for a two-panel file transfer program. Style: clean semi-flat icons in the spirit of classic desktop office/file-manager toolbars, bright friendly colors, subtle vertical gradient allowed, a thin darker outline around every shape, simple bold silhouettes that stay readable when scaled down to 16x16 pixels, minimal detail, front view (no perspective), consistent line weight and lighting across all icons. Fixed palette: folders warm yellow, documents white with gray outline, servers and network blue, positive/upload/play green, delete/stop/error red, navigation arrows blue. Background: fully transparent (or plain pure white if transparency is impossible). No text, no captions, no numbers, no letters (unless the description explicitly asks for a letter), no grid lines, no frames, no drop shadows.

Icons, in order:
1. a blue globe in front of a small server tower
2. three stacked tab shapes with a small list
3. a blue floppy disk
4. three overlapping window frames
5. a blue floppy disk with three small overlapping windows
6. a power plug and socket pulled apart, with a small red X
7. a power plug and socket joined together, green
8. a dark console window with a small blue globe badge
9. an open door with a green arrow going out
10. a blue circle with a white 'i'
11. a blue book with a white question mark
12. a blue globe
13. a blue globe with a small green circular arrow badge
14. a yellow light bulb
15. a desktop computer monitor
16. a blue server tower
```

## Atlas 7: Pozostałe (9 ikon, siatka 4×3)

| # | nazwa | co przedstawia | w programie |
|---|---|---|---|
| 1 | `folder` | a plain closed yellow folder | Katalog |
| 2 | `lock` | a yellow padlock, closed | Sesja szyfrowana (pasek stanu) |
| 3 | `ok` | a bold green check mark | Zgodne / OK |
| 4 | `favorite` | a yellow star | Zakładka |
| 5 | `new-site` | a blue server tower with a small green star badge | Nowa strona |
| 6 | `upload-new` | a white document with a green star badge and a green right arrow | Synchronizacja: nowy plik do wysłania |
| 7 | `upload-update` | a white document with a green right arrow and a small circular refresh badge | Synchronizacja: zaktualizuj zdalny |
| 8 | `download-new` | a white document with a blue star badge and a blue left arrow | Synchronizacja: nowy plik do pobrania |
| 9 | `download-update` | a white document with a blue left arrow and a small circular refresh badge | Synchronizacja: zaktualizuj lokalny |

Prompt:

```
Create a single square image (1024x1024) containing exactly 9 icons arranged in a regular grid of 4 columns and 3 rows, read left to right, top to bottom. Each icon is centered in its own equal-sized cell with generous empty padding around it; icons must not touch or overlap each other or the image edge. Leave the remaining 3 cell(s) at the end empty.

A cohesive set of original desktop application toolbar icons for a two-panel file transfer program. Style: clean semi-flat icons in the spirit of classic desktop office/file-manager toolbars, bright friendly colors, subtle vertical gradient allowed, a thin darker outline around every shape, simple bold silhouettes that stay readable when scaled down to 16x16 pixels, minimal detail, front view (no perspective), consistent line weight and lighting across all icons. Fixed palette: folders warm yellow, documents white with gray outline, servers and network blue, positive/upload/play green, delete/stop/error red, navigation arrows blue. Background: fully transparent (or plain pure white if transparency is impossible). No text, no captions, no numbers, no letters (unless the description explicitly asks for a letter), no grid lines, no frames, no drop shadows.

Icons, in order:
1. a plain closed yellow folder
2. a yellow padlock, closed
3. a bold green check mark
4. a yellow star
5. a blue server tower with a small green star badge
6. a white document with a green star badge and a green right arrow
7. a white document with a green right arrow and a small circular refresh badge
8. a white document with a blue star badge and a blue left arrow
9. a white document with a blue left arrow and a small circular refresh badge
```

## Atlas 8: Edytor wbudowany (9 ikon, siatka 4×3)

| # | nazwa | co przedstawia | w programie |
|---|---|---|---|
| 1 | `cut` | a pair of open scissors with red handles | Wytnij |
| 2 | `undo` | a bold yellow curved arrow turning back to the left | Cofnij |
| 3 | `redo` | a bold yellow curved arrow turning forward to the right | Ponów |
| 4 | `select-all-text` | a white document whose text lines are all highlighted in blue | Zaznacz wszystko (tekst) |
| 5 | `find-replace` | a magnifying glass with a small blue two-way arrow badge | Zamień |
| 6 | `find-next` | a magnifying glass with a small blue down arrow badge | Znajdź następny |
| 7 | `go-to-line` | a white document with a blue right arrow pointing at one highlighted line | Idź do wiersza |
| 8 | `save-as` | a blue floppy disk with a small yellow pencil | Zapisz jako |
| 9 | `help-browser` | a blue circle with a white question mark | Pomoc |

Prompt:

```
Create a single square image (1024x1024) containing exactly 9 icons arranged in a regular grid of 4 columns and 3 rows, read left to right, top to bottom. Each icon is centered in its own equal-sized cell with generous empty padding around it; icons must not touch or overlap each other or the image edge. Leave the remaining 3 cell(s) at the end empty.

A cohesive set of original desktop application toolbar icons for a two-panel file transfer program. Style: clean semi-flat icons in the spirit of classic desktop office/file-manager toolbars, bright friendly colors, subtle vertical gradient allowed, a thin darker outline around every shape, simple bold silhouettes that stay readable when scaled down to 16x16 pixels, minimal detail, front view (no perspective), consistent line weight and lighting across all icons. Fixed palette: folders warm yellow, documents white with gray outline, servers and network blue, positive/upload/play green, delete/stop/error red, navigation arrows blue. Background: fully transparent (or plain pure white if transparency is impossible). No text, no captions, no numbers, no letters (unless the description explicitly asks for a letter), no grid lines, no frames, no drop shadows.

Icons, in order:
1. a pair of open scissors with red handles
2. a bold yellow curved arrow turning back to the left
3. a bold yellow curved arrow turning forward to the right
4. a white document whose text lines are all highlighted in blue
5. a magnifying glass with a small blue two-way arrow badge
6. a magnifying glass with a small blue down arrow badge
7. a white document with a blue right arrow pointing at one highlighted line
8. a blue floppy disk with a small yellow pencil
9. a blue circle with a white question mark
```

## Atlas poprawek: blade ikony (11 ikon, siatka 4×3)

Ikony, które w 16 px wychodzą blade. Dołącz do rozmowy `atlas-1.png` (styl) i wklej prompt;
wynik zapisz jako `art/icons/atlas/fix-1.png` – skrypt zastąpi nim te ikony.

| # | nazwa | było | teraz |
|---|---|---|---|
| 1 | `rename` | a white document with a small blue text cursor / pencil underline | a white document with a THICK dark outline, and a LARGE bold blue text cursor 'I-beam' with a thick blue underline covering the lower half of the document |
| 2 | `open` | a white document with a small blue arrow pointing out to the upper right | a white document with a THICK dark outline and a LARGE bold blue arrow, as wide as half the icon, pointing out of the document toward the upper right corner |
| 3 | `copy` | two overlapping white documents | two overlapping documents with THICK dark outlines, the back one filled light blue, the front one white, clearly offset diagonally |
| 4 | `link` | a white document with a small curved blue shortcut arrow badge in the corner | a white document with a THICK dark outline and a LARGE solid blue curved shortcut arrow in a white rounded square badge covering the lower right third |
| 5 | `sort-ext` | a dot followed by three small letters with a down arrow (file extension) | a white document with a THICK dark outline and a LARGE solid orange tag/label shape on its lower half (meaning file extension), with a bold blue down arrow on the right; no text |
| 6 | `sort-size` | three bars of increasing height with a down arrow | three SOLID BLUE vertical bars of increasing height with thick dark outlines, and a bold blue down arrow on the right |
| 7 | `sort-ascending` | bars of increasing length stacked top to bottom with an up arrow | three SOLID BLUE horizontal bars of increasing length from top to bottom with thick dark outlines, and a bold blue up arrow on the right |
| 8 | `sort-descending` | bars of decreasing length stacked top to bottom with a down arrow | three SOLID BLUE horizontal bars of decreasing length from top to bottom with thick dark outlines, and a bold blue down arrow on the right |
| 9 | `close-tab` | a browser-like tab shape with a small red X | a SOLID BLUE rounded browser-tab shape with a thick dark outline and a LARGE red circle with a white X on its right side |
| 10 | `duplicate-tab` | two overlapping tab shapes | two overlapping SOLID BLUE rounded browser-tab shapes with thick dark outlines, the back one lighter blue, clearly offset |
| 11 | `disconnect` | a power plug and socket pulled apart, with a small red X | a LARGE solid dark-gray power plug and a separate socket pulled apart with a visible gap, thick outlines, and a LARGE red circle with a white X between them |

Prompt:

```
Create a single square image (1024x1024) containing exactly 11 icons arranged in a regular grid of 4 columns and 3 rows, read left to right, top to bottom. Each icon is centered in its own equal-sized cell with generous empty padding around it; icons must not touch or overlap each other or the image edge. Leave the remaining 1 cell(s) at the end empty.

A cohesive set of original desktop application toolbar icons for a two-panel file transfer program. Style: clean semi-flat icons in the spirit of classic desktop office/file-manager toolbars, bright friendly colors, subtle vertical gradient allowed, a thin darker outline around every shape, simple bold silhouettes that stay readable when scaled down to 16x16 pixels, minimal detail, front view (no perspective), consistent line weight and lighting across all icons. Fixed palette: folders warm yellow, documents white with gray outline, servers and network blue, positive/upload/play green, delete/stop/error red, navigation arrows blue. Background: fully transparent (or plain pure white if transparency is impossible). No text, no captions, no numbers, no letters (unless the description explicitly asks for a letter), no grid lines, no frames, no drop shadows.

These icons must stay clearly readable at 16x16 pixels: use THICK dark outlines (about twice as thick as usual), large solid saturated color areas, the key symbol filling most of the icon, and no thin light-gray lines or large empty white areas. Match the style of the attached icon atlas exactly.

Icons, in order:
1. a white document with a THICK dark outline, and a LARGE bold blue text cursor 'I-beam' with a thick blue underline covering the lower half of the document
2. a white document with a THICK dark outline and a LARGE bold blue arrow, as wide as half the icon, pointing out of the document toward the upper right corner
3. two overlapping documents with THICK dark outlines, the back one filled light blue, the front one white, clearly offset diagonally
4. a white document with a THICK dark outline and a LARGE solid blue curved shortcut arrow in a white rounded square badge covering the lower right third
5. a white document with a THICK dark outline and a LARGE solid orange tag/label shape on its lower half (meaning file extension), with a bold blue down arrow on the right; no text
6. three SOLID BLUE vertical bars of increasing height with thick dark outlines, and a bold blue down arrow on the right
7. three SOLID BLUE horizontal bars of increasing length from top to bottom with thick dark outlines, and a bold blue up arrow on the right
8. three SOLID BLUE horizontal bars of decreasing length from top to bottom with thick dark outlines, and a bold blue down arrow on the right
9. a SOLID BLUE rounded browser-tab shape with a thick dark outline and a LARGE red circle with a white X on its right side
10. two overlapping SOLID BLUE rounded browser-tab shapes with thick dark outlines, the back one lighter blue, clearly offset
11. a LARGE solid dark-gray power plug and a separate socket pulled apart with a visible gap, thick outlines, and a LARGE red circle with a white X between them
```

## Pojedyncza ikona (poprawki)

```
Create a single square image (1024x1024) with exactly one icon, centered, with generous empty padding: <OPIS Z TABELI>.

A cohesive set of original desktop application toolbar icons for a two-panel file transfer program. Style: clean semi-flat icons in the spirit of classic desktop office/file-manager toolbars, bright friendly colors, subtle vertical gradient allowed, a thin darker outline around every shape, simple bold silhouettes that stay readable when scaled down to 16x16 pixels, minimal detail, front view (no perspective), consistent line weight and lighting across all icons. Fixed palette: folders warm yellow, documents white with gray outline, servers and network blue, positive/upload/play green, delete/stop/error red, navigation arrows blue. Background: fully transparent (or plain pure white if transparency is impossible). No text, no captions, no numbers, no letters (unless the description explicitly asks for a letter), no grid lines, no frames, no drop shadows.
Match the style of the attached icon atlas exactly.
```

(Dołącz do rozmowy któryś z gotowych atlasów, żeby styl się zgadzał.)

## Logo programu

```
Design an original application logo icon for "TuxSCP", a desktop file transfer program (SFTP, SCP, FTP, WebDAV, S3) with two side-by-side file panels.

Concept: a friendly, original cartoon penguin character holding or standing beside two folders (or two small file panels) that exchange files, with a pair of opposite curved arrows between them — one green arrow pointing up/right (upload) and one blue arrow pointing down/left (download). Optionally a very subtle hint of a server or network behind them. The penguin should be the main recognizable element; the folders and arrows explain what the program does.

Important: the penguin must be my own original character design. Do NOT copy or closely imitate Larry Ewing's classic Linux "Tux" artwork (no identical pose, proportions, yellow feet/beak shapes traced from it), and do not imitate the WinSCP logo or any other existing product logo.

Style: modern, friendly, slightly glossy semi-flat desktop app icon, clean vector look, soft shading, consistent light source from top-left, limited palette (black/dark navy and white penguin, warm orange beak and feet, yellow folders, green and blue arrows). Strong simple silhouette with thick, clear shapes so it stays recognizable at 16×16 and 32×32 pixels, while looking rich and detailed at 256×256 and 512×512.

Composition: centered, fills about 90% of the canvas, no background shape (or an optional soft rounded-square backdrop as a separate variant), transparent background, square 1024×1024 PNG. No text, no letters, no watermark.

Generate 4 variants side by side in one image: (1) penguin peeking from behind two folders with arrows, (2) penguin holding a folder while arrows circle around it, (3) minimal version: penguin head + two arrows only (for very small sizes), (4) same as (1) on a soft rounded-square backdrop.
```

Wygeneruj 3–4 warianty, wybierz najlepszy i zapisz jako `art/icons/atlas/logo.png`.
