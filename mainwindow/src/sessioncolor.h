// SPDX-License-Identifier: GPL-3.0-or-later
// Kolor strony (TSessionData::Color, TColor = 0x00BBGGRR, 0 = domyślny): menu z paletą
// (CreateSessionColorMenu z UserInterface.cpp) i ikona koloru na kartę sesji / przycisk.
#pragma once

#include <QColor>
#include <QIcon>
#include <functional>

class QMenu;
class QWidget;

namespace SessionColor
{
  QColor toQColor(int tcolor);          // nieprawidłowy dla 0
  int fromQColor(const QColor & c);
  QIcon icon(int tcolor, int size = 16);
  // Menu: "Domyślny", paleta kolorów sesji 8×2 (sessionColors) albo standardowa 8×5
  // (CreateColorPopupMenu: kolor tekstu edytora, kolory plików), "Więcej kolorów..."
  QMenu * createMenu(QWidget * parent, int current, const std::function<void(int)> & onChange,
                     bool sessionColors = true);
}
