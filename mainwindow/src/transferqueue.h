// SPDX-License-Identifier: GPL-3.0-or-later
// Kolejka transferów (TTerminalQueue w WinSCP). Przesyła przez osobne połączenia w tle (do
// QueueTransfersLimit naraz, każde zadanie w swoim połączeniu), więc przeglądanie katalogów
// działa w trakcie transferu. Zakończone elementy zostają na liście QueueKeepDoneItemsFor sekund.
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
  void * Conn = nullptr;             // połączenie, które przesyła ten element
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
  qint64 ElapsedMs = -1;             // czas przesyłania zakończonego elementu
  QString Error;
  bool Paused = false;               // wstrzymany w trakcie (qsPaused)
  bool Force = false;                // "Wykonaj teraz": dodatkowe połączenie ponad limit
  bool Background = false;           // w tle (bez okna postępu) – tylko wtedy pytania mogą czekać (QueueAutoPopup)
  // Transfer równoległy (QueueParallel): wspólna lista plików i połączenia pomocnicze
  ParallelOperationPtr Par;
  struct Helper { void * Conn = nullptr; int TransferId = 0; qint64 Done = 0; int FilesDone = 0; };
  QList<Helper> Helpers;
  TransferProgress OwnProgress;      // postęp pierwszego połączenia (bez pomocniczych)
  qint64 HelpersDone = 0;            // zakończone połączenia pomocnicze
  int HelpersFilesDone = 0;
  void * UserActionConn = nullptr;   // połączenie, które czeka z pytaniem
  int UserAction = 0;                // qsQuery/qsError/qsPrompt: czeka na pokazanie pytania (RemoteFileSystem::UserActionKind)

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
          bool noConfirm = false, const CopyParam * params = nullptr, bool background = false);
  int addSynchronization(const QVector<SyncItem> & items, bool timestamp, const QString & localDir,
                         const QString & remoteDir, const CopyParam * params = nullptr);
  void cancel(int id);
  void showUserAction(int id);
  void setBackground(int id, bool background);   // qoItemQuery/qoItemError/qoItemPrompt: pokaż czekające pytanie
  void cancelAll();
  // Panel kolejki (TQueueController::ExecuteOperation)
  void execute(int id);               // qoItemExecute: oczekujący element od razu
  void setPaused(int id, bool pause); // qoItemPause / qoItemResume (przesyłany element)
  void setPausedAll(bool pause);      // qoPauseAll / qoResumeAll
  bool move(int id, int delta);       // qoItemUp / qoItemDown (oczekujące)
  void deleteAllDone();               // qoDeleteAllDone
  void setSpeed(int id, quint32 cps); // qoItemSpeed (B/s, 0 = bez limitu)
  void setEnabled(bool enabled);      // QueueEnableAction: oczekujące nie startują, gdy wyłączone
  bool isEnabled() const { return FEnabled; }
  bool hasActive() const;             // oczekujące albo przesyłane (nie tylko ukończone)
  const QList<QueueItem> & items() const { return FItems; }
  const QueueItem * item(int id) const;
  bool isEmpty() const { return FItems.isEmpty(); }
  void setLog(const std::shared_ptr<SessionLog> & log, const QString & prefix) { FLog = log; FLogPrefix = prefix; }

signals:
  void changed();
  void userActionPending(int id);   // element czeka na odpowiedź (BALLOON_QUEUE_USER_ACTION)
  void itemProgress(int id);
  // Element zakończony (z sukcesem, błędem albo przerwany) – panel docelowy do odświeżenia
  void itemFinished(int id, bool upload, const QString & target, const QString & error, bool canceled, bool move);

private:
  struct Connection
  {
    RemoteFileSystem * Fs = nullptr;
    bool Connected = false;
    int Item = 0;        // element przesyłany albo czekający na to połączenie (0 = wolne)
    bool Helper = false; // połączenie pomocnicze pozycji przesyłanej równolegle
  };
  Connection * createConnection(int itemId, bool helper);
  void addHelpers(QueueItem & item);
  void startHelper(Connection * c, QueueItem & item);
  bool parallelAllowed(const QueueItem & item) const;
  void startNext();
  void startOn(Connection * c, QueueItem & item);
  void onProgress(Connection * c, const TransferProgress & p);
  void onFinished(Connection * c, int transferId, const QString & error, bool canceled);
  QueueItem * byId(int id);

  QWidget * FDialogParent;
  SessionData FSession;
  QList<Connection *> FConnections;
  QList<QueueItem> FItems;
  int FNextId = 1;
  bool FEnabled = true;
  std::shared_ptr<SessionLog> FLog;
  QString FLogPrefix;
};
