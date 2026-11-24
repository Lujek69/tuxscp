// SPDX-License-Identifier: GPL-3.0-or-later
// Okno maski (TSelectMaskDialog, SelectMask.dfm): zaznaczanie/odznaczanie, filtr i kolor pliku.
#pragma once

#include <QString>

class QWidget;

namespace SelectMask
{
  enum Mode { Select, Deselect, Filter, FileColor };   // TSelectMaskDialog::TMode

  // false = anulowano. directories – "Zastosuj do katalogów" (Select/Deselect),
  // color – TColor (FileColor; 0 = domyślny)
  bool execute(QWidget * parent, Mode mode, QString & mask, bool * directories = nullptr, int * color = nullptr);
}
