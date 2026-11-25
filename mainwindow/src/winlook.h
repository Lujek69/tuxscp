// SPDX-License-Identifier: GPL-3.0-or-later
// Wspólny wygląd "jak Windows 10" (WinSCP: Segoe UI 9pt, kolory systemowe Win10).
#pragma once

#include <QApplication>
#include <QColor>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFont>
#include <QIcon>
#include <QPalette>
#include <QStyleFactory>

namespace WinLook {

// Kolory systemowe Windows 10 używane przez WinSCP (TPathLabel itp.)
inline const QColor ActiveCaption(0x99, 0xb4, 0xd1);
inline const QColor InactiveCaption(0xbf, 0xcd, 0xdb);
inline const QColor BtnFace(0xf0, 0xf0, 0xf0);
inline const QColor Highlight(0x00, 0x78, 0xd7);

inline void apply(QApplication & app)
{
  app.setStyle(QStyleFactory::create("Fusion"));

  QPalette p;
  p.setColor(QPalette::Window, BtnFace);
  p.setColor(QPalette::WindowText, Qt::black);
  p.setColor(QPalette::Base, Qt::white);
  p.setColor(QPalette::AlternateBase, QColor(0xf7, 0xf7, 0xf7));
  p.setColor(QPalette::Text, Qt::black);
  p.setColor(QPalette::Button, QColor(0xe1, 0xe1, 0xe1));
  p.setColor(QPalette::ButtonText, Qt::black);
  p.setColor(QPalette::Highlight, Highlight);
  p.setColor(QPalette::HighlightedText, Qt::white);
  p.setColor(QPalette::ToolTipBase, Qt::white);
  p.setColor(QPalette::ToolTipText, Qt::black);
  p.setColor(QPalette::Disabled, QPalette::Text, QColor(0x6d, 0x6d, 0x6d));
  p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x6d, 0x6d, 0x6d));
  p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(0x6d, 0x6d, 0x6d));
  p.setColor(QPalette::Disabled, QPalette::Base, BtnFace);   // wyłączone pole edycji: tło clBtnFace jak w Windows
  app.setPalette(p);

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

  // Płaskie paski narzędzi i menu jak w motywie Windows 10 (TBX "Office XP"-like)
  app.setStyleSheet(R"(
    QToolBar { background: #f0f0f0; border: none; spacing: 0px; padding: 0px; }
    QToolBar::separator { background: #c8c8c8; width: 1px; margin: 3px 2px; }
    QToolButton { border: 1px solid transparent; border-radius: 0; padding: 1px; }
    QToolButton:hover { background: #e5f3ff; border-color: #cce8ff; }
    QToolButton:pressed, QToolButton:checked { background: #cce8ff; border-color: #99d1ff; }
    QToolButton[popupMode="1"] { padding-right: 11px; }
    QToolButton::menu-button { border: 1px solid transparent; width: 9px; }
    QToolButton::menu-button:hover { border-left-color: #cce8ff; }
    QMenuBar { background: #f0f0f0; }
    QMenuBar::item { padding: 3px 7px; background: transparent; }
    QMenuBar::item:selected { background: #e5f3ff; border: 1px solid #cce8ff; }
    QMenu { background: #f2f2f2; border: 1px solid #ccc; padding: 2px; }
    QMenu::item { padding: 3px 24px 3px 28px; }
    QMenu::item:selected { background: #91c9f7; color: black; }
    QMenu::item:disabled { color: #6d6d6d; }
    QMenu::separator { height: 1px; background: #d7d7d7; margin: 3px 4px 3px 28px; }
    QMenu::icon { padding-left: 6px; }
  )");
}

} // namespace WinLook
