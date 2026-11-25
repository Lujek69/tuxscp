// SPDX-License-Identifier: GPL-3.0-or-later
// Kopiowanie i przenoszenie między panelami lokalnymi (TScpCommanderForm::LocalLocalCopy):
// okno CopyLocal.dfm (ścieżka docelowa z maską) i operacja na plikach jak TFileOperator
// (w Windows systemowa) – w osobnym wątku, z postępem, pytaniem o nadpisanie i o błędy.
#pragma once

#include <QString>
#include <QStringList>

class QWidget;

namespace LocalCopy
{
  // false = anulowano; targetDir i mask zmieniane po OK; doNotShowAgain – "Nie pokazuj więcej"
  bool dialog(QWidget * parent, bool move, const QStringList & sources, QString & targetDir, QString & mask,
              bool & doNotShowAgain);
  // Wykonanie (modalne okno postępu); zwraca false przy błędzie albo przerwaniu
  bool run(QWidget * parent, const QStringList & sources, const QString & targetDir, const QString & mask, bool move);
}
