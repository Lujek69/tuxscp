// SPDX-License-Identifier: GPL-3.0-or-later
// "Utrzymuj aktualny katalog zdalny" (Ctrl+U) – okno z Synchronize.dfm i logika
// TSynchronizeController: obserwuje katalog lokalny i odzwierciedla zmiany na serwerze.
#pragma once

#include "sync.h"
#include "copyparam.h"

#include <QDialog>
#include <QPointer>
#include <QSet>

class QFileSystemWatcher;
class QTimer;
class QTreeWidget;
class RemoteFileSystem;
class TransferQueue;

class KeepUpToDateDialog : public QDialog
{
  Q_OBJECT
public:
  KeepUpToDateDialog(RemoteFileSystem * fs, TransferQueue * queue, const QString & localDir, const QString & remoteDir,
                     const QStringList & selected, QWidget * parent = nullptr);
  ~KeepUpToDateDialog() override;

  bool isSynchronizing() const { return FRunning; }
  void start();
  void stop();

signals:
  void remoteChanged();   // coś wysłano/usunięto – panel zdalny do odświeżenia

protected:
  void reject() override;

private:
  enum Entry { Info, Change, Upload, Delete, Error };
  void log(Entry e, const QString & message);
  void setSynchronizing(bool on);
  void scan(const QString & dir);
  void processPending();
  void synchronizeDirectory(const QString & localDir, bool recursive);
  void executeNext();
  void failed(const QString & error);
  QString remoteFor(const QString & localDir) const;
  template<class T> T * c(const char * name) const;

  QPointer<RemoteFileSystem> FFs;
  QPointer<TransferQueue> FQueue;
  QStringList FSelected;
  QString FLocalRoot, FRemoteRoot;
  SyncParams FParams;
  bool FRecursive = true;
  bool FRunning = false;
  bool FBusy = false;                  // trwa porównanie albo wysyłanie
  QFileSystemWatcher * FWatcher = nullptr;
  QTimer * FDelay = nullptr;
  QSet<QString> FPending;              // katalogi lokalne ze zmianami
  QList<QPair<QString, bool>> FQueueDirs;   // (katalog, rekurencyjnie) do przetworzenia
  QTreeWidget * FLog = nullptr;
  int FBaseHeight = 0;
  CopyParam FCopyParam;                // "Ustawienia transferu" (domyślnie bieżący preset)
  int FCopyParamAttrs = 0;
  bool FContinueOnError = false;       // soContinueOnError: błąd tylko w dzienniku
  void updateCopyParamLabel();
};
