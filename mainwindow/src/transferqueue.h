// SPDX-License-Identifier: GPL-3.0-or-later
// Kolejka transferów (TTerminalQueue w WinSCP). Przesyła przez osobne połączenie
// w tle, więc przeglądanie katalogów działa w trakcie transferu.
#pragma once

#include "sessiondata.h"
#include "remotefilesystem.h"

#include <QElapsedTimer>
#include <QList>
#include <QObject>

class QWidget;

struct QueueItem
{
  enum State { Pending, Connecting, Running, Done, Failed, Canceled };

  int Id = 0;
  int TransferId = 0;
  bool Upload = true;
  bool Move = false;
  bool NoConfirm = false;
  bool Sync = false;                 // pozycja synchronizacji (lista kontrolna)
  QVector<SyncItem> SyncItems;
  bool SyncTimestamp = false;
  QStringList Sources;
  QString Target;
  CopyParam Params;
  State St = Pending;
  TransferProgress Progress;
  QElapsedTimer Timer;
  QString Error;

  qint64 speed() const;              // B/s
  QString operationName() const;    // "Upload" / "Download"
};

class TransferQueue : public QObject
{
  Q_OBJECT
public:
  TransferQueue(QWidget * dialogParent, const SessionData & session, QObject * parent = nullptr);
  ~TransferQueue() override;

  // params: ustawienia transferu (domyślnie bieżący preset z paska narzędzi)
  int add(bool upload, const QStringList & sources, const QString & target, bool move = false,
          bool noConfirm = false, const CopyParam * params = nullptr);
  int addSynchronization(const QVector<SyncItem> & items, bool timestamp, const QString & localDir,
                         const QString & remoteDir, const CopyParam * params = nullptr);
  void cancel(int id);
  void cancelAll();
  const QList<QueueItem> & items() const { return FItems; }
  const QueueItem * item(int id) const;
  bool isEmpty() const { return FItems.isEmpty(); }
  void setLog(const std::shared_ptr<SessionLog> & log, const QString & prefix) { FLog = log; FLogPrefix = prefix; }

signals:
  void changed();
  void itemProgress(int id);
  // Element zakończony (z sukcesem, błędem albo przerwany) – panel docelowy do odświeżenia
  void itemFinished(int id, bool upload, const QString & target, const QString & error, bool canceled, bool move);

private:
  void startNext();
  void onProgress(const TransferProgress & p);
  void onFinished(int transferId, const QString & error, bool canceled);
  QueueItem * byTransferId(int transferId);

  QWidget * FDialogParent;
  SessionData FSession;
  RemoteFileSystem * FFs = nullptr;
  bool FConnected = false;
  bool FConnecting = false;
  QList<QueueItem> FItems;
  int FNextId = 1;
  int FRunning = 0;   // Id elementu w trakcie przesyłania
  std::shared_ptr<SessionLog> FLog;
  QString FLogPrefix;
};
