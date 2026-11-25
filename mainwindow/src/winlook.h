// SPDX-License-Identifier: GPL-3.0-or-later
// Wspólny wygląd "jak Windows 10" (WinSCP: Segoe UI 9pt, kolory systemowe Win10) z motywem
// jasnym i ciemnym (Preferencje > Środowisko > Interfejs > Motyw, klucz DarkTheme jak w WinSCP 6:
// TAutoSwitch asOn = ciemny, asOff = jasny, asAuto = według systemu).
// Kolory ciemnego motywu jak w WinSCP: GetWindowColor 0x202020, GetBtnFaceColor 43,43,43,
// TBX DarkOfficeXP (pasek menu czarny, paski narzędzi 32,32,32, menu 43,43,43, tekst biały).
#pragma once

#include <QApplication>
#include <QColor>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QHash>
#include <QIcon>
#include <QPainter>
#include <QPalette>
#include <QProxyStyle>
#include <QStyleOption>
#include <QStyleFactory>
#include <QStyleHints>
#include <QWidget>

namespace WinLook {

enum Mode { DarkOn = 0, DarkOff = 1, DarkAuto = 2 };   // TAutoSwitch

struct Colors
{
  bool Dark = false;
  QColor Window, Base, AlternateBase, Text, Button, GrayText, Link, Highlight;
  QColor ActiveCaption, InactiveCaption, CaptionText;           // TPathLabel
  QColor Selection, SelectionText, SelectionInactive;           // lista plików
  QColor HeaderBg, HeaderLine, HeaderHover;                     // nagłówki list
  QColor Menubar, Toolbar, Separator, Hot, HotBorder, Pressed;  // paski (TBX OfficeXP)
  QColor Menu, MenuBorder, MenuHot, MenuHotText, MenuSeparator;
  QColor TabBg, TabSelected, TabBorder, StatusLine;
  QColor VclButton, VclButtonBorder, VclButtonHover;
};

inline Colors lightColors()
{
  Colors c;
  c.Window = QColor(0xf0, 0xf0, 0xf0); c.Base = Qt::white; c.AlternateBase = QColor(0xf7, 0xf7, 0xf7);
  c.Text = Qt::black; c.Button = QColor(0xe1, 0xe1, 0xe1); c.GrayText = QColor(0x6d, 0x6d, 0x6d);
  c.Link = QColor(0x00, 0x66, 0xcc); c.Highlight = QColor(0x00, 0x78, 0xd7);
  c.ActiveCaption = QColor(0x99, 0xb4, 0xd1); c.InactiveCaption = QColor(0xbf, 0xcd, 0xdb); c.CaptionText = Qt::black;
  c.Selection = QColor(0xcc, 0xe8, 0xff); c.SelectionText = Qt::black; c.SelectionInactive = QColor(0xd9, 0xd9, 0xd9);
  c.HeaderBg = Qt::white; c.HeaderLine = QColor(0xe5, 0xe5, 0xe5); c.HeaderHover = QColor(0xd9, 0xeb, 0xf9);
  c.Menubar = c.Window; c.Toolbar = c.Window; c.Separator = QColor(0xc8, 0xc8, 0xc8);
  c.Hot = QColor(0xe5, 0xf3, 0xff); c.HotBorder = QColor(0xcc, 0xe8, 0xff); c.Pressed = QColor(0xcc, 0xe8, 0xff);
  c.Menu = QColor(0xf2, 0xf2, 0xf2); c.MenuBorder = QColor(0xcc, 0xcc, 0xcc); c.MenuHot = QColor(0x91, 0xc9, 0xf7);
  c.MenuHotText = Qt::black; c.MenuSeparator = QColor(0xd7, 0xd7, 0xd7);
  c.TabBg = c.Window; c.TabSelected = Qt::white; c.TabBorder = QColor(0xd9, 0xd9, 0xd9); c.StatusLine = QColor(0xd7, 0xd7, 0xd7);
  c.VclButton = QColor(0xe1, 0xe1, 0xe1); c.VclButtonBorder = QColor(0xad, 0xad, 0xad); c.VclButtonHover = QColor(0xe5, 0xf1, 0xfb);
  return c;
}

inline Colors darkColors()
{
  Colors c;
  c.Dark = true;
  c.Window = QColor(43, 43, 43); c.Base = QColor(0x20, 0x20, 0x20); c.AlternateBase = QColor(0x28, 0x28, 0x28);
  c.Text = Qt::white; c.Button = QColor(0x33, 0x33, 0x33); c.GrayText = QColor(0x8c, 0x8c, 0x8c);
  c.Link = QColor(0x4e, 0xa1, 0xff); c.Highlight = QColor(0x00, 0x78, 0xd7);
  c.ActiveCaption = QColor(0x2e, 0x52, 0x6e); c.InactiveCaption = QColor(0x3a, 0x3a, 0x3a); c.CaptionText = Qt::white;
  c.Selection = QColor(0x35, 0x57, 0x7a); c.SelectionText = Qt::white; c.SelectionInactive = QColor(0x3d, 0x3d, 0x3d);
  c.HeaderBg = QColor(0x20, 0x20, 0x20); c.HeaderLine = QColor(0x3a, 0x3a, 0x3a); c.HeaderHover = QColor(0x2e, 0x52, 0x6e);
  // HotBtnFace = Blend(clHighlight, clWindow (65,65,65 w ciemnym), 30)
  c.Menubar = Qt::black; c.Toolbar = QColor(32, 32, 32); c.Separator = QColor(0x4a, 0x4a, 0x4a);
  c.Hot = QColor(0x2e, 0x52, 0x6e); c.HotBorder = c.Highlight; c.Pressed = QColor(0x20, 0x5c, 0x95);
  c.Menu = QColor(43, 43, 43); c.MenuBorder = QColor(0x5a, 0x5a, 0x5a); c.MenuHot = QColor(0x2e, 0x52, 0x6e);
  c.MenuHotText = Qt::white; c.MenuSeparator = QColor(0x4a, 0x4a, 0x4a);
  c.TabBg = QColor(32, 32, 32); c.TabSelected = QColor(43, 43, 43); c.TabBorder = QColor(0x44, 0x44, 0x44);
  c.StatusLine = QColor(0x44, 0x44, 0x44);
  c.VclButton = QColor(0x33, 0x33, 0x33); c.VclButtonBorder = QColor(0x5a, 0x5a, 0x5a); c.VclButtonHover = QColor(0x2e, 0x52, 0x6e);
  return c;
}

inline Colors & current()
{
  static Colors c = lightColors();
  return c;
}
inline const Colors & colors() { return current(); }
inline bool isDark() { return current().Dark; }

inline int & mode()
{
  static int m = DarkAuto;
  return m;
}

// Fusion obrysowuje pola wyboru kolorem tła okna przyciemnionym – w ciemnym motywie ramka
// zlewa się z tłem; tu dorysowana wyraźna ramka (jak pola wyboru w ciemnym motywie WinSCP)
class Style : public QProxyStyle
{
public:
  Style() : QProxyStyle(QStyleFactory::create("Fusion")) {}
  void drawPrimitive(PrimitiveElement pe, const QStyleOption * opt, QPainter * p, const QWidget * w) const override
  {
    QProxyStyle::drawPrimitive(pe, opt, p, w);
    if (!colors().Dark ||
        (pe != PE_IndicatorCheckBox && pe != PE_IndicatorRadioButton && pe != PE_IndicatorItemViewItemCheck))
      return;
    p->save();
    p->setRenderHint(QPainter::Antialiasing, pe == PE_IndicatorRadioButton);
    p->setBrush(Qt::NoBrush);
    p->setPen(QColor((opt->state & State_Enabled) ? 0x9a9a9a : 0x555555));
    const QRect r = opt->rect.adjusted(0, 0, -1, -1);
    if (pe == PE_IndicatorRadioButton)
      p->drawEllipse(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5));
    else
      p->drawRect(r);
    p->restore();
  }
};

// Motyw systemu: portal XDG (org.freedesktop.appearance color-scheme, GNOME/KDE/…), a bez
// portalu – Qt::ColorScheme z wtyczki motywu platformy. Portal ma pierwszeństwo, bo starsze Qt
// (np. 6.8 w AppImage) nie odczytują go na GNOME. Definicja: main.cpp (SystemTheme)
int systemPortalColorScheme();
inline bool systemDark()
{
  const int portal = systemPortalColorScheme();
  if (portal != 0)
    return portal == 1;
  return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
}
void watchSystemColorScheme(void (*onChange)());

inline QString styleSheet(const Colors & c)
{
  QString s = QStringLiteral(R"(
    QToolBar { background: {toolbar}; border: none; spacing: 0px; padding: 0px; }
    QToolBar::separator { background: {separator}; width: 1px; margin: 3px 2px; }
    QToolButton { border: 1px solid transparent; border-radius: 0; padding: 1px; color: {text}; }
    QToolButton:hover { background: {hot}; border-color: {hotBorder}; }
    QToolButton:pressed, QToolButton:checked { background: {pressed}; border-color: {hotBorder}; }
    QToolButton[popupMode="1"] { padding-right: 11px; }
    QToolButton::menu-button { border: 1px solid transparent; width: 9px; }
    QToolButton::menu-button:hover { border-left-color: {hotBorder}; }
    QMenuBar { background: {menubar}; color: {text}; }
    QMenuBar::item { padding: 3px 7px; background: transparent; }
    QMenuBar::item:selected { background: {hot}; border: 1px solid {hotBorder}; }
    QMenu { background: {menu}; color: {text}; border: 1px solid {menuBorder}; padding: 2px; }
    QMenu::item { padding: 3px 24px 3px 28px; }
    QMenu::item:selected { background: {menuHot}; color: {menuHotText}; }
    QMenu::item:disabled { color: {gray}; }
    QMenu::separator { height: 1px; background: {menuSeparator}; margin: 3px 4px 3px 28px; }
    QMenu::icon { padding-left: 6px; }

    QTreeView[filelist="true"] { selection-background-color: {selection}; selection-color: {selectionText}; }
    QTreeView[filelist="true"]::item { height: 19px; }
    QTreeView[filelist="true"]::item:selected:!active { background: {selectionInactive}; color: {text}; }
    QTreeView[filelist="true"] QHeaderView::section:hover { background: {headerHover}; }
    QTreeView[filelist="true"] QHeaderView::section, QTreeView[winlist="true"] QHeaderView::section {
      background: {headerBg}; color: {text}; border: none; border-right: 1px solid {headerLine};
      padding: 2px 5px; height: 21px; }

    QTabBar#SessionTabs { background: {tabBg}; }
    QTabBar#SessionTabs::tab { background: {tabBg}; color: {text}; border: 1px solid transparent;
      border-bottom: 1px solid {tabBorder}; padding: 3px 10px; margin-right: 1px; }
    QTabBar#SessionTabs::tab:selected { background: {tabSelected}; border-color: {tabBorder};
      border-bottom-color: {tabSelected}; }
    QTabBar#SessionTabs::tab:hover:!selected { background: {hot}; }

    QStatusBar::item { border: none; border-left: 1px solid {statusLine}; }

    QToolButton[vclbutton="true"] { border: 1px solid {vclBorder}; background: {vcl}; padding: 2px 14px 2px 4px; }
    QToolButton[vclbutton="true"]:hover { background: {vclHover}; border-color: {highlight}; }
    QToolButton[vclbutton="true"][defaultbutton="true"] { border-color: {highlight}; }
    QToolButton[vclbutton="true"]::menu-button { border-left: 1px solid {vclBorder}; width: 12px; }
  )");
  const QHash<QString, QColor> v = {
    {"toolbar", c.Toolbar}, {"separator", c.Separator}, {"text", c.Text}, {"hot", c.Hot},
    {"hotBorder", c.HotBorder}, {"pressed", c.Pressed}, {"menubar", c.Menubar}, {"menu", c.Menu},
    {"menuBorder", c.MenuBorder}, {"menuHot", c.MenuHot}, {"menuHotText", c.MenuHotText}, {"gray", c.GrayText},
    {"menuSeparator", c.MenuSeparator}, {"selection", c.Selection}, {"selectionText", c.SelectionText},
    {"selectionInactive", c.SelectionInactive}, {"headerHover", c.HeaderHover}, {"headerBg", c.HeaderBg},
    {"headerLine", c.HeaderLine}, {"tabBg", c.TabBg}, {"tabBorder", c.TabBorder}, {"tabSelected", c.TabSelected},
    {"statusLine", c.StatusLine}, {"vcl", c.VclButton}, {"vclBorder", c.VclButtonBorder},
    {"vclHover", c.VclButtonHover}, {"highlight", c.Highlight},
  };
  for (auto it = v.begin(); it != v.end(); ++it)
    s.replace("{" + it.key() + "}", it.value().name());
  return s;
}

inline QPalette palette(const Colors & c)
{
  QPalette p;
  p.setColor(QPalette::Window, c.Window);
  p.setColor(QPalette::WindowText, c.Text);
  p.setColor(QPalette::Base, c.Base);
  p.setColor(QPalette::AlternateBase, c.AlternateBase);
  p.setColor(QPalette::Text, c.Text);
  p.setColor(QPalette::Button, c.Button);
  p.setColor(QPalette::ButtonText, c.Text);
  p.setColor(QPalette::Highlight, c.Highlight);
  p.setColor(QPalette::HighlightedText, Qt::white);
  p.setColor(QPalette::ToolTipBase, c.Dark ? c.Window : QColor(Qt::white));
  p.setColor(QPalette::ToolTipText, c.Text);
  p.setColor(QPalette::Link, c.Link);
  p.setColor(QPalette::PlaceholderText, c.GrayText);
  p.setColor(QPalette::BrightText, c.Dark ? QColor(Qt::white) : QColor(Qt::red));
  if (c.Dark)
  {
    // Fusion rysuje ramki i cienie z tych kolorów
    p.setColor(QPalette::Light, QColor(0x50, 0x50, 0x50));
    p.setColor(QPalette::Midlight, QColor(0x40, 0x40, 0x40));
    p.setColor(QPalette::Mid, QColor(0x2a, 0x2a, 0x2a));
    p.setColor(QPalette::Dark, QColor(0x1a, 0x1a, 0x1a));
    p.setColor(QPalette::Shadow, QColor(0x0a, 0x0a, 0x0a));
  }
  for (auto role : {QPalette::Text, QPalette::ButtonText, QPalette::WindowText})
    p.setColor(QPalette::Disabled, role, c.Dark ? QColor(0x7f, 0x7f, 0x7f) : c.GrayText);
  p.setColor(QPalette::Disabled, QPalette::Base, c.Window);   // wyłączone pole edycji: tło clBtnFace jak w Windows
  return p;
}

// Ustawia motyw według trybu (DarkTheme); asAuto śledzi zmiany motywu systemu na żywo
inline void setMode(int m)
{
  mode() = m;
  const bool dark = m == DarkOn || (m == DarkAuto && systemDark());
  current() = dark ? darkColors() : lightColors();
  qApp->setPalette(palette(current()));
  qApp->setStyleSheet(styleSheet(current()));
  for (QWidget * w : QApplication::allWidgets())
    w->update();
  static bool connected = false;
  if (!connected)
  {
    connected = true;
    QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, qApp, [] {
      if (mode() == DarkAuto)
        setMode(DarkAuto);
    });
    watchSystemColorScheme([] {
      if (mode() == DarkAuto)
        setMode(DarkAuto);
    });
  }
}

inline void apply(QApplication & app, int themeMode = DarkAuto)
{
  app.setStyle(new Style);

  // Czcionki i ikony dołączone do programu (AppImage, archiwum .tar.gz): <prefiks>/share/…
  const QString share = QDir::cleanPath(QCoreApplication::applicationDirPath() + "/../share");
  for (const QFileInfo & font : QDir(share + "/fonts/linuxscp").entryInfoList({"*.ttf", "*.otf"}, QDir::Files))
    QFontDatabase::addApplicationFont(font.absoluteFilePath());

  QFont f;
  // Liberation Sans ma szerokości najbliższe Segoe UI (zmierzone na etykietach z .dfm: +1%;
  // Open Sans +6%), więc napisy mieszczą się w kontrolkach o rozmiarach z oryginału
  f.setFamilies({"Segoe UI", "Selawik", "Liberation Sans", "Arimo", "Open Sans", "Noto Sans", "DejaVu Sans"});
  f.setPixelSize(12);
  app.setFont(f);

  // Własny motyw ikon „LinuxSCP” w zasobach (art/icons: wygenerowane atlasy, GPL), dziedziczy
  // z AdwaitaLegacy (np. ikony typów plików). Oryginalne ikony WinSCP nie są na licencji GPL.
  // Bez wtyczki platformy (np. offscreen) Qt nie zna katalogów XDG – dodaj je jawnie
  QStringList paths = QIcon::themeSearchPaths();
  const QString xdg = qEnvironmentVariable("XDG_DATA_DIRS", "/usr/local/share:/usr/share");
  paths.prepend(QStringLiteral(":/icons"));
  paths << share + "/icons" << QDir::homePath() + "/.local/share/icons";
  for (const QString & d : xdg.split(':', Qt::SkipEmptyParts))
    paths << d + "/icons";
  paths.removeDuplicates();
  QIcon::setThemeSearchPaths(paths);
  QIcon::setThemeName("LinuxSCP");
  QIcon::setFallbackThemeName("hicolor");

  setMode(themeMode);
}

} // namespace WinLook
