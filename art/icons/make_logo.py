#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Ikony programu TuxSCP z atlas/logo.png (warianty logo obok siebie na przezroczystym tle).

Małe rozmiary (16–24 px) z uproszczonego wariantu (głowa pingwina i strzałki), większe z pełnego
(pingwin za folderami) – z atlas/logo-full.png (pełny wariant w 1024×1024), a bez niego z atlas/logo.png;
wynik: mainwindow/packaging/tuxscp-N.png.
Użycie: python3 -I art/icons/make_logo.py
"""
import os

from PIL import Image, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "atlas", "logo.png")
FULL_SRC = os.path.join(HERE, "atlas", "logo-full.png")   # pełny wariant w wysokiej rozdzielczości
OUT = os.path.join(HERE, "..", "..", "mainwindow", "packaging")
FULL, SMALL = 1, 3          # numery wariantów od lewej (1 = pełne logo, 3 = uproszczone)
SMALL_SIZES = (16, 22, 24)
SIZES = (16, 22, 24, 32, 48, 64, 128, 256, 512)


def variants(im):
  """Warianty = grupy kolumn z treścią rozdzielone pustymi pasami."""
  alpha = im.getchannel("A")
  w, h = im.size
  px = alpha.load()
  cols = [any(px[x, y] > 20 for y in range(0, h, 2)) for x in range(w)]
  runs, start = [], None
  for x, filled in enumerate(cols + [False]):
    if filled and start is None:
      start = x
    elif not filled and start is not None:
      if x - start > 20:
        runs.append((start, x))
      start = None
  out = []
  for x0, x1 in runs:
    part = im.crop((x0, 0, x1, h))
    part = part.crop(part.getchannel("A").point(lambda v: 255 if v > 20 else 0).getbbox())
    side = int(max(part.size) * 1.04)   # mały margines
    sq = Image.new("RGBA", (side, side), (0, 0, 0, 0))
    sq.paste(part, ((side - part.width) // 2, (side - part.height) // 2))
    out.append(sq)
  return out


def scaled(src, size):
  im = src.convert("RGBa").resize((size, size), Image.Resampling.LANCZOS).convert("RGBA")
  if size <= 24:   # małe rozmiary: lekkie wyostrzenie konturów
    rgb = im.convert("RGB").filter(ImageFilter.UnsharpMask(radius=0.6, percent=80, threshold=2))
    rgb.putalpha(im.getchannel("A"))
    im = rgb
  return im


def main():
  im = Image.open(SRC).convert("RGBA")
  # GPT daje krycie 250–254 i słaby szum: <40 → 0, >=240 → 255
  im.putalpha(im.getchannel("A").point(lambda v: 0 if v < 40 else (255 if v >= 240 else v)))
  found = variants(im)
  if len(found) < max(FULL, SMALL):
    raise SystemExit(f"W {SRC} jest {len(found)} wariantów logo, potrzeba co najmniej {max(FULL, SMALL)}")
  full = found[FULL - 1]
  if os.path.exists(FULL_SRC):
    big = Image.open(FULL_SRC).convert("RGBA")
    big.putalpha(big.getchannel("A").point(lambda v: 0 if v < 40 else (255 if v >= 240 else v)))
    full = variants(big)[0]
    print(f"pełne logo z {os.path.basename(FULL_SRC)} ({full.width}×{full.height})")
  for size in SIZES:
    src = found[SMALL - 1] if size in SMALL_SIZES else full
    scaled(src, size).save(os.path.join(OUT, f"tuxscp-{size}.png"), optimize=True)
    print(f"tuxscp-{size}.png")


if __name__ == "__main__":
  main()
