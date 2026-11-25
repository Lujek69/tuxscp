// SPDX-License-Identifier: GPL-3.0-or-later
// Okno "Generuj adres URL/kod sesji" (TGenerateUrlDialog, GenerateUrl.dfm): adres URL sesji albo
// plików i skrypt dla trybu skryptowego (plik skryptu, skrypt powłoki, wiersz poleceń).
#pragma once

#include "sessiondata.h"

#include <QStringList>

class QWidget;

namespace GenerateUrl
{
  // files – pełne ścieżki zdalne (adresy plików) albo pusta lista (adres sesji i kod);
  // hostKey – "typ SHA256:odcisk" z połączenia
  void execute(QWidget * parent, const SessionData & session, const QString & remoteDir, const QStringList & files,
               const QString & hostKey);

  QString sessionUrl(const SessionData & session, bool userName, bool password, bool hostKey, const QString & hostKeyText,
                     const QString & path, bool rawSettings);
}
