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

// TTBXDefaultColorSet (TBXToolPals.pas): paleta 8×5 menu kolorów poza kolorami sesji;
// nazwy po angielsku jak w WinSCP (TBX ich nie tłumaczy)
const PaletteColor Standard[5][8] = {
  {{"Black", 0x000000}, {"Brown", 0x003399}, {"Olive Green", 0x003333}, {"Dark Green", 0x003300},
   {"Dark Teal", 0x663300}, {"Dark blue", 0x800000}, {"Indigo", 0x993333}, {"Gray-80%", 0x333333}},
  {{"Dark Red", 0x000080}, {"Orange", 0x0066FF}, {"Dark Yellow", 0x008080}, {"Green", 0x008000},
   {"Teal", 0x808000}, {"Blue", 0xFF0000}, {"Blue-Gray", 0x996666}, {"Gray-50%", 0x808080}},
  {{"Red", 0x0000FF}, {"Light Orange", 0x0099FF}, {"Lime", 0x00CC99}, {"Sea Green", 0x669933},
   {"Aqua", 0xCCCC33}, {"Light Blue", 0xFF6633}, {"Violet", 0x800080}, {"Gray-40%", 0x969696}},
  {{"Pink", 0xFF00FF}, {"Gold", 0x00CCFF}, {"Yellow", 0x00FFFF}, {"Bright Green", 0x00FF00},
   {"Turquoise", 0xFFFF00}, {"Sky Blue", 0xFFCC00}, {"Plum", 0x663399}, {"Gray-25%", 0xC0C0C0}},
  {{"Rose", 0xCC99FF}, {"Tan", 0x99CCFF}, {"Light Yellow", 0x99FFFF}, {"Light Green", 0xCCFFCC},
   {"Light Turquoise", 0xFFFFCC}, {"Pale Blue", 0xFFCC99}, {"Lavender", 0xFF99CC}, {"White", 0xFFFFFF}},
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

QMenu * SessionColor::createMenu(QWidget * parent, int current, const std::function<void(int)> & onChange,
                                 bool sessionColors)
{
  auto * menu = new QMenu(parent);
  QAction * def = menu->addAction(tr("&Default"));
  def->setCheckable(true);
  def->setChecked(current == 0);
  if (sessionColors)
    def->setToolTip(tr("Reset session (panel) color to system default"));
  QObject::connect(def, &QAction::triggered, menu, [onChange] { onChange(0); });
  menu->addSeparator();
  // Paleta (TTBXColorPalette)
  auto * grid = new QWidget(menu);
  auto * layout = new QGridLayout(grid);
  layout->setContentsMargins(6, 2, 6, 2);
  layout->setSpacing(2);
  const int rows = sessionColors ? 2 : 5;
  for (int row = 0; row < rows; ++row)
    for (int col = 0; col < 8; ++col)
    {
      const PaletteColor & pc = sessionColors ? Palette[row][col] : Standard[row][col];
      auto * b = new QToolButton(grid);
      b->setAutoRaise(true);
      b->setCheckable(true);
      b->setChecked(current == pc.Color && (sessionColors || current != 0));
      b->setIcon(pc.Color ? icon(pc.Color, 14) : icon(0x010101, 14));
      b->setIconSize(QSize(14, 14));
      b->setToolTip(sessionColors ? QCoreApplication::translate("SessionColor", pc.Name) : QString::fromLatin1(pc.Name));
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
  if (sessionColors)
    more->setToolTip(tr("Choose any session (panel) color"));
  QObject::connect(more, &QAction::triggered, menu, [parent, current, onChange, sessionColors] {
    const QColor c = QColorDialog::getColor(current ? toQColor(current) : QColor(sessionColors ? Qt::white : Qt::black), parent);
    if (c.isValid())
      onChange(fromQColor(c));
  });
  return menu;
}
