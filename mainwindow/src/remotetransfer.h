// SPDX-License-Identifier: GPL-3.0-or-later
// Duplikowanie i przenoszenie plików na serwerze (Shift+F5/F6): okno TRemoteTransferDialog
// (RemoteTransfer.dfm: sesja docelowa, ścieżka z maską, "przez lokalną kopię tymczasową")
// i TRemoteMoveDialog (ścieżka z maską).
#pragma once

#include <QString>
#include <QStringList>

class QWidget;

namespace RemoteTransfer
{
  // sessions – nazwy otwartych sesji zdalnych, dirs – ich bieżące katalogi, current – bieżąca;
  // allowDirect – bieżąca sesja umie kopiować na serwerze
  bool copyDialog(QWidget * parent, const QStringList & sessions, const QStringList & dirs, int current,
                  bool allowDirect, bool multi, int & session, QString & dir, QString & mask, bool & direct);
  bool moveDialog(QWidget * parent, bool multi, QString & dir, QString & mask);
}
