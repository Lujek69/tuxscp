// SPDX-License-Identifier: GPL-3.0-or-later
// Preferencje > Integracja (TPreferencesDialog: DesktopIconButton, RegisterAsUrlHandlersButton,
// AddSearchPathButton) w wersji linuksowej: plik .desktop na pulpicie, obsługa adresów sftp:// itd.
// przez xdg-mime, dowiązanie w ~/.local/bin. Każda funkcja zwraca opis wyniku albo błąd.
#pragma once

#include <QString>

namespace Integration
{
  QString executable();   // plik programu (w AppImage – sam plik AppImage)
  bool createDesktopIcon(QString & message);
  bool registerUrlHandlers(QString & message);
  bool addToSearchPath(QString & message);
}
