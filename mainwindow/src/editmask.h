// SPDX-License-Identifier: GPL-3.0-or-later
// Okno "Edytuj maskę plików" (TEditMaskDialog, EditMask.dfm) i etykieta "podpowiedzi do masek"
// (HintLabel z tekstami MASK_HINT2, FILE_MASK_EX_HINT, ...).
#pragma once

#include <QString>

class QLabel;
class QWidget;

namespace EditMask
{
  // false = anulowano; mask zmieniana tylko po OK
  bool edit(QWidget * parent, QString & mask);
  // Etykieta jak odnośnik, podpowiedź po najechaniu i kliknięciu. withDirectories: także
  // łączenie masek i maski katalogów (okno wyszukiwania, maski w ustawieniach transferu)
  void installHint(QLabel * label, bool withDirectories);
}
