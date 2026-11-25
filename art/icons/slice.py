#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Wycina ikony z atlasów (art/icons/atlas/atlas-N.png) według icons.json i tworzy motyw ikon „LinuxSCP”
w mainwindow/res/icons/LinuxSCP (16, 24, 32, 48 px), mapę ImageIndex → nazwa oraz arkusz kontrolny.

Atlas: siatka 4 kolumn, wiersze według liczby ikon; w każdej komórce brany jest obrys wszystkich
większych plam (drobny szum tła pomijany). Plik art/icons/atlas/<nazwa>.png zastępuje komórkę atlasu.
Uruchom: python3 -I art/icons/slice.py
"""
import json
import os
import shutil
from collections import deque

from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
ATLAS = os.path.join(HERE, "atlas")
THEME = os.path.join(ROOT, "mainwindow", "res", "icons", "LinuxSCP")
SIZES = [16, 24, 32, 48]
COLS = 4

# Nazwy freedesktop używane wprost w kodzie (QIcon::fromTheme) → ikona z zestawu
ALIASES = {
  "folder": "folder", "utilities-terminal": "terminal", "tab-new": "local-tab", "system-search": "find-files",
  "preferences-system": "preferences", "network-server": "server", "media-playlist-repeat": "synchronize",
  "go-up": "parent-dir", "go-next": "upload-new", "go-last": "upload-update", "go-previous": "download-new",
  "go-first": "download-update", "emblem-favorite": "favorite", "emblem-default": "ok", "edit-delete": "delete",
  "edit-copy": "copy", "dialog-password": "lock", "computer": "computer", "bookmark-new": "favorite",
  "appointment-soon": "keep-up-to-date", "accessories-text-editor": "edit", "document-save": "save-site",
  "network-connect": "connect", "list-add": "new-site",
  "document-send": "upload", "emblem-downloads": "download", "dialog-error": "show-error",
  "dialog-information": "about", "drive-harddisk": "change-drive", "folder-open": "open-dir",
  "folder-remote": "sites", "view-refresh": "refresh", "edit-paste": "paste", "edit-find": "find-files",
  # Atlas 8 (edytor) – działają, gdy atlas-8.png istnieje
  "edit-cut": "cut", "edit-undo": "undo", "edit-redo": "redo", "edit-select-all": "select-all-text",
  "edit-find-replace": "find-replace", "go-down": "find-next", "go-jump": "go-to-line",
  "document-save-as": "save-as", "help-browser": "help-browser",
}


def clean_alpha(im):
  """GPT daje krycie 250–254 i słaby szum: <40 → 0, >=240 → 255."""
  a = im.getchannel("A").point(lambda v: 0 if v < 40 else (255 if v >= 240 else v))
  im.putalpha(a)
  return im


def blobs_bbox(cell):
  """Obrys plam większych niż szum (składowe spójne na masce zmniejszonej 4×)."""
  step = 4
  w, h = cell.size
  gw, gh = (w + step - 1) // step, (h + step - 1) // step
  mask = cell.getchannel("A").point(lambda v: 255 if v > 100 else 0).resize((gw, gh), Image.Resampling.BOX)
  px = mask.load()
  seen = [[False] * gw for _ in range(gh)]
  boxes = []
  for y in range(gh):
    for x in range(gw):
      if seen[y][x] or px[x, y] < 40:
        continue
      q = deque([(x, y)])
      seen[y][x] = True
      x0 = x1 = x
      y0 = y1 = y
      n = 0
      while q:
        cx, cy = q.popleft()
        n += 1
        x0, x1, y0, y1 = min(x0, cx), max(x1, cx), min(y0, cy), max(y1, cy)
        for nx, ny in ((cx + 1, cy), (cx - 1, cy), (cx, cy + 1), (cx, cy - 1)):
          if 0 <= nx < gw and 0 <= ny < gh and not seen[ny][nx] and px[nx, ny] >= 40:
            seen[ny][nx] = True
            q.append((nx, ny))
      boxes.append((n, x0, y0, x1, y1))
  if not boxes:
    return None
  biggest = max(b[0] for b in boxes)
  keep = [b for b in boxes if b[0] >= max(6, biggest * 0.01)]
  x0 = min(b[1] for b in keep) * step
  y0 = min(b[2] for b in keep) * step
  x1 = min(w, (max(b[3] for b in keep) + 1) * step)
  y1 = min(h, (max(b[4] for b in keep) + 1) * step)
  # Poza obrysem zachowanych plam – przezroczystość (usuwa okruchy)
  out = Image.new("RGBA", cell.size, (0, 0, 0, 0))
  out.paste(cell.crop((x0, y0, x1, y1)), (x0, y0))
  return out, (x0, y0, x1, y1)


def square(icon, box, margin=0.04):
  """Ikona wyśrodkowana na kwadracie (zachowane proporcje, mały margines)."""
  x0, y0, x1, y1 = box
  crop = icon.crop(box)
  side = int(max(x1 - x0, y1 - y0) * (1 + 2 * margin))
  canvas = Image.new("RGBA", (side, side), (0, 0, 0, 0))
  canvas.paste(crop, ((side - crop.width) // 2, (side - crop.height) // 2))
  return canvas


def scaled(src, size):
  im = src.convert("RGBa").resize((size, size), Image.Resampling.LANCZOS).convert("RGBA")
  if size <= 24:   # małe rozmiary: lekkie wyostrzenie, żeby kontury nie były rozmyte
    rgb = im.convert("RGB").filter(ImageFilter.UnsharpMask(radius=0.6, percent=80, threshold=2))
    rgb.putalpha(im.getchannel("A"))
    im = rgb
  return im


def main():
  data = json.load(open(os.path.join(HERE, "icons.json"), encoding="utf-8"))
  manifest, fixes = data["icons"], data.get("fixes", [])
  per_atlas = {}
  for m in manifest:
    per_atlas.setdefault(m["atlas"], []).append(m)
  if os.path.isdir(THEME):
    shutil.rmtree(THEME)
  icons = {}
  for n, items in sorted(per_atlas.items()):
    path = os.path.join(ATLAS, f"atlas-{n}.png")
    atlas = clean_alpha(Image.open(path).convert("RGBA")) if os.path.exists(path) else None
    rows = (len(items) + COLS - 1) // COLS
    for m in items:
      override = os.path.join(ATLAS, m["name"] + ".png")
      if os.path.exists(override):
        cell = clean_alpha(Image.open(override).convert("RGBA"))
      elif atlas is not None:
        i = m["cell"] - 1
        cw, ch = atlas.width / COLS, atlas.height / rows
        cx, cy = i % COLS, i // COLS
        cell = atlas.crop((int(cx * cw), int(cy * ch), int((cx + 1) * cw), int((cy + 1) * ch)))
      else:
        print("brak:", m["name"])
        continue
      found = blobs_bbox(cell)
      if not found:
        print("pusta komórka:", m["name"])
        continue
      icons[m["name"]] = square(*found)

  # Atlas poprawek (fix-1.png): komórki w kolejności listy "fixes" zastępują ikony z atlasów
  fix_path = os.path.join(ATLAS, "fix-1.png")
  if os.path.exists(fix_path) and fixes:
    fix = clean_alpha(Image.open(fix_path).convert("RGBA"))
    rows = (len(fixes) + COLS - 1) // COLS
    cw, ch = fix.width / COLS, fix.height / rows
    for i, name in enumerate(fixes):
      if os.path.exists(os.path.join(ATLAS, name + ".png")):
        continue   # pojedynczy plik ma pierwszeństwo
      cx, cy = i % COLS, i // COLS
      found = blobs_bbox(fix.crop((int(cx * cw), int(cy * ch), int((cx + 1) * cw), int((cy + 1) * ch))))
      if found:
        icons[name] = square(*found)

  for size in SIZES:
    d = os.path.join(THEME, f"{size}x{size}", "actions")
    os.makedirs(d)
    for name, src in icons.items():
      scaled(src, size).save(os.path.join(d, name + ".png"), optimize=True)
    for alias, name in ALIASES.items():
      if name in icons and alias != name:
        shutil.copy(os.path.join(d, name + ".png"), os.path.join(d, alias + ".png"))
  dirs = [f"{s}x{s}/actions" for s in SIZES]
  with open(os.path.join(THEME, "index.theme"), "w") as f:
    f.write("[Icon Theme]\nName=LinuxSCP\nComment=Ikony LinuxSCP (wygenerowane, GPL-3.0-or-later)\n"
            "Inherits=AdwaitaLegacy,hicolor\nDirectories=" + ",".join(dirs) + "\n\n")
    for s, dname in zip(SIZES, dirs):
      f.write(f"[{dname}]\nSize={s}\nContext=Actions\nType=Fixed\n\n")
  # ImageIndex (GlyphsModule.ExplorerImages) → nazwa ikony
  index = {str(i): m["name"] for m in manifest for i in m["imageIndex"] if m["name"] in icons}
  with open(os.path.join(THEME, "imageindex.json"), "w") as f:
    json.dump(index, f, indent=0, sort_keys=True)

  # Arkusz kontrolny: każda ikona w 16, 24 i 48 px na jasnym i ciemnym tle, z nazwą
  names = [m["name"] for m in manifest if m["name"] in icons]
  cols, cw, rh = 5, 230, 56
  sheet = Image.new("RGB", (cols * cw, ((len(names) + cols - 1) // cols) * rh), "white")
  draw = ImageDraw.Draw(sheet)
  for k, name in enumerate(names):
    x, y = (k % cols) * cw, (k // cols) * rh
    draw.rectangle((x + 92, y, x + 182, y + rh - 4), fill=(45, 45, 45))
    for bx, s in ((4, 16), (24, 24), (52, 48)):
      ic = scaled(icons[name], s)
      sheet.paste(ic, (x + bx, y + 4), ic)
    for bx, s in ((96, 16), (116, 24), (144, 32)):
      ic = scaled(icons[name], s)
      sheet.paste(ic, (x + bx, y + 4), ic)
    draw.text((x + 4, y + rh - 14), name, fill="black")
  sheet.save(os.path.join(HERE, "contact-sheet.png"))
  print(f"{len(icons)} ikon, {len(index)} ImageIndex, aliasy {len(ALIASES)} → {THEME}")


if __name__ == "__main__":
  main()
