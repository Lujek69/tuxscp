// SPDX-License-Identifier: GPL-3.0-or-later
// Okna synchronizacji budowane z FullSynchronize.dfm i SynchronizeChecklist.dfm.
#pragma once

#include "sync.h"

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
  QString localDirectory() const;
  QString remoteDirectory() const;
  void accept() override;

private:
  void updateControls();
  template<class T> T * c(const char * name) const;
  bool FCanChecksum = false;
};

class SynchronizeChecklistDialog : public QDialog
{
  Q_OBJECT
public:
  SynchronizeChecklistDialog(const QVector<SyncItem> & items, const SyncParams & params,
                             const QString & localDir, const QString & remoteDir, QWidget * parent = nullptr);
  QVector<SyncItem> items() const { return FItems; }

private:
  void fill();
  void updateRow(int index);
  void updateStatus();
  void setChecked(bool all, bool checked);
  void reverseSelected();
  static QIcon actionIcon(SyncItem::Action a);

  QVector<SyncItem> FItems;
  SyncParams FParams;
  QString FLocalDir, FRemoteDir;
  QTreeWidget * FList;
  QList<QLabel *> FStatus;
  bool FFilling = false;
};
