// SPDX-License-Identifier: GPL-3.0-or-later
// Zdalny system plików (SFTP, SCP, FTP) widziany przez panele i kolejkę.
// Cała praca odbywa się w osobnym wątku (RemoteWorker) przez interfejs RemoteBackend;
// RemoteFileSystem żyje w wątku GUI, przekazuje polecenia i zadaje pytania użytkownikowi.
#pragma once

#include "backend.h"
#include "copyparam.h"
#include "sessionlog.h"
#include "filesystem.h"
#include "sessiondata.h"
#include "sync.h"
#include "customcommand.h"
#include <QSemaphore>
#include <QTimer>
#include <memory>
#include <atomic>
#include <QSet>
#include <QWaitCondition>
#include <QMutex>
#include <functional>

class QThread;
class RemoteWorker;

// Stan przesyłania jednego elementu kolejki (TFileOperationProgressType w WinSCP)
struct TransferProgress
{
  int Id = 0;
  qint64 Done = 0;        // bajty przesłane w całym elemencie
  qint64 Total = 0;
  int FilesDone = 0;
  int FilesTotal = 0;
  QString File;           // aktualny plik (ścieżka źródłowa)
  qint64 FileDone = 0;
  qint64 FileSize = 0;
};
Q_DECLARE_METATYPE(TransferProgress)

// Pozycja planu przesyłania (katalog albo plik; część pliku przy pobieraniu wieloma połączeniami)
struct TransferFile
{
  QString Src, Dst;
  bool Dir = false;
  qint64 Size = 0;
  qint64 MTime = 0;
  quint32 Mode = 0;
  int Part = -1;            // numer części (-1 = cały plik)
  qint64 PartOffset = 0;
  qint64 PartSize = -1;     // -1 = do końca pliku
};

// Jedna pozycja kolejki przesyłana kilkoma połączeniami (TParallelOperation): pierwsze połączenie
// planuje i zakłada katalogi, potem wszystkie biorą kolejne pliki ze wspólnej listy
class ParallelOperation
{
public:
  QMutex Mutex;
  QWaitCondition AllDone;
  QMutex PromptMutex;              // pytania o nadpisanie po kolei, wspólne "na wszystkie"
  bool Ready = false;
  std::atomic<bool> Canceled{false};
  std::atomic<bool> Yield{false};  // inne pozycje kolejki czekają – połączenia pomocnicze kończą
  QVector<TransferFile> Files;
  int Next = 0;
  int Active = 0;
  int OverwriteAll = 0;
  QStringList Skipped;
  QSet<QString> NotMoved;
  // Pobieranie jednego pliku w częściach: gotowe części łączone w pliku docelowym
  QString PartTarget;
  QVector<bool> PartsDone;
};
using ParallelOperationPtr = std::shared_ptr<ParallelOperation>;
Q_DECLARE_METATYPE(ParallelOperationPtr)

class RemoteFileSystem : public FileSystem
{
  Q_OBJECT
public:
  explicit RemoteFileSystem(QWidget * dialogParent, QObject * parent = nullptr);
  ~RemoteFileSystem() override;

  void open(const SessionData & data);
  void close();

  bool isLocal() const override { return false; }
  QString homeDirectory() const override { return FHome; }
  void list(const QString & path) override;
  int remove(const QStringList & paths) override;
  int rename(const QString & from, const QString & to) override;
  int createDirectory(const QString & path, int mode) override;
  int createLink(const QString & link, const QString & target, bool hard) override;
  // TTerminal::UploadPublicKey (tylko SFTP); wynik sygnałem publicKeyInstalled, postęp sygnałem progress
  int uploadPublicKey(const QString & line, const QString & comment);
  void requestThumbnails(const QString & dir, const QStringList & names, int size) override;
  void cancelThumbnails() override;
  int lockFiles(const QStringList & paths, bool lock);   // WebDAV; wynik sygnałem operationFinished
  // Duplikowanie/przenoszenie na serwerze (Shift+F5/F6); wynik sygnałem operationFinished
  int remoteTransfer(const QStringList & sources, const QString & targetDir, const QString & mask, bool move);
  int changeMode(const QStringList & paths, quint32 setBits, quint32 clearBits, bool recursive,
                 bool addXToDirectories, const QString & owner = QString(), const QString & group = QString()) override;
  bool canChangeOwner() const override { return FProtocolName.startsWith("SFTP") || FProtocolName == "SCP"; }
  QStringList userGroups() override;
  int calculateSize(const QStringList & paths) override;

  const SessionData & session() const { return FSession; }
  QString protocolName() const { return FProtocolName; }
  const SessionInfo & sessionInfo() const { return FInfo; }   // po otwarciu (okno informacji o serwerze)
  int checkSpace(const QString & path);                         // wynik sygnałem spaceChecked
  bool isEncrypted() const { return FEncrypted; }

  // Przesyłanie (upload = lokalne -> zdalne). Zwraca identyfikator; postęp i wynik sygnałami.
  int transfer(bool upload, const QStringList & sources, const QString & targetDir, bool move = false,
               bool noConfirm = false, const CopyParam & params = CopyParam(), const ParallelOperationPtr & parallel = {});
  // Połączenie pomocnicze pozycji przesyłanej równolegle: kolejne pliki ze wspólnej listy
  int transferParallel(const ParallelOperationPtr & parallel, bool upload, bool move, const CopyParam & params);
  void cancelTransfer(int id);   // także anulowanie porównania (synchronizeCollect)
  // Kolejka: wstrzymanie/wznowienie bieżącego transferu i limit prędkości w trakcie (B/s, -1 = z ustawień)
  void pauseTransfer(bool pause);
  void setSpeedLimit(int cps);
  // Synchronizacja: porównanie (wynik sygnałem syncCollected) i wykonanie (jak transfer)
  int synchronizeCollect(const SyncParams & params, const QString & localDir, const QString & remoteDir);
  int synchronizeExecute(const QVector<SyncItem> & items, bool timestamp, const CopyParam & params = CopyParam());
  // Wyszukiwanie plików (Alt+F7); wyniki sygnałami findingIn/filesFound/findFinished, przerwanie cancelTransfer
  int findFiles(const QString & directory, const QString & mask);
  // Polecenie (konsola, polecenia własne): wyjście sygnałem commandOutput, koniec commandFinished
  // (katalog po poleceniu); przerwanie cancelTransfer
  int runCommand(const RemoteCommandJob & job);
  bool canExecute() const { return FCanExecute; }
  bool canAppend() const { return FProtocolName.startsWith("SFTP"); }   // put -append (RemoteBackend::canAppend)

  // Pytania połączeń kolejki bez automatycznego wyskakiwania (QueueAutoPopup): przed pytaniem wątek
  // roboczy pyta handler (rodzaj: 1 pytanie, 2 błąd, 3 monit); true = czeka na releaseUserAction()
  enum UserActionKind { NoUserAction = 0, UserQuery = 1, UserError = 2, UserPrompt = 3 };
  // Zawieszone połączenie (TSecureShell::TimeoutPrompt): przerwanie gniazda – transfer kończy się
  // utratą połączenia, a SessionReopenAuto łączy ponownie i wznawia
  void abortStalledConnection();
  void setUserActionHandler(const std::function<bool(int kind)> & handler) { FUserActionHandler = handler; }
  Q_INVOKABLE bool beginUserAction(int kind)
  {
    FUserActionWaiting = FUserActionHandler && FUserActionHandler(kind);
    return FUserActionWaiting;
  }
  void waitUserAction() { FUserActionSem.acquire(); }   // wątek roboczy
  void releaseUserAction() { FUserActionWaiting = false; FUserActionSem.release(); }

  // Pytania do użytkownika, wywoływane z wątku roboczego (BlockingQueuedConnection)
  Q_INVOKABLE int askHostKey(const QString & host, const QString & keyType, const QString & fingerprint,
                             bool changed);
  Q_INVOKABLE int askCertificate(const QString & siteKey, const QString & details, const QString & fingerprints);
  Q_INVOKABLE int askResume(const QString & fileName, bool partialBigger);
  Q_INVOKABLE QString askPassword(const QString & title, const QString & prompt, bool echo);
  // 0 = Yes, 1 = Yes to All, 2 = No, 3 = No to All, 4 = Cancel
  Q_INVOKABLE int askOverwrite(const QString & fileName, bool remoteTarget, qint64 newSize,
                               const QDateTime & newTime, qint64 oldSize, const QDateTime & oldTime);
  // 0 = Abort, 1 = Retry, 2 = Skip, 3 = Skip All
  Q_INVOKABLE int askError(const QString & message);
  // Baner serwera (TTerminal::DisplayBanner): false = połączenie przerwane
  Q_INVOKABLE bool showBanner(const QString & sessionKey, const QString & banner);

  // Pytania bez okien (tryb skryptowy/konsola): ustawione funkcje zastępują okna dialogowe
  struct Prompter
  {
    std::function<int(const QString & info, const QString & fingerprint, bool changed)> HostKey;
    std::function<int(const QString & details, const QString & fingerprints)> Certificate;
    std::function<int(const QString & fileName, bool partialBigger)> Resume;
    std::function<QString(const QString & title, const QString & prompt, bool echo)> Password;
    std::function<int(const QString & fileName, bool remoteTarget)> Overwrite;
    std::function<int(const QString & message)> Error;
    std::function<bool(const QString & banner, bool & neverShowAgain)> Banner;   // false = przerwij
  };
  void setPrompter(const Prompter & p) { FPrompter = p; }

signals:
  void parallelReady(int transferId);   // plan gotowy – można dołączyć połączenia pomocnicze
  void progress(const QString & message);
  void publicKeyInstalled(int id, const QString & result, const QString & error);
  void opened(const QString & home);
  void openFailed(const QString & message);
  void connectionLost(const QString & message);
  void transferProgress(const TransferProgress & progress);
  // error pusty = sukces; canceled = przerwane przez użytkownika
  void transferFinished(int id, const QString & error, bool canceled);
  void syncCollected(int id, const QVector<SyncItem> & items, const QString & error, bool canceled);
  void findingIn(int id, const QString & directory);
  void filesFound(int id, const QString & directory, const QVector<RemoteEntry> & entries);
  void findFinished(int id, const QString & error, bool canceled);
  void commandOutput(int id, const QString & command, const QString & output);
  void commandFinished(int id, const QString & directory, const QString & error);
  void spaceChecked(int id, const SpaceAvailable & space, const QString & error);

private:
  void onListed(const QString & path, const QVector<RemoteEntry> & entries);

  QWidget * FDialogParent;
  QThread * FThread;
  RemoteWorker * FWorker;
public:
  // Dziennik sesji dla tego połączenia (przed open); prefix np. "[Background 1] "
  void setLog(const std::shared_ptr<SessionLog> & log, const QString & prefix);
private:
  SessionData FSession;
  QString FHome;
  QString FProtocolName;
  SessionInfo FInfo;
  bool FEncrypted = true;
  bool FCanExecute = false;
  std::function<bool(int kind)> FUserActionHandler;
  int FActiveTransfers = 0;          // transfery w toku (pilnowane przez FStallTimer)
  QTimer * FStallTimer = nullptr;
  bool FStallPrompt = false;
  bool FUserActionWaiting = false;
  void checkStall();
  QSemaphore FUserActionSem;
  Prompter FPrompter;
  int FNextTransferId = 1;
};
