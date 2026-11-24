// SPDX-License-Identifier: GPL-3.0-or-later
#include "transferqueue.h"
#include "config.h"

#include <QWidget>

qint64 QueueItem::speed() const
{
  const qint64 ms = Timer.isValid() ? Timer.elapsed() : 0;
  return ms > 500 ? Progress.Done * 1000 / ms : 0;
}

QString QueueItem::operationName() const
{
  if (Sync)
    return QObject::tr("Synchronize");
  if (Move)
    return Upload ? QObject::tr("Upload and Delete") : QObject::tr("Download and Delete");
  return Upload ? QObject::tr("Upload") : QObject::tr("Download");
}

TransferQueue::TransferQueue(QWidget * dialogParent, const SessionData & session, QObject * parent)
  : QObject(parent), FDialogParent(dialogParent), FSession(session)
{
}

TransferQueue::~TransferQueue()
{
  cancelAll();
  delete FFs;
}

const QueueItem * TransferQueue::item(int id) const
{
  for (const QueueItem & i : FItems)
    if (i.Id == id)
      return &i;
  return nullptr;
}

QueueItem * TransferQueue::byTransferId(int transferId)
{
  for (QueueItem & i : FItems)
    if (i.TransferId == transferId)
      return &i;
  return nullptr;
}

int TransferQueue::add(bool upload, const QStringList & sources, const QString & target, bool move, bool noConfirm,
                       const CopyParam * params)
{
  QueueItem i;
  i.Params = params ? *params : config().currentCopyParam();
  i.Id = FNextId++;
  i.Upload = upload;
  i.Move = move;
  i.NoConfirm = noConfirm;
  i.Sources = sources;
  i.Target = target;
  FItems.append(i);
  emit changed();
  startNext();
  return i.Id;
}

int TransferQueue::addSynchronization(const QVector<SyncItem> & items, bool timestamp, const QString & localDir,
                                      const QString & remoteDir, const CopyParam * params)
{
  QueueItem i;
  i.Params = params ? *params : config().currentCopyParam();
  i.Id = FNextId++;
  i.Sync = true;
  i.SyncItems = items;
  i.SyncTimestamp = timestamp;
  i.Sources = {localDir};
  i.Target = remoteDir;
  FItems.append(i);
  emit changed();
  startNext();
  return i.Id;
}

void TransferQueue::cancel(int id)
{
  for (int n = 0; n < FItems.size(); ++n)
  {
    QueueItem & i = FItems[n];
    if (i.Id != id)
      continue;
    if (i.St == QueueItem::Running && FFs)
      FFs->cancelTransfer(i.TransferId);   // zakończy się sygnałem transferFinished
    else if (i.St == QueueItem::Pending || i.St == QueueItem::Connecting)
    {
      const QueueItem copy = i;
      FItems.removeAt(n);
      emit changed();
      emit itemFinished(copy.Id, copy.Upload, copy.Target, QString(), true, copy.Move);
    }
    return;
  }
}

void TransferQueue::cancelAll()
{
  const QList<QueueItem> items = FItems;
  for (const QueueItem & i : items)
    cancel(i.Id);
}

// Pierwsze zadanie otwiera osobne połączenie (jak "background transfer" w WinSCP)
void TransferQueue::startNext()
{
  if (FRunning || FConnecting)
    return;
  QueueItem * next = nullptr;
  for (QueueItem & i : FItems)
    if (i.St == QueueItem::Pending)
    {
      next = &i;
      break;
    }
  if (!next)
    return;

  if (!FConnected)
  {
    FConnecting = true;
    next->St = QueueItem::Connecting;
    emit changed();
    FFs = new RemoteFileSystem(FDialogParent, nullptr);
    if (FLog)
    {
      FFs->setLog(FLog, FLogPrefix);
      FLog->addStartupInfo(FSession, FLogPrefix);
    }
    connect(FFs, &RemoteFileSystem::transferProgress, this, &TransferQueue::onProgress);
    connect(FFs, &RemoteFileSystem::transferFinished, this, &TransferQueue::onFinished);
    connect(FFs, &RemoteFileSystem::opened, this, [this] {
      FConnecting = false;
      FConnected = true;
      for (QueueItem & i : FItems)
        if (i.St == QueueItem::Connecting)
          i.St = QueueItem::Pending;
      startNext();
    });
    connect(FFs, &RemoteFileSystem::openFailed, this, [this](const QString & msg) {
      FConnecting = false;
      FFs->deleteLater();
      FFs = nullptr;
      // Wszystkie oczekujące kończą się błędem połączenia
      const QList<QueueItem> items = FItems;
      FItems.clear();
      emit changed();
      for (const QueueItem & i : items)
        emit itemFinished(i.Id, i.Upload, i.Target, msg, false, i.Move);
    });
    FFs->open(FSession);
    return;
  }

  next->St = QueueItem::Running;
  next->Timer.start();
  next->TransferId = next->Sync ? FFs->synchronizeExecute(next->SyncItems, next->SyncTimestamp, next->Params)
                                : FFs->transfer(next->Upload, next->Sources, next->Target, next->Move, next->NoConfirm,
                                                next->Params);
  FRunning = next->Id;
  emit changed();
}

void TransferQueue::onProgress(const TransferProgress & p)
{
  if (QueueItem * i = byTransferId(p.Id))
  {
    i->Progress = p;
    emit itemProgress(i->Id);
  }
}

void TransferQueue::onFinished(int transferId, const QString & error, bool canceled)
{
  for (int n = 0; n < FItems.size(); ++n)
    if (FItems[n].TransferId == transferId)
    {
      const QueueItem done = FItems[n];
      // WinSCP domyślnie usuwa z kolejki zakończone elementy
      FItems.removeAt(n);
      FRunning = 0;
      emit changed();
      emit itemFinished(done.Id, done.Upload, done.Target, error, canceled, done.Move);
      break;
    }
  startNext();
}
