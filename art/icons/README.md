# Ikony TuxSCP

Ikony programu i logo wygenerowane generatorem obrazów (ChatGPT) z promptów w `PROMPTS.md`;
udostępniane na tej samej licencji co projekt (GPL-3.0-or-later). Nie pochodzą z WinSCP.

- `atlas/atlas-N.png` – atlasy 4×4 (kolejność komórek jak w `icons.json`), `atlas/logo.png` – logo,
  `atlas/<nazwa>.png` – poprawiona pojedyncza ikona (zastępuje komórkę atlasu).
- `python3 -I art/icons/gen_prompts.py` – lista ikon → `PROMPTS.md` i `icons.json`.
- `python3 -I art/icons/slice.py` – wycięcie → motyw `mainwindow/res/icons/TuxSCP` (16–48 px, aliasy nazw
  freedesktop używanych w kodzie, mapa `imageindex.json` dla ImageIndex z WinSCP) i `contact-sheet.png`.
- `python3 -I art/icons/make_logo.py` – ikony programu 16–512 px (`mainwindow/packaging/tuxscp-N.png`)
  z `atlas/logo.png` (warianty logo obok siebie): 16–24 px z uproszczonego wariantu (głowa pingwina
  i strzałki), większe z pełnego (pingwin za folderami) – z `atlas/logo-full.png` (ten wariant
  w 1024×1024), jeśli jest. Prompt: „Logo programu” w `PROMPTS.md`.
