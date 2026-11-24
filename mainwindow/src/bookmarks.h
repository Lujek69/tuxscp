// SPDX-License-Identifier: GPL-3.0-or-later
// Zakładki katalogów / profile lokalizacji (TBookmarks, core/Bookmarks.cpp).
// WinSCP.ini: [Configuration\Bookmarks\Local\<klucz>] nazwa=katalog lokalny,
// [Configuration\Bookmarks\Remote\<klucz>] nazwa=katalog zdalny, folder = podsekcja
// [...\<klucz>\<folder>]; klucz = "użytkownik@host[:port]" (TSessionData::SessionKey) albo
// "_!_shared" dla zakładek wspólnych. Zakładki z okna "Otwórz katalog" mają nazwę = katalog
// i tylko jedną stronę.
#pragma once

#include "sessiondata.h"

#include <QList>
#include <QString>

struct Bookmark
{
  QString Name;
  QString Node;     // folder (jeden poziom)
  QString Local;
  QString Remote;
  int ShortCut = 0; // zachowywany ([...\ShortCuts\...]), jeszcze bez przypisywania
  QString side(bool remote) const { return remote ? Remote : Local; }
};

namespace Bookmarks
{
  QString sessionKey(const SessionData & d);   // "user@host" + ":port", gdy port nie jest domyślny
  inline QString sharedKey() { return QStringLiteral("_!_shared"); }
  QList<Bookmark> load(const QString & key);
  void save(const QString & key, const QList<Bookmark> & list);
}
