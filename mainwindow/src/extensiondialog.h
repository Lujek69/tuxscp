// SPDX-License-Identifier: GPL-3.0-or-later
// Okno opcji rozszerzenia (TCustomCommandOptionsDialog): opcje -run przed wykonaniem albo -config
// z Preferencji > Polecenia > Konfiguruj; wartości w config().CustomCommandOptions
#pragma once

#include "extensions.h"

class QWidget;

namespace ExtensionDialog
{
  // flag: ExtensionOption::Run albo ::Config; site – nazwa strony dla opcji -site. false = anulowano
  bool execute(QWidget * parent, const Extension & e, int flag, const QString & site);
}
