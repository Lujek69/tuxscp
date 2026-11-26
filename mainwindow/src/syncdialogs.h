// SPDX-License-Identifier: GPL-3.0-or-later
// Okna synchronizacji budowane z FullSynchronize.dfm i SynchronizeChecklist.dfm.
#pragma once

#include "sync.h"
#include <functional>
#include "customcommand.h"
#include "copyparam.h"

#include <QDialog>

class QLabel;
class QTreeWidget;
class QTreeWidgetItem;

class FullSynchronizeDialog : public QDialog
{
  Q_OBJECT
public:
  // canChecksum: protokół z powłoką poleceń (CanCalculateChecksum) – SFTP i SCP
  FullSynchronizeDialog(const QString & localDir, const QString & remoteDir, bool haveSelection,
                        QWidget * parent = nullptr, bool canChecksum = false);
  SyncParams params() const;
  // fsoLocalLocal: dwa katalogi lokalne (lewy/prawy), bez parametrów transferu i znaczników czasu
  void setLocalLocal();
  // Ustawienia transferu (przycisk "Ustawienia transferu..." i opis w CopyParamGroup)
  void setCopyParam(const CopyParam & params, int attrs);
  CopyParam copyParam() const { return FCopyParam; }
  QString localDirectory() const;
  QString remoteDirectory() const;
  void accept() override;

private:
  void updateControls();
  template<class T> T * c(const char * name) const;
  bool FCanChecksum = false;
  bool FLocalLocal = false;
  CopyParam FCopyParam;
  int FCopyParamAttrs = 0;
};

class SynchronizeChecklistDialog : public QDialog
{
  Q_OBJECT
public:
  SynchronizeChecklistDialog(const QVector<SyncItem> & items, const SyncParams & params,
                             const QString & localDir, const QString & remoteDir, QWidget * parent = nullptr);
  QVector<SyncItem> items() const { return FItems; }
  void setLocalLocal();   // spLocalLocal: kolumny "Lewy katalog"/"Prawy katalog"

  // Operacje okna głównego (TSynchronizeChecklistDialog: OnSynchronizeMove, OnCustomCommandMenu,
  // CalculateSize): remote = strona zdalna (prawa przy lokalny-lokalny)
  struct Handlers
  {
    std::function<bool(bool remote, const QString & from, const QString & to)> Move;
    std::function<qint64(bool remote, const QString & directory)> DirectorySize;   // < 0 = błąd
    QList<CustomCommandType> Commands;   // polecenia lokalne z "!^!" (plik lokalny i zdalny)
    std::function<void(const CustomCommandType & command, const QStringList & local, const QStringList & remote)> RunCommand;
  };
  void setHandlers(const Handlers & handlers);

private:
  void fill();
  void updateRow(int index);
  void updateStatus();
  void setChecked(bool all, bool checked);
  void reverseSelected();
  void updateActions();
  void moveSelected();
  void calculateSize(bool all);
  void findMoveCandidate();
  QList<int> selectedIndexes() const;
  static QIcon actionIcon(SyncItem::Action a);

  Handlers FHandlers;
  bool FLocalLocal = false;
  QVector<SyncItem> FItems;
  SyncParams FParams;
  QString FLocalDir, FRemoteDir;
  QTreeWidget * FList;
  QList<QLabel *> FStatus;
  bool FFilling = false;
};
