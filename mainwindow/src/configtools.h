// SPDX-License-Identifier: GPL-3.0-or-later
// Narzędzia okna logowania (TLoginDialog: Import/Export, CleanUpAction): kopia konfiguracji do pliku INI,
// przywrócenie z kopii (z ponownym uruchomieniem programu) i okno czyszczenia danych (Cleanup.dfm).
#pragma once

class QWidget;

namespace ConfigTools
{
  void exportConfiguration(QWidget * parent);
  // true – konfiguracja zaimportowana, program uruchamiany ponownie (wywołujący kończy działanie)
  bool importConfiguration(QWidget * parent);
  // TCleanupDialog: true – coś usunięto (okno logowania odświeża listę stron)
  bool cleanup(QWidget * parent);
  // ExecuteSelf + TerminateApplication: nowa instancja programu (w AppImage – plik AppImage), ta kończy
  void restartApplication();
}
