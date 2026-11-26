// SPDX-License-Identifier: GPL-3.0-or-later
#include "transferqueue.h"
#include "config.h"

#include <QApplication>
#include <QTimer>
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
  for (Connection * c : std::as_const(FConnections))
  {
    disconnect(c->Fs, nullptr, this, nullptr);
    delete c->Fs;
    delete c;
  }
}

const QueueItem * TransferQueue::item(int id) const
{
  for (const QueueItem & i : FItems)
    if (i.Id == id)
      return &i;
  return nullptr;
}

QueueItem * TransferQueue::byId(int id)
{
  for (QueueItem & i : FItems)
    if (i.Id == id)
      return &i;
  return nullptr;
}

int TransferQueue::add(bool upload, const QStringList & sources, const QString & target, bool move, bool noConfirm,
                       const CopyParam * params, bool background)
{
  QueueItem i;
  i.Background = background;
  i.Params = params ? *params : config().currentCopyParam();
  i.Id = FNextId++;
  i.Upload = upload;
  i.Move = move;
  i.NoConfirm = noConfirm || (background && config().QueueNoConfirmation);   // "Bez potwierdzeń dla transferów w tle"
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
    if (i.UserAction && (i.UserActionConn || i.Conn))
    {
      // Czekające pytanie: najpierw zwolnienie wątku (pytanie pokaże się i przerwie operację)
      i.UserAction = 0;
      static_cast<Connection *>(i.UserActionConn ? i.UserActionConn : i.Conn)->Fs->releaseUserAction();
      i.UserActionConn = nullptr;
    }
    if (i.Par)
    {
      i.Par->Canceled = true;
      for (const QueueItem::Helper & h : std::as_const(i.Helpers))
        static_cast<Connection *>(h.Conn)->Fs->cancelTransfer(h.TransferId);
    }
    if (i.St == QueueItem::Running && i.Conn)
      static_cast<Connection *>(i.Conn)->Fs->cancelTransfer(i.TransferId);   // koniec sygnałem transferFinished
    else if (i.St == QueueItem::Pending || i.St == QueueItem::Connecting)
    {
      if (auto * c = static_cast<Connection *>(i.Conn))
        c->Item = 0;
      const QueueItem copy = i;
      FItems.removeAt(n);
      emit changed();
      emit itemFinished(copy.Id, copy.Upload, copy.Target, QString(), true, copy.Move);
    }
    else
    {
      FItems.removeAt(n);   // zakończony – usunięcie z listy
      emit changed();
    }
    return;
  }
}

void TransferQueue::cancelAll()
{
  const QList<QueueItem> items = FItems;
  for (const QueueItem & i : items)
    if (i.St == QueueItem::Pending || i.St == QueueItem::Connecting || i.St == QueueItem::Running)
      cancel(i.Id);
}

void TransferQueue::setBackground(int id, bool background)
{
  if (QueueItem * i = byId(id))
    i->Background = background;
}

void TransferQueue::showUserAction(int id)
{
  QueueItem * i = byId(id);
  if (!i || !i->UserAction || !i->Conn)
    return;
  i->UserAction = 0;
  emit changed();
  static_cast<Connection *>(i->UserActionConn ? i->UserActionConn : i->Conn)->Fs->releaseUserAction();
  i->UserActionConn = nullptr;
}

void TransferQueue::execute(int id)
{
  if (QueueItem * i = byId(id); i && i->St == QueueItem::Pending)
  {
    i->Force = true;
    startNext();
  }
}

void TransferQueue::setPaused(int id, bool pause)
{
  QueueItem * i = byId(id);
  if (!i || i->St != QueueItem::Running || i->Paused == pause || !i->Conn)
    return;
  i->Paused = pause;
  static_cast<Connection *>(i->Conn)->Fs->pauseTransfer(pause);
  for (const QueueItem::Helper & h : std::as_const(i->Helpers))
    static_cast<Connection *>(h.Conn)->Fs->pauseTransfer(pause);
  emit changed();
}

void TransferQueue::setPausedAll(bool pause)
{
  QList<int> ids;
  for (const QueueItem & i : std::as_const(FItems))
    if (i.St == QueueItem::Running)
      ids << i.Id;
  for (int id : ids)
    setPaused(id, pause);
}

// Oczekujący element przesuwany o jedną pozycję wśród oczekujących
bool TransferQueue::move(int id, int delta)
{
  for (int n = 0; n < FItems.size(); ++n)
    if (FItems[n].Id == id)
    {
      const int m = n + delta;
      if (FItems[n].St != QueueItem::Pending || m < 0 || m >= FItems.size() || FItems[m].St != QueueItem::Pending)
        return false;
      FItems.swapItemsAt(n, m);
      emit changed();
      return true;
    }
  return false;
}

void TransferQueue::deleteAllDone()
{
  bool any = false;
  for (int n = FItems.size() - 1; n >= 0; --n)
    if (FItems[n].St == QueueItem::Done)
    {
      FItems.removeAt(n);
      any = true;
    }
  if (any)
    emit changed();
}

void TransferQueue::setSpeed(int id, quint32 cps)
{
  QueueItem * i = byId(id);
  if (!i)
    return;
  i->Params.CPSLimit = cps;
  if (i->St == QueueItem::Running && i->Conn)
    static_cast<Connection *>(i->Conn)->Fs->setSpeedLimit(int(cps));
  for (const QueueItem::Helper & h : std::as_const(i->Helpers))
    static_cast<Connection *>(h.Conn)->Fs->setSpeedLimit(int(cps));
  emit changed();
}

void TransferQueue::setEnabled(bool enabled)
{
  if (FEnabled == enabled)
    return;
  FEnabled = enabled;
  emit changed();
  startNext();
}

bool TransferQueue::hasActive() const
{
  for (const QueueItem & i : FItems)
    if (i.St == QueueItem::Pending || i.St == QueueItem::Connecting || i.St == QueueItem::Running)
      return true;
  return false;
}

// TTerminalQueue: wolne połączenie bierze następny element; nowe połączenia do QueueTransfersLimit.
// Wyłączona kolejka nie startuje oczekujących; "Wykonaj teraz" (Force) – także ponad limit.
void TransferQueue::startNext()
{
  const int baseLimit = qMax(1, config().QueueTransfersLimit);
  for (;;)
  {
    QueueItem * next = nullptr;
    for (QueueItem & i : FItems)
      if (i.St == QueueItem::Pending && i.Force)
      {
        next = &i;
        break;
      }
    if (!next && FEnabled)
      for (QueueItem & i : FItems)
        if (i.St == QueueItem::Pending)
        {
          next = &i;
          break;
        }
    // ContinueParallelOperation: gdy czekają inne pozycje, połączenia pomocnicze kończą po bieżącym pliku;
    // gdy nic nie czeka – wolne połączenia dołączają do pozycji przesyłanych równolegle
    for (QueueItem & i : FItems)
      if (i.Par && i.St == QueueItem::Running)
        i.Par->Yield = next != nullptr;
    if (!next)
    {
      for (QueueItem & i : FItems)
        if (i.Par && i.St == QueueItem::Running)
          addHelpers(i);
      return;
    }
    int busy = 0;
    for (Connection * c : std::as_const(FConnections))
      busy += c->Item != 0 ? 1 : 0;
    const int limit = next->Force ? qMax(baseLimit, busy + 1) : baseLimit;
    Connection * idle = nullptr;
    for (Connection * c : std::as_const(FConnections))
      if (c->Connected && c->Item == 0)
      {
        idle = c;
        break;
      }
    if (idle)
    {
      startOn(idle, *next);
      continue;
    }
    if (FConnections.size() >= limit)
      return;
    // Nowe połączenie dla tego elementu
    next->St = QueueItem::Connecting;
    next->Conn = createConnection(next->Id, false);
    emit changed();
  }
}

// Połączenie kolejki (helper: pomocnicze dla pozycji przesyłanej równolegle)
TransferQueue::Connection * TransferQueue::createConnection(int itemId, bool helper)
{
    auto * c = new Connection;
    c->Fs = new RemoteFileSystem(FDialogParent, nullptr);
    c->Helper = helper;
    // QueueAutoPopup wyłączone: pytanie czeka, aż użytkownik wybierze "Pokaż pytanie" w kolejce
    c->Fs->setUserActionHandler([this, c](int kind) {
      if (config().QueueAutoPopup)
        return false;
      QueueItem * i = byId(c->Item);
      if (!i || !i->Background)   // na pierwszym planie (okno postępu) pytania zawsze od razu
        return false;
      i->UserAction = kind;
      i->UserActionConn = c;
      emit changed();
      emit itemProgress(i->Id);
      emit userActionPending(i->Id);
      return true;
    });
    c->Item = itemId;
    FConnections << c;
    const QString prefix = FConnections.size() == 1 ? FLogPrefix : QString(FLogPrefix).replace("1", QString::number(FConnections.size()));
    if (FLog)
    {
      c->Fs->setLog(FLog, prefix);
      FLog->addStartupInfo(FSession, prefix);
    }
    connect(c->Fs, &RemoteFileSystem::transferProgress, this, [this, c](const TransferProgress & p) { onProgress(c, p); });
    connect(c->Fs, &RemoteFileSystem::transferFinished, this, [this, c](int id, const QString & e, bool cn) { onFinished(c, id, e, cn); });
    connect(c->Fs, &RemoteFileSystem::parallelReady, this, [this, c](int transferId) {
      for (QueueItem & i : FItems)
        if (i.Conn == c && i.TransferId == transferId && i.St == QueueItem::Running)
        {
          addHelpers(i);
          return;
        }
    });
    connect(c->Fs, &RemoteFileSystem::opened, this, [this, c] {
      c->Connected = true;
      if (c->Helper)
      {
        // Pomocnicze: dołącza do pozycji, jeśli jeszcze trwa i zostały pliki
        c->Helper = false;
        if (QueueItem * i = byId(c->Item); i && i->St == QueueItem::Running && i->Par && !i->Par->Canceled)
        {
          startHelper(c, *i);
          return;
        }
        c->Item = 0;
        startNext();
        return;
      }
      if (QueueItem * i = byId(c->Item); i && i->St == QueueItem::Connecting)
      {
        startOn(c, *i);
        return;
      }
      c->Item = 0;
      startNext();
    });
    connect(c->Fs, &RemoteFileSystem::openFailed, this, [this, c](const QString & msg) {
      FConnections.removeAll(c);
      c->Fs->deleteLater();
      if (c->Helper)
      {
        // Nieudane połączenie pomocnicze – pozycja trwa dalej na pozostałych
        delete c;
        return;
      }
      bool anyConnected = false;
      for (Connection * o : std::as_const(FConnections))
        anyConnected = anyConnected || o->Connected;
      if (anyConnected)
      {
        // Inne połączenia działają – element czeka na nie
        if (QueueItem * i = byId(c->Item))
        {
          i->St = QueueItem::Pending;
          i->Conn = nullptr;
        }
        delete c;
        emit changed();
        startNext();
        return;
      }
      delete c;
      // Żadne połączenie nie działa: oczekujące kończą się błędem połączenia
      QList<QueueItem> failed;
      for (int n = FItems.size() - 1; n >= 0; --n)
        if (FItems[n].St == QueueItem::Pending || FItems[n].St == QueueItem::Connecting)
          failed.prepend(FItems.takeAt(n));
      emit changed();
      for (const QueueItem & i : failed)
        emit itemFinished(i.Id, i.Upload, i.Target, msg, false, i.Move);
    });
    c->Fs->open(FSession);
    return c;
}

// QueueParallel: transfer w tle (nie synchronizacja), protokół z fcParallelTransfers (bez SCP), limit > 1
bool TransferQueue::parallelAllowed(const QueueItem & item) const
{
  return item.Background && !item.Sync && config().QueueParallel && FSession.Protocol != fsSCPonly &&
         config().QueueTransfersLimit > 1;
}

// TTerminalQueue::TryAddParallelOperation: wolne połączenia i nowe do limitu, gdy nic innego nie czeka
void TransferQueue::addHelpers(QueueItem & item)
{
  if (!item.Par || item.Par->Canceled || !FEnabled)
    return;
  {
    QMutexLocker lock(&item.Par->Mutex);
    if (!item.Par->Ready || item.Par->Next >= item.Par->Files.size())
      return;
  }
  for (const QueueItem & i : std::as_const(FItems))
    if (i.St == QueueItem::Pending)
      return;   // pierwszeństwo mają czekające pozycje
  item.Par->Yield = false;
  for (Connection * c : std::as_const(FConnections))
    if (c->Connected && c->Item == 0)
      startHelper(c, item);
  const int limit = qMax(1, config().QueueTransfersLimit);
  while (FConnections.size() < limit)
    createConnection(item.Id, true);
}

void TransferQueue::startHelper(Connection * c, QueueItem & item)
{
  c->Item = item.Id;
  c->Fs->pauseTransfer(item.Paused);
  c->Fs->setSpeedLimit(item.Params.CPSLimit ? int(item.Params.CPSLimit) : -1);
  QueueItem::Helper h;
  h.Conn = c;
  h.TransferId = c->Fs->transferParallel(item.Par, item.Upload, item.Move, item.Params);
  item.Helpers << h;
  emit changed();
}


void TransferQueue::startOn(Connection * c, QueueItem & item)
{
  c->Item = item.Id;
  item.Conn = c;
  item.St = QueueItem::Running;
  item.Timer.start();
  item.Paused = false;
  c->Fs->pauseTransfer(false);
  c->Fs->setSpeedLimit(-1);
  item.Par = parallelAllowed(item) ? std::make_shared<ParallelOperation>() : ParallelOperationPtr();
  item.TransferId = item.Sync ? c->Fs->synchronizeExecute(item.SyncItems, item.SyncTimestamp, item.Params)
                              : c->Fs->transfer(item.Upload, item.Sources, item.Target, item.Move, item.NoConfirm, item.Params,
                                                item.Par);
  emit changed();
}

void TransferQueue::onProgress(Connection * c, const TransferProgress & p)
{
  for (QueueItem & i : FItems)
  {
    if (i.St != QueueItem::Running)
      continue;
    bool mine = i.Conn == c && i.TransferId == p.Id;
    if (mine)
      i.OwnProgress = p;
    for (QueueItem::Helper & h : i.Helpers)
      if (h.Conn == c && h.TransferId == p.Id)
      {
        h.Done = p.Done;
        h.FilesDone = p.FilesDone;
        mine = true;
      }
    if (!mine)
      continue;
    // Postęp pozycji: całość z pierwszego połączenia, przesłane bajty i pliki – suma wszystkich
    i.Progress = i.OwnProgress;
    for (const QueueItem::Helper & h : std::as_const(i.Helpers))
    {
      i.Progress.Done += h.Done;
      i.Progress.FilesDone += h.FilesDone;
    }
    i.Progress.Done += i.HelpersDone;
    i.Progress.FilesDone += i.HelpersFilesDone;
    emit itemProgress(i.Id);
    return;
  }
}

// Zakończony element: zostaje na liście QueueKeepDoneItemsFor sekund (-1 = zawsze, 0 = wcale)
void TransferQueue::onFinished(Connection * c, int transferId, const QString & error, bool canceled)
{
  for (QueueItem & i : FItems)
    for (int h = 0; h < i.Helpers.size(); ++h)
      if (i.Helpers[h].Conn == c && i.Helpers[h].TransferId == transferId)
      {
        // Połączenie pomocnicze skończyło (brak plików albo ustąpiło innym pozycjom)
        i.HelpersDone += i.Helpers[h].Done;
        i.HelpersFilesDone += i.Helpers[h].FilesDone;
        i.Helpers.removeAt(h);
        c->Item = 0;
        emit changed();
        startNext();
        return;
      }
  c->Item = 0;
  for (int n = 0; n < FItems.size(); ++n)
    if (FItems[n].Conn == c && FItems[n].TransferId == transferId && FItems[n].St == QueueItem::Running)
    {
      QueueItem & i = FItems[n];
      const QueueItem done = i;
      // Sygnał dźwiękowy po długiej operacji (BeepOnFinish, BeepOnFinishAfter)
      if (config().BeepOnFinish && i.Timer.isValid() && i.Timer.elapsed() > qint64(config().BeepOnFinishAfter) * 1000)
        QApplication::beep();
      const int keep = config().QueueKeepDoneItems ? config().QueueKeepDoneItemsFor : 0;
      if (keep == 0 || canceled || !error.isEmpty())
        FItems.removeAt(n);
      else
      {
        i.St = QueueItem::Done;
        i.Conn = nullptr;
        i.ElapsedMs = i.Timer.isValid() ? i.Timer.elapsed() : 0;
        if (keep > 0)
          QTimer::singleShot(keep * 1000, this, [this, id = done.Id] {
            for (int k = 0; k < FItems.size(); ++k)
              if (FItems[k].Id == id && FItems[k].St == QueueItem::Done)
              {
                FItems.removeAt(k);
                emit changed();
                return;
              }
          });
      }
      emit changed();
      emit itemFinished(done.Id, done.Upload, done.Target, error, canceled, done.Move);
      break;
    }
  startNext();
}
