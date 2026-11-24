// SPDX-License-Identifier: GPL-3.0-or-later
#include "sessioncolor.h"

#include <QColorDialog>
#include <QCoreApplication>
#include <QGridLayout>
#include <QMenu>
#include <QPainter>
#include <QToolButton>
#include <QWidgetAction>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("SessionColor", s); }

// UserInterface.cpp: SessionColorSetGetColorInfo (nazwy i wartości TColor)
struct PaletteColor { const char * Name; int Color; };
const PaletteColor Palette[2][8] = {
  {{QT_TRANSLATE_NOOP("SessionColor", "Rose"), 0xCC99FF}, {QT_TRANSLATE_NOOP("SessionColor", "Tan"), 0x99CCFF},
   {QT_TRANSLATE_NOOP("SessionColor", "Light Yellow"), 0x99FFFF}, {QT_TRANSLATE_NOOP("SessionColor", "Light Green"), 0xCCFFCC},
   {QT_TRANSLATE_NOOP("SessionColor", "Light Turquoise"), 0xFFFFCC}, {QT_TRANSLATE_NOOP("SessionColor", "Pale Blue"), 0xFFCC99},
   {QT_TRANSLATE_NOOP("SessionColor", "Lavender"), 0xFF99CC}, {QT_TRANSLATE_NOOP("SessionColor", "Light Orange"), 0xB5D5FB}},
  {{QT_TRANSLATE_NOOP("SessionColor", "Darker White"), 0xD8D8D8}, {QT_TRANSLATE_NOOP("SessionColor", "Darker Tan"), 0x97BDC4},
   {QT_TRANSLATE_NOOP("SessionColor", "Lighter Blue"), 0xE2B38D}, {QT_TRANSLATE_NOOP("SessionColor", "Light Blue"), 0xE4CCB8},
   {QT_TRANSLATE_NOOP("SessionColor", "Lighter Red"), 0xB7B9E5}, {QT_TRANSLATE_NOOP("SessionColor", "Light Olive Green"), 0xBCE3D7},
   {QT_TRANSLATE_NOOP("SessionColor", "Light Purple"), 0xD9C1CC}, {QT_TRANSLATE_NOOP("SessionColor", "Light Aqua"), 0xE8DDB7}},
};

} // namespace

QColor SessionColor::toQColor(int c)
{
  if (c == 0)
    return QColor();
  return QColor(c & 0xFF, (c >> 8) & 0xFF, (c >> 16) & 0xFF);
}

int SessionColor::fromQColor(const QColor & c)
{
  if (!c.isValid())
    return 0;
  const int v = c.red() | (c.green() << 8) | (c.blue() << 16);
  return v == 0 ? 0x010101 : v;   // czarny różny od "domyślnego"
}

QIcon SessionColor::icon(int tcolor, int size)
{
  QPixmap pm(size, size);
  pm.fill(Qt::transparent);
  if (tcolor != 0)
  {
    QPainter p(&pm);
    p.setPen(QColor(0x80, 0x80, 0x80));
    p.setBrush(toQColor(tcolor));
    p.drawRect(1, 1, size - 3, size - 3);
  }
  return QIcon(pm);
}

QMenu * SessionColor::createMenu(QWidget * parent, int current, const std::function<void(int)> & onChange)
{
  auto * menu = new QMenu(parent);
  QAction * def = menu->addAction(tr("&Default"));
  def->setCheckable(true);
  def->setChecked(current == 0);
  def->setToolTip(tr("Reset session (panel) color to system default"));
  QObject::connect(def, &QAction::triggered, menu, [onChange] { onChange(0); });
  menu->addSeparator();
  // Paleta 8×2 (TTBXColorPalette)
  auto * grid = new QWidget(menu);
  auto * layout = new QGridLayout(grid);
  layout->setContentsMargins(6, 2, 6, 2);
  layout->setSpacing(2);
  for (int row = 0; row < 2; ++row)
    for (int col = 0; col < 8; ++col)
    {
      const PaletteColor & pc = Palette[row][col];
      auto * b = new QToolButton(grid);
      b->setAutoRaise(true);
      b->setCheckable(true);
      b->setChecked(current == pc.Color);
      b->setIcon(icon(pc.Color, 14));
      b->setIconSize(QSize(14, 14));
      b->setToolTip(QCoreApplication::translate("SessionColor", pc.Name));
      QObject::connect(b, &QToolButton::clicked, menu, [menu, onChange, c = pc.Color] {
        menu->close();
        onChange(c);
      });
      layout->addWidget(b, row, col);
    }
  auto * wa = new QWidgetAction(menu);
  wa->setDefaultWidget(grid);
  menu->addAction(wa);
  menu->addSeparator();
  QAction * more = menu->addAction(tr("&More Colors..."));
  more->setToolTip(tr("Choose any session (panel) color"));
  QObject::connect(more, &QAction::triggered, menu, [parent, current, onChange] {
    const QColor c = QColorDialog::getColor(current ? toQColor(current) : QColor(Qt::white), parent);
    if (c.isValid())
      onChange(fromQColor(c));
  });
  return menu;
}
