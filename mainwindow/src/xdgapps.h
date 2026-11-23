// SPDX-License-Identifier: GPL-3.0-or-later
// Programy zarejestrowane w systemie dla typów plików (pliki .desktop, mimeinfo.cache).
// Linuksowy odpowiednik listy edytorów, którą WinSCP wykrywa w Windows (Notepad, Notepad++…).
#pragma once

#include <QIcon>
#include <QList>
#include <QString>

struct DesktopApp
{
  QString Id;      // np. "org.gnome.TextEditor.desktop"
  QString Name;    // nazwa w języku interfejsu
  QString Exec;
  QIcon Icon;
  QStringList Categories;
};

namespace XdgApps {
QList<DesktopApp> forMimeType(const QString & mime);   // bez duplikatów, w kolejności rejestracji
QList<DesktopApp> textEditors();                         // text/plain i pokrewne
bool launch(const DesktopApp & app, const QString & file);
}
