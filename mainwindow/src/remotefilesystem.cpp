// SPDX-License-Identifier: GPL-3.0-or-later
// Wspólna logika sesji zdalnej (odpowiednik TTerminal z rdzenia WinSCP): przesyłanie,
// synchronizacja, operacje na plikach i pytania do użytkownika. Protokół (SFTP, SCP, FTP)
// jest za interfejsem RemoteBackend. Cała praca w osobnym wątku (RemoteWorker).
#include "remotefilesystem.h"
#include "backend.h"
#include "config.h"
#include "mainwindow.h"
#include "sync.h"
#include "filemasks.h"
#include "customcommand.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QTime>
#include <QApplication>
#include <QTimer>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <sys/stat.h>
#include <sys/socket.h>
#include <fcntl.h>
#include <QSet>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QClipboard>
#include <QGuiApplication>
#include "msgdlg.h"
#include <QPushButton>
#include <QThread>
#include <atomic>
#include <cstdio>
#include <functional>

std::unique_ptr<RemoteBackend> createSftpBackend();
std::unique_ptr<RemoteBackend> createScpBackend();
std::unique_ptr<RemoteBackend> createFtpBackend();
std::unique_ptr<RemoteBackend> createWebDavBackend();
std::unique_ptr<RemoteBackend> createS3Backend();

std::unique_ptr<RemoteBackend> RemoteBackend::create(int fsProtocol)
{
  switch (fsProtocol)
  {
    case fsSCPonly: return createScpBackend();
    case fsFTP: return createFtpBackend();
    case fsWebDAV: return createWebDavBackend();
    case fsS3: return createS3Backend();
    default: return createSftpBackend();
  }
}

// ---------------------------------------------------------------------------
class RemoteWorker : public QObject
{
  Q_OBJECT
public:
  explicit RemoteWorker(RemoteFileSystem * ui) : FUi(ui) {}
  ~RemoteWorker() override { doClose(); }

public slots:
  void open(const SessionData & data);
  void list(const QString & path);
  void close() { doClose(); }
  void transfer(int id, bool upload, const QStringList & sources, const QString & targetDir, bool move,
                bool noConfirm, const CopyParam & params, const ParallelOperationPtr & parallel);
  void transferParallel(int id, const ParallelOperationPtr & parallel, bool upload, bool move, const CopyParam & params);
  void remove(int id, const QStringList & paths);
  void rename(int id, const QString & from, const QString & to);
  void mkdir(int id, const QString & path, int mode);
  void createLink(int id, const QString & link, const QString & target, bool hard);
  void uploadPublicKey(int id, const QString & line, const QString & comment);
  void thumbnails(int generation, const QString & dir, const QStringList & names, int size);
  void lockFiles(int id, const QStringList & paths, bool lock);
  void remoteTransfer(int id, const QStringList & sources, const QString & targetDir, const QString & mask, bool move);
  void chmod(int id, const QStringList & paths, quint32 setBits, quint32 clearBits, bool recursive, bool addX,
             const QString & owner, const QString & group);
  QStringList userGroups() { return connected() ? FB->userGroups() : QStringList(); }
  void calcSize(int id, const QStringList & paths);
  void syncCollect(int id, const SyncParams & params, const QString & localDir, const QString & remoteDir);
  void syncExecute(int id, const QVector<SyncItem> & items, bool timestamp, const CopyParam & params);
  void findFiles(int id, const QString & directory, const QString & mask);
  void runCommand(int id, const RemoteCommandJob & job);
  void spaceAvailable(int id, const QString & path);

public:
  std::atomic<int> FCancelId{0};   // ustawiane bezpośrednio z wątku GUI
  std::atomic<int> FThumbGeneration{0};   // miniatury: nowe żądanie z GUI przerywa poprzednie
  std::atomic<bool> FPaused{false};      // kolejka: wstrzymany element (QueueItemPauseAction)
  std::atomic<int> FCpsOverride{-1};     // kolejka: limit prędkości zmieniony w trakcie (B/s, -1 = z ustawień)
  // Wykrywanie zawieszonego połączenia: czas ostatnich danych (ms od epoki) i gniazdo do przerwania
  std::atomic<qint64> FLastActivity{0};
  QMutex FSocketMutex;
  int FSocketFd = -1;
  void touch() { FLastActivity.store(QDateTime::currentMSecsSinceEpoch()); }
  void setSocket()
  {
    QMutexLocker lock(&FSocketMutex);
    FSocketFd = FB ? FB->socketDescriptor() : -1;
  }
  bool abortSocket()   // wątek GUI
  {
    QMutexLocker lock(&FSocketMutex);
    if (FSocketFd < 0)
      return false;
    ::shutdown(FSocketFd, SHUT_RDWR);
    return true;
  }

signals:
  void progress(const QString & message);
  void opened(const QString & home, const QString & protocolName, bool encrypted, bool canExecute);
  void sessionInfo(const SessionInfo & info);
  void spaceChecked(int id, const SpaceAvailable & space, const QString & error);
  void openFailed(const QString & message);
  void listed(const QString & path, const QVector<RemoteEntry> & entries);
  void failed(const QString & path, const QString & message);
  void connectionLost(const QString & message);
  void transferProgress(const TransferProgress & progress);
  void transferFinished(int id, const QString & error, bool canceled);
  void parallelReady(int id);
  void operationFinished(int id, const QString & error);
  void sizeCalculated(int id, qint64 bytes, int files, int directories);
  void syncCollected(int id, const QVector<SyncItem> & items, const QString & error, bool canceled);
  void findingIn(int id, const QString & directory);
  void filesFound(int id, const QString & directory, const QVector<RemoteEntry> & entries);
  void findFinished(int id, const QString & error, bool canceled);
  void commandOutput(int id, const QString & command, const QString & output);
  void commandFinished(int id, const QString & directory, const QString & error);
  void publicKeyInstalled(int id, const QString & result, const QString & error);
  void thumbnailReady(int generation, const QString & dir, const QString & name, const QImage & image);

private:
  using PlanItem = TransferFile;
  ParallelOperationPtr FPar;   // bieżąca pozycja przesyłana równolegle (albo pusta)
  // Jedna pozycja planu z ponawianiem: 0 = dalej, 1 = przerwano, 2 = utracone połączenie (error)
  int processItem(const PlanItem & item, bool upload, bool move, QStringList & skipped, QSet<QString> & notMoved,
                  QString & fatal);
  void runParallel(bool upload, bool move, bool helper);
  enum Result { Ok, Skipped, Canceled, Failed };
  enum OpResult { OpOk, OpSkip, OpAbort };

  bool connected() const { return FB && FB->isConnected(); }
  QString errorText(const QString & what, const QString & path) const
  {
    return what.arg(path) + "\n\n" + (FB ? FB->lastError() : QString());
  }
  bool planUpload(const QString & src, const QString & dstDir, QVector<PlanItem> & plan, int depth);
  bool planDownload(const QString & src, const QString & dstDir, QVector<PlanItem> & plan, int depth);
  Result uploadFile(const PlanItem & item, QString & error);
  Result downloadFile(const PlanItem & item, QString & error);
  Result transferItem(const PlanItem & item, bool upload, QString & error);
  bool confirmOverwrite(const PlanItem & item, bool remoteTarget, qint64 oldSize, qint64 oldMTime, bool & cancel);
  int reportError(const QString & message);
  void userAction(int kind);   // QueueAutoPopup: czekanie, aż użytkownik zechce zobaczyć pytanie
  void reportProgress(bool force = false);
  bool canceled() const { return FCancelId.load() == FTransferId || (FPar && FPar->Canceled.load()); }
  OpResult withRetry(const std::function<bool()> & op, const QString & what, const QString & path);
  OpResult removeRecursive(const QString & path, int depth);
  OpResult chmodRecursive(const QString & path, quint32 setBits, quint32 clearBits, bool recursive, bool addX, int depth);
  QString FChownOwner, FChownGroup;   // zmiana właściciela/grupy razem z uprawnieniami
  void sizeRecursive(const QString & path, qint64 & bytes, int & files, int & dirs, int depth);
  bool listRemoteForSync(const QString & dir, QVector<SyncFileInfo> & out, QString & error);
  void startOperation(int id);
  bool throttle(qint64 delta);   // CPSLimit; false = przerwano
  // Istniejący .filepart: 0 = anuluj, 1 = wznów, 2 = zacznij od nowa (SFTPConfirmResume)
  int confirmResume(const QString & fileName, bool partialBigger);
  static void removeEmptyDirectories(QVector<PlanItem> & plan);
  bool applyTimeAndRights(const PlanItem & item, bool upload, QString & error);
  void preserveDirectoryTimes(const QVector<PlanItem> & plan, bool upload);
  void doClose()
  {
    {
      QMutexLocker lock(&FSocketMutex);
      FSocketFd = -1;
    }
    if (FB) FB->close();
    FB.reset();
  }

  RemoteFileSystem * FUi;
  std::unique_ptr<RemoteBackend> FB;
  SessionData FData;                    // do ponownego połączenia (SessionReopenAuto)
  RemoteBackend::Callbacks FCallbacks;
  bool reconnect();
  int FTransferId = 0;
  int FOverwriteAll = 0;   // 0 pytaj, 1 nadpisuj wszystko, 2 pomijaj wszystko
  bool FSkipAllErrors = false;
  QStringList FSkipped;
  TransferProgress FProgress;
  QElapsedTimer FProgressTimer;
  CopyParam FParams;               // ustawienia transferu bieżącej operacji
  QElapsedTimer FThrottleTimer;
  qint64 FThrottleBytes = 0;
  int FEOLType = 0;                // EOLType strony: 0 LF, 1 CRLF (tryb tekstowy)
  int FProtocol = fsSFTP;
public:
  Log::Channel FLogChannel;        // ustawiany z wątku GUI przed open(); kanał wątku ustawia open()
};

void RemoteWorker::open(const SessionData & d)
{
  Log::setChannel(FLogChannel);
  FEOLType = d.optionInt("EOLType", 0);
  FProtocol = d.Protocol;
  doClose();
  FB = RemoteBackend::create(d.Protocol);
  if (!FB)
  {
    emit openFailed(tr("This protocol is not available: the program was built without libcurl."));
    return;
  }
  RemoteBackend::Callbacks cb;
  cb.Progress = [this](const QString & m) { emit progress(m); };
  cb.HostKey = [this](const QString & host, const QString & type, const QString & fp, bool changed) {
    userAction(RemoteFileSystem::UserQuery);
    int answer = 0;
    QMetaObject::invokeMethod(FUi, "askHostKey", Qt::BlockingQueuedConnection, qReturnArg(answer), host, type, fp,
                              changed);
    return answer;
  };
  cb.Certificate = [this](const QString & siteKey, const QString & details, const QString & fingerprints) {
    userAction(RemoteFileSystem::UserQuery);
    int answer = 0;
    QMetaObject::invokeMethod(FUi, "askCertificate", Qt::BlockingQueuedConnection, qReturnArg(answer), siteKey,
                              details, fingerprints);
    return answer;
  };
  cb.Banner = [this, key = d.sessionName()](const QString & banner) {
    // Zamknięcie okna łączenia przy banerze przerywa połączenie po stronie okna głównego (sygnał aborted)
    bool ok = true;
    QMetaObject::invokeMethod(FUi, "showBanner", Qt::BlockingQueuedConnection, qReturnArg(ok), key, banner);
  };
  cb.Ask = [this](const QString & title, const QString & prompt, bool echo) {
    userAction(RemoteFileSystem::UserPrompt);
    QString answer;
    QMetaObject::invokeMethod(FUi, "askPassword", Qt::BlockingQueuedConnection, qReturnArg(answer), title, prompt,
                              echo);
    return answer;
  };
  FData = d;
  FCallbacks = cb;
  QString error;
  if (!FB->open(d, cb, error))
  {
    doClose();
    if (d.Protocol == fsFTP || d.Protocol == fsWebDAV || d.Protocol == fsS3)
      Log::exception(error);   // SSH loguje błąd połączenia samo (z komunikatem libssh)
    emit openFailed(error);
    return;
  }
  setSocket();
  emit opened(FB->homeDirectory(), FB->protocolName(), FB->isEncrypted(), FB->canExecute());
  emit sessionInfo(FB->sessionInfo());
}

// Okno informacji o serwerze: "Sprawdź miejsce" (TTerminal::SpaceAvailable)
void RemoteWorker::spaceAvailable(int id, const QString & path)
{
  SpaceAvailable s;
  const bool ok = FB && FB->spaceAvailable(path, s);
  emit spaceChecked(id, s, ok ? QString() : (FB ? FB->lastError() : tr("Not connected.")));
}

void RemoteWorker::list(const QString & path)
{
  if (!FB)
  {
    emit failed(path, tr("Not connected."));
    return;
  }
  Log::message(QString("Listing directory \"%1\".").arg(path));
  QVector<RemoteEntry> out;
  if (!FB->list(path, out))
  {
    Log::exception(errorText(tr("Error listing directory '%1'."), path));
    if (!connected())
    {
      emit connectionLost(tr("Connection has been unexpectedly closed."));
      return;
    }
    // Jak WinSCP: "Error listing directory '...'." + przyczyna
    emit failed(path, errorText(tr("Error listing directory '%1'."), path));
    return;
  }
  emit listed(path, out);
}

// TTerminal::Reopen przy SessionReopenAuto: zerwane połączenie w trakcie przesyłania jest
// odnawiane po SessionReopenAuto ms, próby przez SessionReopenTimeout ms (0 = bez limitu)
bool RemoteWorker::reconnect()
{
  const int delay = config().SessionReopenAuto;
  if (delay <= 0 || FData.HostName.isEmpty())
    return false;
  const int timeout = config().SessionReopenTimeout;
  QElapsedTimer total;
  total.start();
  for (int attempt = 1;; ++attempt)
  {
    Log::message(QString("Connection was lost, reconnecting in %1 s (attempt %2).").arg(delay / 1000).arg(attempt));
    emit progress(tr("Connection has been lost, reconnecting..."));
    for (int waited = 0; waited < delay; waited += 100)
    {
      if (canceled())
        return false;
      touch();
      QThread::msleep(100);
    }
    doClose();
    FB = RemoteBackend::create(FData.Protocol);
    QString error;
    touch();
    const bool ok = FB && FB->open(FData, FCallbacks, error);
    touch();
    if (ok)
    {
      setSocket();
      Log::message("Reconnected.");
      FB->beginOperation();
      return true;
    }
    Log::message(QString("Reconnect failed: %1").arg(error));
    if (timeout > 0 && total.elapsed() >= timeout)
      return false;
  }
}

// ---------------------------------------------------------------------------
// Przesyłanie plików. Zachowanie jak domyślne TCopyParamType w WinSCP:
// tryb binarny, zachowanie czasu modyfikacji, pliki > ResumeThreshold przez "<nazwa>.filepart"
// (ResumeSupport = rsSmart), potem zmiana nazwy.
// Akcja dziennika XML (TSessionActionRecord)
static void logAction(const QString & name, const QList<QPair<QString, QString>> & params, bool ok,
                      const QString & error = QString())
{
  SessionLog::Action a;
  a.Name = name;
  a.Parameters = params;
  a.Success = ok;
  a.Error = error;
  Log::action(a);
}

void RemoteWorker::userAction(int kind)
{
  bool wait = false;
  QMetaObject::invokeMethod(FUi, "beginUserAction", Qt::BlockingQueuedConnection, qReturnArg(wait), kind);
  if (wait)
    FUi->waitUserAction();
}

int RemoteWorker::reportError(const QString & message)
{
  Log::exception(message);
  // Kontynuuj po błędzie (ContinueOnError): błąd w dzienniku, plik pominięty bez pytania
  if (FSkipAllErrors || config().ContinueOnError)
    return 2;
  userAction(RemoteFileSystem::UserError);
  int answer = 0;
  QMetaObject::invokeMethod(FUi, "askError", Qt::BlockingQueuedConnection, qReturnArg(answer), message);
  if (answer == 3)
  {
    FSkipAllErrors = true;
    answer = 2;
  }
  return answer;
}

void RemoteWorker::reportProgress(bool force)
{
  if (!force && FProgressTimer.isValid() && FProgressTimer.elapsed() < 150)
    return;
  FProgressTimer.restart();
  emit transferProgress(FProgress);
}

bool RemoteWorker::confirmOverwrite(const PlanItem & item, bool remoteTarget, qint64 oldSize, qint64 oldMTime,
                                    bool & cancel)
{
  // Równolegle: pytania po kolei, odpowiedź "na wszystkie" wspólna dla wszystkich połączeń
  std::unique_ptr<QMutexLocker<QMutex>> serial;
  if (FPar)
  {
    serial = std::make_unique<QMutexLocker<QMutex>>(&FPar->PromptMutex);
    if (FPar->OverwriteAll)
      FOverwriteAll = FPar->OverwriteAll;
  }
  if (FOverwriteAll == 1) return true;
  if (FOverwriteAll == 2) return false;
  if (canceled()) { cancel = true; return false; }
  userAction(RemoteFileSystem::UserQuery);
  int answer = 4;
  QMetaObject::invokeMethod(FUi, "askOverwrite", Qt::BlockingQueuedConnection, qReturnArg(answer),
                            item.Dst, remoteTarget, item.Size, QDateTime::fromSecsSinceEpoch(item.MTime),
                            oldSize, QDateTime::fromSecsSinceEpoch(oldMTime));
  switch (answer)
  {
    case 0: return true;
    case 1: FOverwriteAll = 1; if (FPar) FPar->OverwriteAll = 1; return true;
    case 2: return false;
    case 3: FOverwriteAll = 2; if (FPar) FPar->OverwriteAll = 2; return false;
    default: cancel = true; return false;
  }
}

bool RemoteWorker::planUpload(const QString & src, const QString & dstDir, QVector<PlanItem> & plan, int depth)
{
  const QFileInfo fi(src);
  if (!fi.exists())
    return true;  // np. zerwane dowiązanie – pomijamy jak WinSCP
  // Maska plików i ukryte pliki (TCopyParamType::AllowTransfer), zmiana wielkości liter nazwy
  if (!FParams.allowTransfer(fi.fileName(), fi.isDir(), fi.absolutePath(), fi.isDir() ? 0 : fi.size(),
                             fi.lastModified().toSecsSinceEpoch(), fi.fileName().startsWith('.')))
    return true;
  PlanItem item;
  item.Src = src;
  item.Dst = FileSystem::join(dstDir, FParams.changeCase(depth == 0 ? FParams.applyOperationMask(fi.fileName()) : fi.fileName()));
  item.MTime = fi.lastModified().toSecsSinceEpoch();
  if (fi.isDir())
  {
    item.Dir = true;
    plan.append(item);
    if (depth > 64)
      return true;
    const auto children = QDir(src).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                                                  QDir::Name);
    for (const QFileInfo & c : children)
      planUpload(c.absoluteFilePath(), item.Dst, plan, depth + 1);
    return true;
  }
  item.Size = fi.size();
  plan.append(item);
  return true;
}

bool RemoteWorker::planDownload(const QString & src, const QString & dstDir, QVector<PlanItem> & plan, int depth)
{
  RemoteStat st;
  const QString name = src.mid(src.lastIndexOf('/') + 1);
  if (!FB->stat(src, st))
  {
    // zerwane dowiązanie / pętla / brak dostępu – zapytaj jak WinSCP
    const int answer = reportError(errorText(tr("Cannot get attributes of '%1'."), src));
    if (answer == 0) return false;
    if (answer == 1) return planDownload(src, dstDir, plan, depth);
    FSkipped << src;
    return true;
  }
  if (!FParams.allowTransfer(name, st.IsDir, FileSystem::parentOf(src), st.IsDir ? 0 : st.Size, st.MTime,
                             name.startsWith('.')))
    return true;
  PlanItem item;
  item.Src = src;
  item.Dst = QDir(dstDir).filePath(FParams.changeCase(depth == 0 ? FParams.applyOperationMask(name) : name));
  item.MTime = st.MTime;
  item.Size = st.IsDir ? 0 : st.Size;
  item.Dir = st.IsDir;
  item.Mode = st.Mode;
  plan.append(item);
  if (!st.IsDir || depth > 64)
    return true;
  QVector<RemoteEntry> children;
  if (!FB->list(src, children))
  {
    const int answer = reportError(errorText(tr("Error listing directory '%1'."), src));
    if (answer == 1)
    {
      plan.removeLast();
      return planDownload(src, dstDir, plan, depth);
    }
    FSkipped << src;
    return answer != 0;
  }
  QStringList names;
  for (const RemoteEntry & c : children)
    names << c.Name;
  names.sort();
  for (const QString & n : names)
    if (!planDownload(FileSystem::join(src, n), item.Dst, plan, depth + 1))
      return false;
  return true;
}

namespace {

// Tryb tekstowy (TFileBuffer::Convert): końce linii, znacznik BOM, znak Ctrl-Z na końcu.
// toCrlf – wysyłanie na serwer z końcami CR/LF, fromCrlf – pobieranie z takiego serwera.
bool convertText(const QString & from, const QString & to, bool toCrlf, bool fromCrlf, bool removeBom, bool removeCtrlZ)
{
  QFile in(from), out(to);
  if (!in.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return false;
  QByteArray d = in.readAll();
  if (removeBom && d.startsWith("\xEF\xBB\xBF"))
    d.remove(0, 3);
  if (removeCtrlZ && d.endsWith('\x1A'))
    d.chop(1);
  if (fromCrlf || toCrlf)
    d.replace("\r\n", "\n");
  if (toCrlf)
    d.replace("\n", "\r\n");
  return out.write(d) == d.size();
}

bool setLocalTime(const QString & path, qint64 mtime)
{
  const timespec times[2] = {{0, UTIME_OMIT}, {time_t(mtime), 0}};
  return utimensat(AT_FDCWD, QFile::encodeName(path).constData(), times, 0) == 0;
}

QString baseName(const QString & path) { return path.mid(path.lastIndexOf('/') + 1); }

} // namespace

int RemoteWorker::confirmResume(const QString & fileName, bool partialBigger)
{
  // Bez potwierdzania wznawiania (ConfirmResume): wznów, a większy plik częściowy – od nowa
  if (!config().ConfirmResume)
    return partialBigger ? 2 : 1;
  // Bez potwierdzeń (np. odsyłanie edytowanego pliku, synchronizacja): wznów, gdy się da
  if (FOverwriteAll == 1)
    return partialBigger ? 2 : 1;
  userAction(RemoteFileSystem::UserQuery);
  int answer = 0;
  QMetaObject::invokeMethod(FUi, "askResume", Qt::BlockingQueuedConnection, qReturnArg(answer), fileName, partialBigger);
  return answer;
}

bool RemoteWorker::throttle(qint64 delta)
{
  touch();   // dane płyną – połączenie nie jest zawieszone
  // Wstrzymany element kolejki: wątek czeka (połączenie zostaje otwarte), średnia prędkość od nowa
  auto waitWhilePaused = [this] {
    while (FPaused.load() && !canceled())
      QThread::msleep(100);
    FThrottleTimer.invalidate();
    FThrottleBytes = 0;
    return !canceled();
  };
  if (FPaused.load())
    return waitWhilePaused();
  const int forced = FCpsOverride.load();
  const qint64 limit = forced >= 0 ? forced : qint64(FParams.CPSLimit);
  if (limit == 0)
    return true;
  if (!FThrottleTimer.isValid())
    FThrottleTimer.start();
  FThrottleBytes += delta;
  // Czekaj, aż średnia prędkość od początku operacji spadnie do limitu
  for (;;)
  {
    const qint64 due = FThrottleBytes * 1000 / limit;
    const qint64 wait = due - FThrottleTimer.elapsed();
    if (wait <= 0)
      return true;
    if (canceled())
      return false;
    if (FPaused.load())
      return waitWhilePaused();
    QThread::msleep(ulong(qMin<qint64>(wait, 100)));
  }
}

// Uprawnienia i czas po przesłaniu pliku (TTerminal: PreserveRights / PreserveTime / IgnorePermErrors)
bool RemoteWorker::applyTimeAndRights(const PlanItem & item, bool upload, QString & error)
{
  bool ok = true;
  if (upload)
  {
    const bool canChmod = FProtocol != fsWebDAV && FProtocol != fsS3;
    if (FParams.PreserveRights && canChmod)
      ok = FB->chmod(item.Dst, FParams.Rights) && ok;
    if (FParams.PreserveTime)
      ok = FB->setModificationTime(item.Dst, item.MTime) && ok;
  }
  else
  {
    if (FParams.PreserveTime)
      ok = setLocalTime(item.Dst, item.MTime) && ok;
    // Zachowaj "tylko do odczytu": plik zdalny bez prawa zapisu właściciela
    if (FParams.PreserveReadOnly && item.Mode && !(item.Mode & 0200))
    {
      QFile f(item.Dst);
      ok = f.setPermissions(f.permissions() & ~(QFileDevice::WriteOwner | QFileDevice::WriteGroup |
                                                QFileDevice::WriteOther | QFileDevice::WriteUser)) && ok;
    }
  }
  if (ok || FParams.IgnorePermErrors)
    return true;
  error = tr("Upload of file '%1' was successful, but error occurred while setting the permissions and/or timestamp.\n\n"
             "If the problem persists, turn off setting permissions or preserving timestamp. Alternatively you can turn "
             "on 'Ignore permission errors' option.").arg(baseName(item.Dst));
  if (upload && FB)
    error += "\n\n" + FB->lastError();
  return false;
}

// Czas katalogów po przesłaniu zawartości (PreserveTimeDirs), od najgłębszych
void RemoteWorker::preserveDirectoryTimes(const QVector<PlanItem> & plan, bool upload)
{
  if (!FParams.PreserveTime || !FParams.PreserveTimeDirs)
    return;
  for (int i = int(plan.size()) - 1; i >= 0; --i)
    if (plan[i].Dir)
    {
      if (upload) FB->setModificationTime(plan[i].Dst, plan[i].MTime);
      else setLocalTime(plan[i].Dst, plan[i].MTime);
    }
}

// ExcludeEmptyDirectories: katalogi, w których (także głębiej) nie ma żadnego pliku do przesłania
void RemoteWorker::removeEmptyDirectories(QVector<PlanItem> & plan)
{
  QSet<QString> used;
  for (const PlanItem & p : std::as_const(plan))
    if (!p.Dir)
    {
      QString d = p.Src.left(p.Src.lastIndexOf('/'));
      while (!d.isEmpty() && !used.contains(d))
      {
        used.insert(d);
        d = d.left(qMax(0, int(d.lastIndexOf('/'))));
      }
    }
  plan.erase(std::remove_if(plan.begin(), plan.end(), [&](const PlanItem & p) { return p.Dir && !used.contains(p.Src); }),
             plan.end());
}

RemoteWorker::Result RemoteWorker::uploadFile(const PlanItem & item, QString & error)
{
  if (FParams.Append)
  {
    // put -append: bez potwierdzeń nadpisania, bez .filepart i konwersji końców linii
    const quint32 mode = FParams.PreserveRights ? FParams.Rights : 0644;
    const auto r = FB->canAppend()
      ? FB->append(item.Src, item.Dst, mode, [this](qint64 delta) {
          FProgress.FileDone += delta;
          FProgress.Done += delta;
          reportProgress();
          return throttle(delta) && !canceled();
        })
      : RemoteBackend::IoFailed;
    if (r == RemoteBackend::IoOk)
      return Ok;
    if (r == RemoteBackend::IoFailed)
      error = FB->canAppend() ? errorText(tr("Cannot create remote file '%1'."), item.Dst) : tr("Operation not supported.");
    return r == RemoteBackend::IoCanceled ? Canceled : Failed;
  }
  // Wznowienie: przy istniejącym .filepart pytanie o wznowienie zamiast o nadpisanie
  const bool resumable = item.Size > FParams.resumeThreshold() && FB->canResume(true) && !FParams.useAscii(baseName(item.Src));
  qint64 offset = 0;
  RemoteStat part;
  const bool hasPartial = resumable && FB->stat(item.Dst + ".filepart", part) && !part.IsDir;
  if (hasPartial)
  {
    const int answer = confirmResume(baseName(item.Dst), part.Size > item.Size);
    if (answer == 0)
      return Canceled;
    if (answer == 1 && part.Size <= item.Size)
      offset = part.Size;
    else
      FB->unlink(item.Dst + ".filepart");
  }
  RemoteStat old;
  if (!hasPartial && FB->stat(item.Dst, old))
  {
    if (FParams.NewerOnly)
    {
      // "Tylko nowe i zaktualizowane pliki": starszy albo ten sam – pomiń, nowszy – nadpisz bez pytania
      if (item.MTime <= old.MTime)
        return Skipped;
    }
    else
    {
      bool cancel = false;
      const bool ok = confirmOverwrite(item, true, old.Size, old.MTime, cancel);
      if (cancel) return Canceled;
      if (!ok) return Skipped;
    }
  }
  QString source = item.Src;
  qint64 size = item.Size;
  QTemporaryFile text;
  if (FParams.useAscii(baseName(item.Src)))
  {
    if (!text.open() || !convertText(item.Src, text.fileName(), FEOLType == 1, false, FParams.RemoveBOM, FParams.RemoveCtrlZ))
    {
      error = tr("Cannot open file '%1'.").arg(item.Src);
      return Failed;
    }
    source = text.fileName();
    size = QFileInfo(source).size();
    FProgress.Total += size - item.Size;
    FProgress.FileSize = size;
  }
  const QString tmpName = size > FParams.resumeThreshold() ? item.Dst + ".filepart" : item.Dst;
  const quint32 mode = FParams.PreserveRights ? FParams.Rights : 0644;
  FProgress.FileDone += offset;
  FProgress.Done += offset;
  const auto r = FB->upload(source, tmpName, size, mode, FParams.PreserveTime ? item.MTime : 0, [this](qint64 delta) {
    FProgress.FileDone += delta;
    FProgress.Done += delta;
    reportProgress();
    return throttle(delta) && !canceled();
  }, offset);
  if (r != RemoteBackend::IoOk)
  {
    if (r == RemoteBackend::IoFailed)
      error = errorText(tr("Cannot create remote file '%1'."), tmpName);
    // Częściowy .filepart zostaje do wznowienia (jak WinSCP przy ResumeAllowed)
    if (!(resumable && tmpName != item.Dst && FProgress.FileDone > 0))
      FB->unlink(tmpName);
    return r == RemoteBackend::IoCanceled ? Canceled : Failed;
  }
  if (tmpName != item.Dst && !FB->rename(tmpName, item.Dst))
  {
    // SFTP v3 nie nadpisuje przy rename – usuń stary plik i spróbuj ponownie
    FB->unlink(item.Dst);
    if (!FB->rename(tmpName, item.Dst))
    {
      error = errorText(tr("Cannot rename file '%1'."), tmpName);
      return Failed;
    }
  }
  return applyTimeAndRights(item, true, error) ? Ok : Failed;
}

RemoteWorker::Result RemoteWorker::downloadFile(const PlanItem & item, QString & error)
{
  const bool ascii = FParams.useAscii(baseName(item.Src));
  const bool resumable = item.Size > FParams.resumeThreshold() && FB->canResume(false) && !ascii;
  qint64 offset = 0;
  const QFileInfo partial(item.Dst + ".filepart");
  const bool hasPartial = resumable && partial.isFile();
  if (hasPartial)
  {
    const int answer = confirmResume(baseName(item.Dst), partial.size() > item.Size);
    if (answer == 0)
      return Canceled;
    if (answer == 1 && partial.size() <= item.Size)
      offset = partial.size();
    else
      QFile::remove(partial.filePath());
  }
  QFileInfo existing(item.Dst);
  if (!hasPartial && existing.exists())
  {
    if (FParams.NewerOnly)
    {
      if (item.MTime <= existing.lastModified().toSecsSinceEpoch())
        return Skipped;
    }
    else
    {
      bool cancel = false;
      const bool ok = confirmOverwrite(item, false, existing.size(), existing.lastModified().toSecsSinceEpoch(), cancel);
      if (cancel) return Canceled;
      if (!ok) return Skipped;
    }
  }
  const QString tmpName = item.Size > FParams.resumeThreshold() ? item.Dst + ".filepart" : item.Dst;
  // Tryb tekstowy: najpierw surowe dane obok, potem konwersja do pliku docelowego
  const QString rawName = ascii ? item.Dst + ".tuxscp-text" : tmpName;
  FProgress.FileDone += offset;
  FProgress.Done += offset;
  const auto r = FB->download(item.Src, rawName, item.Size, [this](qint64 delta) {
    FProgress.FileDone += delta;
    FProgress.Done += delta;
    reportProgress();
    return throttle(delta) && !canceled();
  }, offset);
  if (r != RemoteBackend::IoOk)
  {
    if (r == RemoteBackend::IoFailed)
      error = errorText(tr("Cannot open file '%1'."), item.Src);
    if (!(resumable && rawName != item.Dst && FProgress.FileDone > 0))
      QFile::remove(rawName);
    return r == RemoteBackend::IoCanceled ? Canceled : Failed;
  }
  if (ascii)
  {
    const bool ok = convertText(rawName, tmpName, false, FEOLType == 1, FParams.RemoveBOM, FParams.RemoveCtrlZ);
    QFile::remove(rawName);
    if (!ok)
    {
      error = tr("Cannot create file '%1'.").arg(tmpName);
      return Failed;
    }
  }
  if (tmpName != item.Dst)
  {
    QFile::remove(item.Dst);
    if (!QFile::rename(tmpName, item.Dst))
    {
      error = tr("Cannot rename file '%1'.").arg(tmpName);
      return Failed;
    }
  }
  return applyTimeAndRights(item, false, error) ? Ok : Failed;
}

// Jeden element planu (katalog albo plik) w danym kierunku
RemoteWorker::Result RemoteWorker::transferItem(const PlanItem & item, bool upload, QString & error)
{
  if (item.Part >= 0)
  {
    // Część pobieranego pliku (pobieranie wieloma połączeniami): do pliku "<cel>.<n>.filepart"
    Log::message(QString("Transferring part %1 of \"%2\" (%3 bytes from offset %4).")
                   .arg(item.Part).arg(item.Src).arg(item.PartSize).arg(item.PartOffset));
    FProgress.File = item.Src;
    const auto r = FB->downloadRange(item.Src, item.Dst, item.PartOffset, item.PartSize, [this](qint64 delta) {
      FProgress.FileDone += delta;
      FProgress.Done += delta;
      reportProgress();
      return throttle(delta) && !canceled();
    });
    if (r == RemoteBackend::IoOk)
      return Ok;
    if (r == RemoteBackend::IoFailed)
      error = errorText(tr("Cannot create file '%1'."), item.Dst);
    QFile::remove(item.Dst);
    return r == RemoteBackend::IoCanceled ? Canceled : Failed;
  }
  if (item.Dir)
  {
    if (upload)
    {
      // Uprawnienia katalogu: ustawione prawa z X tam, gdzie jest R (AddXToDirectories)
      quint32 dirMode = FParams.Rights;
      if (FParams.AddXToDirectories)
        dirMode |= (dirMode & 0444) >> 2;
      const bool canChmod = FProtocol != fsWebDAV && FProtocol != fsS3;
      Log::message(QString("Creating directory \"%1\".").arg(item.Dst));
      if (!FB->mkdir(item.Dst, FParams.PreserveRights && canChmod ? int(dirMode) : -1))
      {
        RemoteStat st;
        if (!(FB->stat(item.Dst, st) && st.IsDir))
        {
          error = errorText(tr("Cannot create remote directory '%1'."), item.Dst);
          return Failed;
        }
      }
    }
    else if (!QDir().mkpath(item.Dst))
    {
      error = tr("Cannot create directory '%1'.").arg(item.Dst);
      return Failed;
    }
    return Ok;
  }
  FProgress.File = item.Src;
  FProgress.FileDone = 0;
  FProgress.FileSize = item.Size;
  reportProgress(true);
  const qint64 before = FProgress.Done;
  Log::message(QString("Copying \"%1\" to %2 \"%3\"").arg(item.Src, upload ? "remote" : "local", item.Dst));
  const Result r = upload ? uploadFile(item, error) : downloadFile(item, error);
  if (r == Ok)
    Log::message(QString("Transfer done: '%1' => '%2' [%3]").arg(item.Src, item.Dst).arg(item.Size));
  else if (r == Skipped)
    Log::message(QString("File \"%1\" skipped.").arg(item.Src));
  if (r == Ok || r == Failed)
    logAction(upload ? "upload" : "download",
              {{"filename", item.Src}, {"destination", item.Dst}, {"size", QString::number(item.Size)}}, r == Ok, error);
  if (r != Ok)
    FProgress.Done = before;   // nieudany/pominięty plik nie liczy się do przesłanych
  return r;
}

void RemoteWorker::startOperation(int id)
{
  touch();
  if (FB) FB->beginOperation();
  FTransferId = id;
  FSkipAllErrors = false;
  FSkipped.clear();
  FProgress = TransferProgress();
  FProgress.Id = id;
  FProgressTimer.invalidate();
  FThrottleTimer.invalidate();
  FThrottleBytes = 0;
}

// Jedna pozycja planu z ponawianiem i obsługą błędów (Ponów/Pomiń/Przerwij, ponowne połączenie)
int RemoteWorker::processItem(const PlanItem & item, bool upload, bool move, QStringList & skipped,
                              QSet<QString> & notMoved, QString & fatal)
{
  bool wasSkipped = false;
  for (;;)
  {
    if (canceled())
      return 1;
    QString error;
    const Result r = transferItem(item, upload, error);
    if (r == Canceled)
      return 1;
    if (r == Failed)
    {
      if (!connected())
      {
        if (reconnect())
          continue;   // ten sam element jeszcze raz (wznowienie przez .filepart, gdzie możliwe)
        fatal = tr("Connection has been unexpectedly closed.");
        return 2;
      }
      const int answer = reportError(error);
      if (answer == 1) continue;           // Retry
      if (answer == 0)                     // Abort
        return 1;
      skipped << item.Src;                 // Skip
      wasSkipped = true;
    }
    else if (r == Skipped)
    {
      notMoved.insert(item.Src);
      wasSkipped = true;
    }
    break;
  }
  if (!item.Dir && item.Part < 0)
  {
    ++FProgress.FilesDone;
    // Move ("Upload and Delete" / "Download and Delete"): usuń oryginał po udanym przesłaniu
    if (move && !wasSkipped)
    {
      const bool deleted = upload ? QFile::remove(item.Src) : FB->unlink(item.Src);
      if (!deleted)
        skipped << item.Src;
    }
  }
  return 0;
}

// Pętla połączenia przy pozycji równoległej: kolejne pliki ze wspólnej listy
void RemoteWorker::runParallel(bool upload, bool move, bool helper)
{
  for (;;)
  {
    PlanItem item;
    {
      QMutexLocker lock(&FPar->Mutex);
      if (FPar->Canceled || FPar->Next >= FPar->Files.size() || (helper && FPar->Yield))
        return;
      item = FPar->Files[FPar->Next++];
    }
    QStringList skipped;
    QSet<QString> notMoved;
    QString fatal;
    const int r = processItem(item, upload, move && item.Part < 0, skipped, notMoved, fatal);
    QMutexLocker lock(&FPar->Mutex);
    FPar->Skipped += skipped;
    FPar->NotMoved.unite(notMoved);
    if (r != 0)
    {
      FPar->Canceled = true;
      if (!fatal.isEmpty())
        FPar->Skipped << fatal;
      return;
    }
    if (item.Part >= 0)
      FPar->PartsDone[item.Part] = true;
  }
}

void RemoteWorker::transferParallel(int id, const ParallelOperationPtr & parallel, bool upload, bool move,
                                    const CopyParam & params)
{
  startOperation(id);
  FParams = params;
  FOverwriteAll = 0;
  FPar = parallel;
  {
    QMutexLocker lock(&FPar->Mutex);
    if (!FPar->Ready || FPar->Canceled || FPar->Next >= FPar->Files.size() || !FB)
    {
      FPar.reset();
      if (FB) FB->endOperation();
      emit transferFinished(id, QString(), false);
      return;
    }
    ++FPar->Active;
  }
  FProgress.Total = 0;   // całość raportuje pierwsze połączenie; tu tylko przesłane bajty
  Log::message("Starting parallel transfer");
  runParallel(upload, move, true);
  reportProgress(true);
  {
    QMutexLocker lock(&FPar->Mutex);
    --FPar->Active;
    FPar->AllDone.wakeAll();
  }
  FPar.reset();
  if (FB) FB->endOperation();
  emit transferFinished(id, QString(), false);
}

void RemoteWorker::transfer(int id, bool upload, const QStringList & sources, const QString & targetDir, bool move,
                            bool noConfirm, const CopyParam & params, const ParallelOperationPtr & parallel)
{
  startOperation(id);
  FParams = params;
  FOverwriteAll = noConfirm ? 1 : 0;   // odsyłanie edytowanego pliku nadpisuje bez pytania
  FPar.reset();
  auto finish = [this, id](const QString & error, bool wasCanceled) {
    if (FPar)
    {
      // Pomocnicze połączenia muszą skończyć, zanim pozycja się zakończy
      QMutexLocker lock(&FPar->Mutex);
      if (wasCanceled)
        FPar->Canceled = true;
      while (FPar->Active > 0)
        FPar->AllDone.wait(&FPar->Mutex);
    }
    FPar.reset();
    if (FB) FB->endOperation();
    emit transferFinished(id, error, wasCanceled);
  };
  if (!FB)
  {
    emit transferFinished(id, tr("Not connected."), false);
    return;
  }
  // 1. Plan (rozwinięcie katalogów) – jak "Calculating file sizes" w WinSCP
  QVector<PlanItem> plan;
  for (const QString & src : sources)
  {
    const bool ok = upload ? planUpload(src, targetDir, plan, 0) : planDownload(src, targetDir, plan, 0);
    if (!ok || canceled())
    {
      finish(QString(), true);
      return;
    }
  }
  if (FParams.ExcludeEmptyDirectories)
    removeEmptyDirectories(plan);
  if (!upload)
  {
    QStringList files;
    for (const PlanItem & p : std::as_const(plan))
      if (!p.Dir) files << p.Src;
    FB->prefetchDownloads(files);
  }
  Log::message(QString("Copying %1 files/directories to %2 directory \"%3\"")
                 .arg(sources.size()).arg(upload ? "remote" : "local", targetDir));
  Log::message("  " + FParams.infoStr("; "));
  int fileCount = 0;
  for (const PlanItem & p : std::as_const(plan))
    if (!p.Dir)
    {
      FProgress.Total += p.Size;
      ++FProgress.FilesTotal;
      ++fileCount;
    }
  reportProgress(true);

  // 2. Przesyłanie
  QSet<QString> notMoved;   // pominięte przez użytkownika albo "tylko nowsze" – oryginał zostaje
  QStringList & skipped = FSkipped;
  // Jeden duży plik (ParallelTransferThreshold, tylko pobieranie SFTP w trybie binarnym): części
  // pobierane wieloma połączeniami do osobnych plików, potem łączone (TTerminal::CheckParallelFileTransfer)
  const qint64 threshold = qint64(config().ParallelTransferThreshold) * 1024;
  const PlanItem * single = nullptr;
  for (const PlanItem & p : std::as_const(plan))
    if (!p.Dir)
      single = &p;
  if (parallel && !upload && fileCount == 1 && threshold > 0 && single->Size >= threshold && FB->canDownloadRange() &&
      !FParams.useAscii(baseName(single->Src)))
  {
    const PlanItem file = *single;
    for (const PlanItem & item : std::as_const(plan))
      if (item.Dir)
      {
        QString fatal;
        const int r = processItem(item, upload, false, skipped, notMoved, fatal);
        if (r == 1) { finish(QString(), true); return; }
        if (r == 2) { finish(fatal, false); return; }
      }
    // Istniejący plik docelowy: zwykłe pytanie o nadpisanie
    const QFileInfo existing(file.Dst);
    if (existing.exists())
    {
      bool cancel = false;
      if (FParams.NewerOnly ? file.MTime <= existing.lastModified().toSecsSinceEpoch()
                            : !confirmOverwrite(file, false, existing.size(), existing.lastModified().toSecsSinceEpoch(), cancel))
      {
        if (FB) FB->endOperation();
        emit transferFinished(id, QString(), cancel);
        return;
      }
    }
    const int parts = qMax(2, config().QueueTransfersLimit);
    FPar = parallel;
    {
      QMutexLocker lock(&FPar->Mutex);
      qint64 offset = 0;
      const qint64 partSize = file.Size / parts;
      for (int n = 0; n < parts; ++n)
      {
        PlanItem part = file;
        part.Part = n;
        part.PartOffset = offset;
        // Ostatnia część do końca pliku
        part.PartSize = n == parts - 1 ? file.Size - offset : partSize;
        part.Dst = file.Dst + "." + QString::number(n) + ".filepart";
        offset += part.PartSize;
        FPar->Files << part;
      }
      FPar->PartsDone = QVector<bool>(parts, false);
      FPar->Ready = true;
      FPar->Active = 1;
    }
    Log::message(QString("Transferring \"%1\" in %2 parts in parallel").arg(file.Src).arg(parts));
    emit parallelReady(id);
    runParallel(upload, false, false);
    bool ok = false;
    {
      QMutexLocker lock(&FPar->Mutex);
      --FPar->Active;
      while (FPar->Active > 0)
        FPar->AllDone.wait(&FPar->Mutex);
      ok = !FPar->Canceled && !FPar->PartsDone.contains(false);
      skipped += FPar->Skipped;
    }
    const QVector<PlanItem> partsList = FPar->Files;
    FPar.reset();
    QString error;
    if (ok)
    {
      // Łączenie: część 0 jako "<cel>.filepart", kolejne dopisane, potem zmiana nazwy na cel
      const QString partial = file.Dst + ".filepart";
      QFile::remove(partial);
      ok = QFile::rename(partsList[0].Dst, partial);
      QFile out(partial);
      ok = ok && out.open(QIODevice::Append);
      for (int n = 1; ok && n < partsList.size(); ++n)
      {
        QFile in(partsList[n].Dst);
        ok = in.open(QIODevice::ReadOnly);
        QByteArray buf;
        while (ok && !(buf = in.read(4 * 1024 * 1024)).isEmpty())
          ok = out.write(buf) == buf.size();
        in.close();
        QFile::remove(partsList[n].Dst);
      }
      out.close();
      ok = ok && QFileInfo(partial).size() == file.Size;
      if (ok)
      {
        QFile::remove(file.Dst);
        ok = QFile::rename(partial, file.Dst);
      }
      if (ok)
      {
        QString timeError;
        applyTimeAndRights(file, false, timeError);
        ++FProgress.FilesDone;
        if (move && !FB->unlink(file.Src))
          skipped << file.Src;
      }
      else
        error = tr("Cannot create file '%1'.").arg(file.Dst);
    }
    for (const PlanItem & part : partsList)
      QFile::remove(part.Dst);
    reportProgress(true);
    if (FB) FB->endOperation();
    if (!ok && error.isEmpty())
    {
      emit transferFinished(id, skipped.isEmpty() ? QString() : skipped.join('\n'), skipped.isEmpty());
      return;
    }
    emit transferFinished(id, error, false);
    return;
  }
  // Równolegle (QueueParallel): najpierw katalogi, potem pliki wspólną listą dla wszystkich połączeń
  const bool useParallel = parallel && fileCount >= 2;
  for (const PlanItem & item : std::as_const(plan))
  {
    if (useParallel && !item.Dir)
      continue;
    QString fatal;
    const int r = processItem(item, upload, move, skipped, notMoved, fatal);
    if (r == 1) { finish(QString(), true); return; }
    if (r == 2) { finish(fatal, false); return; }
  }
  if (useParallel)
  {
    FPar = parallel;
    {
      QMutexLocker lock(&FPar->Mutex);
      for (const PlanItem & item : std::as_const(plan))
        if (!item.Dir)
          FPar->Files << item;
      FPar->Ready = true;
      FPar->Active = 1;
    }
    Log::message(QString("Transferring %1 files in parallel").arg(fileCount));
    emit parallelReady(id);
    runParallel(upload, move, false);
    bool wasCanceled = false;
    {
      QMutexLocker lock(&FPar->Mutex);
      --FPar->Active;
      while (FPar->Active > 0)
        FPar->AllDone.wait(&FPar->Mutex);
      skipped += FPar->Skipped;
      notMoved.unite(FPar->NotMoved);
      wasCanceled = FPar->Canceled;
    }
    FPar.reset();
    if (wasCanceled && skipped.isEmpty())
    {
      if (FB) FB->endOperation();
      emit transferFinished(id, QString(), true);
      return;
    }
  }
  preserveDirectoryTimes(plan, upload);
  if (move)
  {
    // Katalogi źródłowe od najgłębszych; tylko te, z których wszystko się przeniosło
    for (int n = plan.size() - 1; n >= 0; --n)
    {
      const PlanItem & d = plan[n];
      if (!d.Dir)
        continue;
      bool clean = true;
      for (const QString & sk : std::as_const(skipped))
        if (sk == d.Src || sk.startsWith(d.Src + '/'))
          clean = false;
      for (const QString & sk : std::as_const(notMoved))
        if (sk.startsWith(d.Src + '/'))
          clean = false;
      if (!clean)
        continue;
      const bool removed = upload ? QDir().rmdir(d.Src) : FB->rmdir(d.Src);
      if (!removed)
        skipped << d.Src;
    }
  }
  reportProgress(true);
  if (FB) FB->endOperation();
  emit transferFinished(id, skipped.isEmpty() ? QString()
                                              : tr("%n file(s) skipped:", nullptr, int(skipped.size())) + "\n" +
                                                  skipped.mid(0, 10).join('\n'),
                        false);
}

// ---------------------------------------------------------------------------
// Operacje na plikach (TTerminal::DeleteFile, RenameFile, CreateDirectory, ChangeFileProperties)
RemoteWorker::OpResult RemoteWorker::withRetry(const std::function<bool()> & op, const QString & what,
                                               const QString & path)
{
  for (;;)
  {
    if (op())
      return OpOk;
    if (!connected())
      return OpAbort;
    const int answer = reportError(errorText(what, path));
    if (answer == 1) continue;
    return answer == 0 ? OpAbort : OpSkip;
  }
}

RemoteWorker::OpResult RemoteWorker::removeRecursive(const QString & path, int depth)
{
  RemoteStat st;
  const bool dir = FB->lstat(path, st) && st.IsDir;   // lstat: dowiązań nie śledzimy
  if (dir && depth < 64)
  {
    QVector<RemoteEntry> children;
    if (FB->list(path, children))
      for (const RemoteEntry & c : std::as_const(children))
        if (removeRecursive(FileSystem::join(path, c.Name), depth + 1) == OpAbort)
          return OpAbort;
    Log::message(QString("Deleting directory \"%1\".").arg(path));
    const OpResult r = withRetry([&] { return FB->rmdir(path); }, tr("Error deleting file '%1'."), path);
    logAction("rm", {{"filename", path}}, r == OpOk, r == OpOk ? QString() : FB->lastError());
    return r;
  }
  Log::message(QString("Deleting file \"%1\".").arg(path));
  const OpResult r = withRetry([&] { return FB->unlink(path); }, tr("Error deleting file '%1'."), path);
  logAction("rm", {{"filename", path}}, r == OpOk, r == OpOk ? QString() : FB->lastError());
  return r;
}

void RemoteWorker::remove(int id, const QStringList & paths)
{
  FB->beginOperation();
  FSkipAllErrors = false;
  for (const QString & p : paths)
    if (removeRecursive(p, 0) == OpAbort)
      break;
  emit operationFinished(id, connected() ? QString() : tr("Connection has been unexpectedly closed."));
}

void RemoteWorker::rename(int id, const QString & from, const QString & to)
{
  FB->beginOperation();
  RemoteStat st;
  if (FB->lstat(to, st))
  {
    emit operationFinished(id, tr("File or folder '%1' already exists.").arg(to.mid(to.lastIndexOf('/') + 1)));
    return;
  }
  Log::message(QString("Renaming file \"%1\" to \"%2\".").arg(from, to));
  const bool ok = FB->rename(from, to);
  const QString error = ok ? QString() : errorText(tr("Error renaming file '%1' to '%2'.").arg(from, "%1"), to);
  if (!ok)
    Log::exception(error);
  logAction("mv", {{"filename", from}, {"destination", to}}, ok, error);
  emit operationFinished(id, error);
}

void RemoteWorker::mkdir(int id, const QString & path, int mode)
{
  Log::message(QString("Creating directory \"%1\".").arg(path));
  const bool ok = FB->mkdir(path, mode);
  const QString error = ok ? QString() : errorText(tr("Error creating folder '%1'."), path);
  if (!ok)
    Log::exception(error);
  logAction("mkdir", {{"filename", path}}, ok, error);
  emit operationFinished(id, error);
}

void RemoteWorker::createLink(int id, const QString & link, const QString & target, bool hard)
{
  Log::message(QString("Creating %1 link \"%2\" -> \"%3\".").arg(hard ? "hard" : "symbolic", link, target));
  const bool ok = FB && FB->createLink(link, target, hard);
  const QString error = ok ? QString() : errorText(tr("Cannot create link '%1'."), link);   // CREATE_LINK_ERROR
  if (!ok)
    Log::exception(error);
  emit operationFinished(id, error);
}

// TTerminal::LockFiles/UnlockFiles: pliki po kolei, pierwszy błąd kończy operację
void RemoteWorker::lockFiles(int id, const QStringList & paths, bool lock)
{
  QString error;
  for (const QString & path : paths)
  {
    Log::message(QString("%1 file \"%2\".").arg(lock ? "Locking" : "Unlocking", path));
    if (!connected())
    {
      error = tr("Lost connection.");
      break;
    }
    if (!(lock ? FB->lock(path) : FB->unlock(path)))
    {
      error = errorText(lock ? tr("Error locking file '%1'.") : tr("Error unlocking file '%1'."), path);   // LOCK_FILE_ERROR
      Log::exception(error);
      break;
    }
  }
  emit operationFinished(id, error);
}

// Miniatury zdalne (TThumbnailDownloadQueueItem): mały plik graficzny pobrany do pliku tymczasowego
// i przeskalowany; po każdym pliku zadanie wraca na koniec kolejki wątku, więc listing i inne operacje
// nie czekają na całą serię
void RemoteWorker::thumbnails(int generation, const QString & dir, const QStringList & names, int size)
{
  if (generation != FThumbGeneration || names.isEmpty() || !connected())
    return;
  const QString name = names.first();
  const QString remote = FileSystem::join(dir, name);
  RemoteStat st;
  constexpr qint64 sizeLimit = qint64(50) * 1024 * 1024;   // RemoteThumbnailSizeLimit = 50 MB
  if (FB->stat(remote, st) && !st.IsDir && st.Size <= sizeLimit)
  {
    QTemporaryDir tmp;
    const QString local = tmp.filePath("thumbnail");
    const int gen = generation;
    if (tmp.isValid() &&
        FB->download(remote, local, st.Size, [this, gen](qint64) { return gen == FThumbGeneration; }, 0) == RemoteBackend::IoOk)
    {
      const QImage image = FileSystem::thumbnailFromFile(local, size);
      if (!image.isNull())
        emit thumbnailReady(generation, dir, name, image);
    }
  }
  if (names.size() > 1)
    QMetaObject::invokeMethod(this, "thumbnails", Qt::QueuedConnection, Q_ARG(int, generation), Q_ARG(QString, dir),
                              Q_ARG(QStringList, names.mid(1)), Q_ARG(int, size));
}

// TTerminal::UploadPublicKey: dopisanie linii klucza do ~/.ssh/authorized_keys (OpenSSH), katalog .ssh
// z prawami 700, nowy plik z prawami 600, ostrzeżenie o prawach zapisu dla grupy/innych
void RemoteWorker::uploadPublicKey(int id, const QString & line, const QString & comment)
{
  const QString authorizedKeysFilePath = ".ssh/authorized_keys";
  auto info = [this](const QString & s) {   // LogAndInformation
    Log::message(s);
    emit progress(s);
  };
  QString error;
  QString result;
  QTemporaryDir tmp;
  if (!connected())
    error = tr("Lost connection.");
  else if (!tmp.isValid())
    error = tr("Cannot create temporary directory '%1'. You may change root directory to store temporary files in "
               "Preferences.").arg(QDir::tempPath());
  else
  {
    Log::message("--------------------------------------------------------------------------");
    info(tr("Adding public key line to \"%1\" file:").arg(authorizedKeysFilePath) + "\n" + line);
    bool wrongRights = false;
    // CheckRights: istniejący wpis z prawem zapisu dla grupy/innych – OpenSSH (StrictModes) go odrzuci
    auto checkRights = [&](const QString & type, const QString & path, RemoteStat & st) {
      Log::message(QString("Checking %1 \"%2\"...").arg(type.toLower(), path));
      if (!FB->stat(path, st))
        return false;
      const QString octal = QString::number(st.Mode & 07777, 8).rightJustified(3, '0');
      if (st.Mode & 022)
      {
        Log::message(QString("%1 \"%2\" exists, but has incorrect permissions %3.").arg(type, path, octal));
        wrongRights = true;
      }
      else
        Log::message(QString("%1 \"%2\" exists and has correct permissions %3.").arg(type, path, octal));
      return true;
    };
    const QString home = FB->homeDirectory();
    const QString sshFolder = FileSystem::join(home, ".ssh");
    const QString keysFile = FileSystem::join(sshFolder, "authorized_keys");
    RemoteStat st;
    if (!checkRights("Folder", sshFolder, st))
    {
      Log::message("Trying to create \".ssh\" folder with permissions 700...");
      if (!FB->mkdir(sshFolder, 0700))
        error = errorText(tr("Error creating folder '%1'."), sshFolder);
    }
    const QString local = tmp.filePath("authorized_keys");
    bool updated = true;
    QByteArray keys;
    quint32 mode = 0600;
    if (error.isEmpty() && checkRights("File", keysFile, st))
    {
      mode = st.Mode & 07777;
      info(tr("Downloading current \"%1\" file...").arg("authorized_keys"));
      if (FB->download(keysFile, local, st.Size, [](qint64) { return true; }, 0) != RemoteBackend::IoOk)
        error = errorText(tr("Error transferring file '%1'."), keysFile);
      else
      {
        QFile f(local);
        if (f.open(QIODevice::ReadOnly))
          keys = f.readAll();
        // Ta sama linia = ten sam typ i klucz (bez porównywania komentarza)
        const QString prefix = line.section(' ', 0, 1) + ' ';
        for (const QString & l : QString::fromUtf8(keys).split('\n'))
          if (l.trimmed().startsWith(prefix) || l.trimmed() == prefix.trimmed())
          {
            info(tr("\"%1\" file already contains public key line:").arg("authorized_keys") + "\n" + l.trimmed());
            updated = false;
          }
        if (updated)
        {
          info(tr("\"%1\" file does not contain the public key line yet.").arg("authorized_keys"));
          if (!keys.isEmpty() && !keys.endsWith('\n'))
          {
            Log::message("Adding missing trailing new line to \"authorized_keys\" file...");
            keys += '\n';
          }
        }
      }
    }
    else if (error.isEmpty())
      info(tr("Creating new \"%1\" file...").arg("authorized_keys"));
    if (error.isEmpty() && updated)
    {
      keys += line.toUtf8() + '\n';
      QFile f(local);
      if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(keys) != keys.size())
        error = tr("Cannot write to file '%1'.").arg(local);
      f.close();
      if (error.isEmpty())
      {
        info(tr("Uploading updated \"%1\" file...").arg("authorized_keys"));
        if (FB->upload(local, keysFile, keys.size(), mode, 0, [](qint64) { return true; }, 0) != RemoteBackend::IoOk)
          error = errorText(tr("Error transferring file '%1'."), keysFile);
      }
    }
    if (error.isEmpty())
    {
      // PUBLIC_KEY_UPLOADED: pierwszy akapit jako nagłówek (słownik ma tekst bez znaczników "**")
      const QString installed = tr("Public key \"%1\" was installed.\n\nYou can now login to the server using the key pair.")
                                  .arg(comment);
      result = "**" + installed.section("\n\n", 0, 0) + "**\n\n" + installed.section("\n\n", 1);
      if (updated)
        info(QString(result).remove("**").replace("\n\n", "\n"));
      if (wrongRights)
      {
        const QString permissions = tr("Though potentially wrong permissions of \"%1\" file and/or its parent folder "
                                       "were detected. Please check them.").arg(authorizedKeysFilePath);
        info(permissions);
        result += "\n\n" + permissions;
      }
      Log::message("Public key installation done.");
    }
  }
  if (!error.isEmpty())
    Log::exception(error);
  emit publicKeyInstalled(id, result, error);
}

// TTerminal::CopyFiles / MoveFiles: kopia albo przeniesienie na serwerze, z maską nazwy (OperationMask),
// pytaniem o nadpisanie i błędami Przerwij/Ponów/Pomiń
void RemoteWorker::remoteTransfer(int id, const QStringList & sources, const QString & targetDir, const QString & mask,
                                  bool move)
{
  CopyParam p;
  p.OperationMask = mask;
  FSkipAllErrors = false;
  int overwriteAll = 0;   // 1 = tak dla wszystkich, 2 = nie dla wszystkich
  QString error;
  for (const QString & src : sources)
  {
    const QString dst = FileSystem::join(targetDir, p.applyOperationMask(src.section('/', -1)));
    if (dst == src)
    {
      error = move ? QString() : tr("Cannot duplicate file '%1' onto itself.").arg(src);
      if (move) continue;
      break;
    }
    RemoteStat from, existing;
    FB->lstat(src, from);
    if (FB->lstat(dst, existing))
    {
      if (existing.IsDir)
      {
        if (reportError(tr("Directory '%1' already exists.").arg(dst)) == 0)
        {
          error = tr("Directory '%1' already exists.").arg(dst);
          break;
        }
        continue;
      }
      int answer = overwriteAll == 1 ? 0 : overwriteAll == 2 ? 2 : -1;
      if (answer < 0 && !config().ConfirmOverwriting)
        answer = 0;
      if (answer < 0)
      {
        userAction(RemoteFileSystem::UserQuery);
        QMetaObject::invokeMethod(FUi, "askOverwrite", Qt::BlockingQueuedConnection, qReturnArg(answer), dst, true,
                                  from.Size, QDateTime::fromSecsSinceEpoch(from.MTime), existing.Size,
                                  QDateTime::fromSecsSinceEpoch(existing.MTime));
        if (answer == 1) overwriteAll = 1;
        if (answer == 3) overwriteAll = 2;
      }
      if (answer == 4)
      {
        error = tr("Operation was canceled.");
        break;
      }
      if (answer == 2 || answer == 3)
        continue;
      if (move)
        FB->unlink(dst);   // zmiana nazwy na istniejący plik nie nadpisuje (SFTP v3)
    }
    bool aborted = false;
    for (;;)
    {
      Log::message(QString("%1 \"%2\" to \"%3\".").arg(move ? "Moving" : "Copying", src, dst));
      const bool ok = move ? FB->rename(src, dst) : FB->copyFile(src, dst);
      logAction(move ? "mv" : "cp", {{"filename", src}, {"destination", dst}}, ok, ok ? QString() : FB->lastError());
      if (ok)
        break;
      const QString message = (move ? tr("Error moving file '%1' to '%2'.") : tr("Error copying file '%1' to '%2'."))
                                .arg(src, dst) + "\n\n" + FB->lastError();
      const int answer = reportError(message);
      if (answer == 1)
        continue;   // ponów
      if (answer == 0)
      {
        error = message;
        aborted = true;
      }
      break;
    }
    if (aborted)
      break;
  }
  emit operationFinished(id, error);
}

RemoteWorker::OpResult RemoteWorker::chmodRecursive(const QString & path, quint32 setBits, quint32 clearBits,
                                                    bool recursive, bool addX, int depth)
{
  RemoteStat st;
  if (!FB->lstat(path, st))
    return withRetry([] { return false; }, tr("Cannot get attributes of '%1'."), path);
  if (st.IsLink)
    return OpOk;   // jak WinSCP: uprawnień dowiązań nie zmieniamy
  quint32 m = (st.Mode & 07777 & ~clearBits) | setBits;
  if (addX && st.IsDir)
    m |= ((m & 0444) >> 2);
  Log::message(QString("Changing properties of \"%1\" (%2).").arg(path, CopyParam::rightsText(m)));
  const OpResult r = withRetry([&] { return FB->chmod(path, m); }, tr("Error changing properties of file '%1'."), path);
  logAction("chmod", {{"filename", path}, {"permissions", CopyParam::rightsText(m)}}, r == OpOk,
            r == OpOk ? QString() : FB->lastError());
  if (r == OpAbort)
    return r;
  if (!FChownOwner.isEmpty() || !FChownGroup.isEmpty())
  {
    Log::message(QString("Changing owner/group of \"%1\" (%2:%3).").arg(path, FChownOwner, FChownGroup));
    if (withRetry([&] { return FB->chown(path, FChownOwner, FChownGroup); }, tr("Error changing properties of file '%1'."),
                  path) == OpAbort)
      return OpAbort;
  }
  if (r == OpAbort || !recursive || !st.IsDir || depth >= 64)
    return r;
  QVector<RemoteEntry> children;
  if (FB->list(path, children))
    for (const RemoteEntry & c : std::as_const(children))
      if (chmodRecursive(FileSystem::join(path, c.Name), setBits, clearBits, true, addX, depth + 1) == OpAbort)
        return OpAbort;
  return OpOk;
}

void RemoteWorker::chmod(int id, const QStringList & paths, quint32 setBits, quint32 clearBits, bool recursive,
                         bool addX, const QString & owner, const QString & group)
{
  FChownOwner = owner;
  FChownGroup = group;
  FB->beginOperation();
  FSkipAllErrors = false;
  for (const QString & p : paths)
    if (chmodRecursive(p, setBits, clearBits, recursive, addX, 0) == OpAbort)
      break;
  emit operationFinished(id, QString());
}

void RemoteWorker::sizeRecursive(const QString & path, qint64 & bytes, int & files, int & dirs, int depth)
{
  RemoteStat st;
  if (!FB->lstat(path, st))
    return;
  if (!st.IsDir)
  {
    bytes += st.Size;
    ++files;
    return;
  }
  ++dirs;
  if (depth >= 64)
    return;
  QVector<RemoteEntry> children;
  if (FB->list(path, children))
    for (const RemoteEntry & c : std::as_const(children))
      if (!c.IsLink || !c.IsDir)
      {
        if (c.IsDir)
          sizeRecursive(FileSystem::join(path, c.Name), bytes, files, dirs, depth + 1);
        else
        {
          bytes += c.Size;
          ++files;
        }
      }
}

void RemoteWorker::calcSize(int id, const QStringList & paths)
{
  qint64 bytes = 0;
  int files = 0, dirs = 0;
  for (const QString & p : paths)
    sizeRecursive(p, bytes, files, dirs, 0);
  emit sizeCalculated(id, bytes, files, dirs);
}

// ---------------------------------------------------------------------------
// Synchronizacja: zbieranie listy kontrolnej i jej wykonanie (TTerminal::SynchronizeApply)
bool RemoteWorker::listRemoteForSync(const QString & dir, QVector<SyncFileInfo> & out, QString & error)
{
  QVector<RemoteEntry> entries;
  if (!FB->list(dir, entries))
  {
    error = errorText(tr("Error listing directory '%1'."), dir);
    return false;
  }
  for (const RemoteEntry & e : std::as_const(entries))
  {
    if (e.IsLink && e.LinkTarget.isEmpty() && !e.IsDir && e.Size == 0)
      continue;
    SyncFileInfo f;
    f.Name = e.Name;
    f.IsDir = e.IsDir;
    f.Size = e.IsDir ? 0 : e.Size;
    f.MTime = e.MTime;
    f.Precision = e.MTimePrecision;
    out.append(f);
  }
  return true;
}

void RemoteWorker::syncCollect(int id, const SyncParams & params, const QString & localDir, const QString & remoteDir)
{
  if (FB) FB->beginOperation();
  FTransferId = id;
  QVector<SyncItem> items;
  QString error;
  const bool ok = collectSynchronization(
    params, localDir, remoteDir, &listLocalDirectory,
    [this](const QString & d, QVector<SyncFileInfo> & o, QString & e) { return listRemoteForSync(d, o, e); },
    [this] { return canceled(); }, items, error,
    [this](const QString & localFile, const QString & remoteFile, bool & same) {
      QFile f(localFile);
      QCryptographicHash h(QCryptographicHash::Sha256);
      QString remote;
      if (!f.open(QIODevice::ReadOnly) || !h.addData(&f) || !FB->checksum(remoteFile, remote))
      {
        Log::message(QString("Cannot compare checksums of \"%1\" and \"%2\".").arg(localFile, remoteFile));
        return false;
      }
      same = QString::fromLatin1(h.result().toHex()) == remote;
      return true;
    });
  emit syncCollected(id, items, ok ? QString() : error, !ok && canceled());
}

// ---------------------------------------------------------------------------
// Polecenie z konsoli albo polecenie własne (TTerminal::AnyCommand, CustomCommandOnFiles,
// TSCPFileSystem::CustomCommandOnFile): bez plików – raz; z "!&" – raz z listą plików (katalogi
// tylko z ccApplyToDirectories); z "!" – dla każdego pliku, z ccRecursive najpierw zawartość katalogu
void RemoteWorker::runCommand(int id, const RemoteCommandJob & job)
{
  if (FB) FB->beginOperation();
  FTransferId = id;
  QString dir = job.Directory;
  QString error;
  auto run = [&](const QString & cmd, const QString & fileName) {
    if (canceled() || !error.isEmpty())
      return;
    Log::message(QString("Executing user defined command."));
    QString output;
    const int status = FB->execute(dir, cmd, output);
    if (status < 0)
    {
      // CUSTOM_COMMAND_ERROR przy poleceniu na pliku, inaczej sam błąd
      error = fileName.isEmpty() ? FB->lastError()
                                 : tr("Error executing custom command '%1' on file '%2'.").arg(job.Command, fileName) +
                                     "\n\n" + FB->lastError();
      return;
    }
    emit commandOutput(id, cmd, output);
  };
  std::function<void(const QString &, bool, int)> onFile = [&](const QString & name, bool isDir, int depth) {
    if (canceled() || !error.isEmpty() || depth > 64)
      return;
    if (isDir && (job.Params & ccRecursive))
    {
      // ProcessDirectory: pełne ścieżki elementów katalogu
      const QString full = name.startsWith('/') ? name : FileSystem::join(job.Directory, name);
      QVector<RemoteEntry> entries;
      if (FB->list(full, entries))
        for (const RemoteEntry & e : std::as_const(entries))
          if (e.Name != "." && e.Name != "..")
            onFile(FileSystem::join(full, e.Name), e.IsDir && !e.IsLink, depth + 1);
    }
    if (!isDir || (job.Params & ccApplyToDirectories))
    {
      Log::message(QString("Executing custom command \"%1\" (%2) on file \"%3\".").arg(job.Command).arg(job.Params).arg(name));
      run(CustomCommand::fileCommand(job.Command, CustomCommand::Remote, job.Data, job.Directory, name, QString()), name);
    }
  };
  if (!connected())
    error = tr("Connection has been unexpectedly closed.");
  else if (!FB->canExecute())
    error = tr("Operation not supported.");
  else if (!job.FileCommand)
    run(CustomCommand::fileCommand(job.Command, CustomCommand::Remote, job.Data, job.Directory, QString(), QString()), QString());
  else if (CustomCommand::isFileListCommand(job.Command, CustomCommand::Remote))
  {
    QStringList names;
    for (int i = 0; i < job.Files.size(); ++i)
      if (!job.IsDirectory.value(i) || (job.Params & ccApplyToDirectories))
        names << job.Files[i];
    run(CustomCommand::fileCommand(job.Command, CustomCommand::Remote, job.Data, job.Directory, QString(),
                                   CustomCommand::shellFileList(names)), QString());
  }
  else
    for (int i = 0; i < job.Files.size(); ++i)
      onFile(job.Files[i], job.IsDirectory.value(i), 0);
  emit commandFinished(id, dir, error);
}

// ---------------------------------------------------------------------------
// Wyszukiwanie plików (TTerminal::FilesFind / DoFilesFind / FileFind): rekurencyjnie, katalogi
// przeszukiwane zawsze (chyba że wykluczone maską), dowiązania do katalogów z wykrywaniem pętli
void RemoteWorker::findFiles(int id, const QString & directory, const QString & mask)
{
  if (FB) FB->beginOperation();
  FTransferId = id;
  const FileMasks masks(mask);
  QSet<QString> visited{directory};
  QString error;
  std::function<void(const QString &, const QString &, int)> search = [&](const QString & dir, const QString & real, int depth) {
    if (canceled() || depth > 64)
      return;
    emit findingIn(id, dir);
    Log::message(QString("Searching directory \"%1\" (real path \"%2\")").arg(dir, real));
    QVector<RemoteEntry> entries;
    if (!FB->list(dir, entries))
    {
      // Błąd odczytu katalogu nie przerywa wyszukiwania (TTerminal::ProcessDirectory z FileFind)
      Log::message(errorText(tr("Error listing directory '%1'."), dir).replace('\n', ' '));
      return;
    }
    QVector<RemoteEntry> found;
    QStringList subdirs, subreal;
    const QString base = dir == "/" ? QString() : dir;
    for (const RemoteEntry & e : std::as_const(entries))
    {
      if (e.Name == "." || e.Name == "..")
        continue;
      bool implicit = false;
      if (!masks.matchesFind(e.Name, e.IsDir, dir, e.IsDir ? 0 : e.Size, e.MTime, implicit))
        continue;
      if (!implicit)
        found.append(e);
      if (e.IsDir)
      {
        const QString full = base + '/' + e.Name;
        QString realDir = !e.IsLink || e.LinkTarget.isEmpty() ? (real == "/" ? QString() : real) + '/' + e.Name
                          : e.LinkTarget.startsWith('/') ? QDir::cleanPath(e.LinkTarget)
                                                         : QDir::cleanPath(real + '/' + e.LinkTarget);
        if (visited.contains(realDir))
          Log::message(QString("Already searched \"%1\" directory (real path \"%2\"), link loop detected").arg(full, realDir));
        else
        {
          visited.insert(realDir);
          subdirs << full;
          subreal << realDir;
        }
      }
    }
    if (!found.isEmpty())
      emit filesFound(id, dir, found);
    for (int i = 0; i < subdirs.size() && !canceled(); ++i)
      search(subdirs[i], subreal[i], depth + 1);
  };
  if (!connected())
    error = tr("Connection has been unexpectedly closed.");
  else
    search(directory, directory, 0);
  emit findFinished(id, error, canceled());
}

void RemoteWorker::syncExecute(int id, const QVector<SyncItem> & items, bool timestamp, const CopyParam & params)
{
  startOperation(id);
  // Synchronizacja sama wybiera pliki – maska i "tylko nowsze" już zastosowane przy porównaniu
  FParams = params;
  FParams.IncludeFileMask.clear();
  FParams.NewerOnly = false;
  FParams.ExcludeHiddenFiles = false;
  FOverwriteAll = 1;   // synchronizacja nadpisuje bez pytania (spNoConfirmation)

  // Plan przesyłania (katalogi rozwinięte) z kierunkiem dla każdej pozycji
  struct Step { SyncItem Item; QVector<PlanItem> Plan; };
  QVector<Step> steps;
  for (const SyncItem & it : items)
  {
    if (!it.Checked)
      continue;
    Step s{it, {}};
    if (!timestamp)
    {
      if (it.isUpload())
        planUpload(it.localPath(), it.RemoteDir, s.Plan, 0);
      else if (it.isDownload())
        planDownload(it.remotePath(), it.LocalDir, s.Plan, 0);
    }
    for (const PlanItem & p : std::as_const(s.Plan))
      if (!p.Dir)
      {
        FProgress.Total += p.Size;
        ++FProgress.FilesTotal;
      }
    steps.append(s);
    if (canceled())
    {
      if (FB) FB->endOperation();
      emit transferFinished(id, QString(), true);
      return;
    }
  }
  reportProgress(true);

  for (const Step & s : std::as_const(steps))
  {
    const SyncItem & it = s.Item;
    if (canceled())
    {
      if (FB) FB->endOperation();
      emit transferFinished(id, QString(), true);
      return;
    }
    FProgress.File = it.isDownload() || it.Act == SyncItem::DeleteRemote ? it.remotePath() : it.localPath();
    reportProgress(true);
    if (timestamp && (it.isUpload() || it.isDownload()))
    {
      // "Synchronize timestamps": czas modyfikacji strony docelowej = czas źródła
      if (it.isUpload())
        withRetry([&] { return FB->setModificationTime(it.remotePath(), it.LocalTime); },
                  tr("Cannot set attributes of file '%1'."), it.remotePath());
      else
      {
        // Czas z listingu bywa niedokładny (LIST na FTP: minuty/dni) – dokładny przez stat (MDTM)
        qint64 remoteTime = it.RemoteTime;
        RemoteStat st;
        if (it.RemotePrecision > 0 && FB->stat(it.remotePath(), st))
          remoteTime = st.MTime;
        QFile f(it.localPath());
        if (!(f.open(QIODevice::ReadWrite) &&
              f.setFileTime(QDateTime::fromSecsSinceEpoch(remoteTime), QFileDevice::FileModificationTime)))
          FSkipped << it.localPath();
      }
      continue;
    }
    if (it.Act == SyncItem::DeleteRemote)
    {
      if (removeRecursive(it.remotePath(), 0) == OpAbort)
      {
        if (FB) FB->endOperation();
        emit transferFinished(id, QString(), true);
        return;
      }
      continue;
    }
    if (it.Act == SyncItem::DeleteLocal)
    {
      const QString p = it.localPath();
      const bool ok = (config().DeleteToRecycleBin && QFile::moveToTrash(p)) ||
                      (it.IsDir ? QDir(p).removeRecursively() : QFile::remove(p));
      if (!ok)
        FSkipped << p;
      continue;
    }
    for (const PlanItem & p : s.Plan)
    {
      for (;;)
      {
        QString error;
        const Result r = transferItem(p, it.isUpload(), error);
        if (r == Ok && !p.Dir)
          ++FProgress.FilesDone;
        if (r == Canceled)
        {
          if (FB) FB->endOperation();
          emit transferFinished(id, QString(), true);
          return;
        }
        if (r == Failed)
        {
          if (!connected())
          {
            if (reconnect())
              continue;
            if (FB) FB->endOperation();
            emit transferFinished(id, tr("Connection has been unexpectedly closed."), false);
            return;
          }
          const int answer = reportError(error);
          if (answer == 1) continue;
          if (answer == 0)
          {
            if (FB) FB->endOperation();
            emit transferFinished(id, QString(), true);
            return;
          }
          FSkipped << p.Src;
        }
        break;
      }
    }
  }
  reportProgress(true);
  if (FB) FB->endOperation();
  emit transferFinished(id, FSkipped.isEmpty() ? QString()
                                               : tr("%n file(s) skipped:", nullptr, int(FSkipped.size())) + "\n" +
                                                   FSkipped.mid(0, 10).join('\n'),
                        false);
}

// ---------------------------------------------------------------------------
RemoteFileSystem::RemoteFileSystem(QWidget * dialogParent, QObject * parent)
  : FileSystem(parent), FDialogParent(dialogParent), FThread(new QThread(this)), FWorker(new RemoteWorker(this))
{
  // Transfery w toku i strażnik zawieszonego połączenia (co sekundę)
  FStallTimer = new QTimer(this);
  FStallTimer->setInterval(1000);
  connect(FStallTimer, &QTimer::timeout, this, &RemoteFileSystem::checkStall);
  connect(this, &RemoteFileSystem::transferFinished, this, [this] {
    if (FActiveTransfers > 0 && --FActiveTransfers == 0)
      FStallTimer->stop();
  });
  qRegisterMetaType<SessionData>();
  qRegisterMetaType<SessionInfo>();
  qRegisterMetaType<SpaceAvailable>();
  qRegisterMetaType<QVector<RemoteEntry>>();
  qRegisterMetaType<TransferProgress>();
  qRegisterMetaType<SyncParams>();
  qRegisterMetaType<RemoteCommandJob>();
  qRegisterMetaType<SyncItem>();
  qRegisterMetaType<CopyParam>();
  qRegisterMetaType<QVector<SyncItem>>();
  FWorker->moveToThread(FThread);
  connect(FThread, &QThread::finished, FWorker, &QObject::deleteLater);
  connect(FWorker, &RemoteWorker::progress, this, &RemoteFileSystem::progress);
  connect(FWorker, &RemoteWorker::publicKeyInstalled, this, &RemoteFileSystem::publicKeyInstalled);
  connect(FWorker, &RemoteWorker::thumbnailReady, this,
          [this](int generation, const QString & dir, const QString & name, const QImage & image) {
            if (generation == FWorker->FThumbGeneration)
              emit thumbnailReady(dir, name, image);
          });
  connect(FWorker, &RemoteWorker::opened, this, [this](const QString & home, const QString & proto, bool encrypted, bool canExecute) {
    FHome = home;
    FCanExecute = canExecute;
    FProtocolName = proto;
    FEncrypted = encrypted;
    emit opened(home);
  });
  connect(FWorker, &RemoteWorker::sessionInfo, this, [this](const SessionInfo & info) { FInfo = info; });
  connect(FWorker, &RemoteWorker::spaceChecked, this, &RemoteFileSystem::spaceChecked);
  connect(FWorker, &RemoteWorker::openFailed, this, &RemoteFileSystem::openFailed);
  connect(FWorker, &RemoteWorker::listed, this, &RemoteFileSystem::onListed);
  connect(FWorker, &RemoteWorker::failed, this, &RemoteFileSystem::failed);
  connect(FWorker, &RemoteWorker::connectionLost, this, &RemoteFileSystem::connectionLost);
  connect(FWorker, &RemoteWorker::transferProgress, this, &RemoteFileSystem::transferProgress);
  connect(FWorker, &RemoteWorker::transferFinished, this, &RemoteFileSystem::transferFinished);
  connect(FWorker, &RemoteWorker::parallelReady, this, &RemoteFileSystem::parallelReady);
  connect(FWorker, &RemoteWorker::operationFinished, this, &FileSystem::operationFinished);
  connect(FWorker, &RemoteWorker::sizeCalculated, this, &FileSystem::sizeCalculated);
  connect(FWorker, &RemoteWorker::syncCollected, this, &RemoteFileSystem::syncCollected);
  connect(FWorker, &RemoteWorker::findingIn, this, &RemoteFileSystem::findingIn);
  connect(FWorker, &RemoteWorker::filesFound, this, &RemoteFileSystem::filesFound);
  connect(FWorker, &RemoteWorker::findFinished, this, &RemoteFileSystem::findFinished);
  connect(FWorker, &RemoteWorker::commandOutput, this, &RemoteFileSystem::commandOutput);
  connect(FWorker, &RemoteWorker::commandFinished, this, &RemoteFileSystem::commandFinished);
  FThread->start();
}

RemoteFileSystem::~RemoteFileSystem()
{
  QMetaObject::invokeMethod(FWorker, "close", Qt::BlockingQueuedConnection);
  FThread->quit();
  FThread->wait();
}

void RemoteFileSystem::setLog(const std::shared_ptr<SessionLog> & log, const QString & prefix)
{
  FWorker->FLogChannel = {log, prefix};
}

void RemoteFileSystem::open(const SessionData & data)
{
  FSession = data;
  QMetaObject::invokeMethod(FWorker, "open", Qt::QueuedConnection, Q_ARG(SessionData, data));
}

void RemoteFileSystem::close()
{
  QMetaObject::invokeMethod(FWorker, "close", Qt::QueuedConnection);
}

int RemoteFileSystem::transfer(bool upload, const QStringList & sources, const QString & targetDir, bool move,
                               bool noConfirm, const CopyParam & params, const ParallelOperationPtr & parallel)
{
  FWorker->touch();
  if (FActiveTransfers++ == 0)
    FStallTimer->start();
  const int id = FNextTransferId++;
  QMetaObject::invokeMethod(FWorker, "transfer", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(bool, upload),
                            Q_ARG(QStringList, sources), Q_ARG(QString, targetDir), Q_ARG(bool, move),
                            Q_ARG(bool, noConfirm), Q_ARG(CopyParam, params), Q_ARG(ParallelOperationPtr, parallel));
  return id;
}

int RemoteFileSystem::transferParallel(const ParallelOperationPtr & parallel, bool upload, bool move,
                                       const CopyParam & params)
{
  FWorker->touch();
  if (FActiveTransfers++ == 0)
    FStallTimer->start();
  const int id = FNextTransferId++;
  QMetaObject::invokeMethod(FWorker, "transferParallel", Qt::QueuedConnection, Q_ARG(int, id),
                            Q_ARG(ParallelOperationPtr, parallel), Q_ARG(bool, upload), Q_ARG(bool, move),
                            Q_ARG(CopyParam, params));
  return id;
}

int RemoteFileSystem::remove(const QStringList & paths)
{
  const int id = nextOperationId();
  QMetaObject::invokeMethod(FWorker, "remove", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(QStringList, paths));
  return id;
}

int RemoteFileSystem::rename(const QString & from, const QString & to)
{
  const int id = nextOperationId();
  QMetaObject::invokeMethod(FWorker, "rename", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(QString, from),
                            Q_ARG(QString, to));
  return id;
}

int RemoteFileSystem::createDirectory(const QString & path, int mode)
{
  const int id = nextOperationId();
  QMetaObject::invokeMethod(FWorker, "mkdir", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(QString, path),
                            Q_ARG(int, mode));
  return id;
}

int RemoteFileSystem::remoteTransfer(const QStringList & sources, const QString & targetDir, const QString & mask,
                                     bool move)
{
  const int id = nextOperationId();
  QMetaObject::invokeMethod(FWorker, "remoteTransfer", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(QStringList, sources),
                            Q_ARG(QString, targetDir), Q_ARG(QString, mask), Q_ARG(bool, move));
  return id;
}

int RemoteFileSystem::createLink(const QString & link, const QString & target, bool hard)
{
  const int id = nextOperationId();
  QMetaObject::invokeMethod(FWorker, "createLink", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(QString, link),
                            Q_ARG(QString, target), Q_ARG(bool, hard));
  return id;
}

int RemoteFileSystem::lockFiles(const QStringList & paths, bool lock)
{
  const int id = nextOperationId();
  QMetaObject::invokeMethod(FWorker, "lockFiles", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(QStringList, paths),
                            Q_ARG(bool, lock));
  return id;
}

void RemoteFileSystem::requestThumbnails(const QString & dir, const QStringList & names, int size)
{
  const int generation = ++FWorker->FThumbGeneration;
  if (!names.isEmpty())
    QMetaObject::invokeMethod(FWorker, "thumbnails", Qt::QueuedConnection, Q_ARG(int, generation), Q_ARG(QString, dir),
                              Q_ARG(QStringList, names), Q_ARG(int, size));
}

void RemoteFileSystem::cancelThumbnails()
{
  ++FWorker->FThumbGeneration;
}

int RemoteFileSystem::uploadPublicKey(const QString & line, const QString & comment)
{
  const int id = nextOperationId();
  QMetaObject::invokeMethod(FWorker, "uploadPublicKey", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(QString, line),
                            Q_ARG(QString, comment));
  return id;
}

int RemoteFileSystem::changeMode(const QStringList & paths, quint32 setBits, quint32 clearBits, bool recursive,
                                 bool addX, const QString & owner, const QString & group)
{
  const int id = nextOperationId();
  QMetaObject::invokeMethod(FWorker, "chmod", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(QStringList, paths),
                            Q_ARG(quint32, setBits), Q_ARG(quint32, clearBits), Q_ARG(bool, recursive),
                            Q_ARG(bool, addX), Q_ARG(QString, owner), Q_ARG(QString, group));
  return id;
}

// TTerminal::LookupUsersGroups: synchronicznie, jak w WinSCP przy otwieraniu Właściwości
QStringList RemoteFileSystem::userGroups()
{
  QStringList groups;
  QMetaObject::invokeMethod(FWorker, "userGroups", Qt::BlockingQueuedConnection, qReturnArg(groups));
  return groups;
}

int RemoteFileSystem::calculateSize(const QStringList & paths)
{
  const int id = nextOperationId();
  QMetaObject::invokeMethod(FWorker, "calcSize", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(QStringList, paths));
  return id;
}

int RemoteFileSystem::synchronizeCollect(const SyncParams & params, const QString & localDir, const QString & remoteDir)
{
  const int id = FNextTransferId++;
  QMetaObject::invokeMethod(FWorker, "syncCollect", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(SyncParams, params),
                            Q_ARG(QString, localDir), Q_ARG(QString, remoteDir));
  return id;
}

int RemoteFileSystem::synchronizeExecute(const QVector<SyncItem> & items, bool timestamp, const CopyParam & params)
{
  FWorker->touch();
  if (FActiveTransfers++ == 0)
    FStallTimer->start();
  const int id = FNextTransferId++;
  QMetaObject::invokeMethod(FWorker, "syncExecute", Qt::QueuedConnection, Q_ARG(int, id),
                            Q_ARG(QVector<SyncItem>, items), Q_ARG(bool, timestamp), Q_ARG(CopyParam, params));
  return id;
}

int RemoteFileSystem::runCommand(const RemoteCommandJob & job)
{
  const int id = FNextTransferId++;
  QMetaObject::invokeMethod(FWorker, "runCommand", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(RemoteCommandJob, job));
  return id;
}

int RemoteFileSystem::findFiles(const QString & directory, const QString & mask)
{
  const int id = FNextTransferId++;
  QMetaObject::invokeMethod(FWorker, "findFiles", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(QString, directory),
                            Q_ARG(QString, mask));
  return id;
}

int RemoteFileSystem::checkSpace(const QString & path)
{
  const int id = FNextTransferId++;
  QMetaObject::invokeMethod(FWorker, "spaceAvailable", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(QString, path));
  return id;
}

void RemoteFileSystem::cancelTransfer(int id)
{
  FWorker->FCancelId.store(id);
}

void RemoteFileSystem::pauseTransfer(bool pause)
{
  FWorker->FPaused.store(pause);
}

void RemoteFileSystem::setSpeedLimit(int cps)
{
  FWorker->FCpsOverride.store(cps);
}

void RemoteFileSystem::list(const QString & path)
{
  QMetaObject::invokeMethod(FWorker, "list", Qt::QueuedConnection, Q_ARG(QString, path));
}

void RemoteFileSystem::onListed(const QString & path, const QVector<RemoteEntry> & entries)
{
  QVector<DirEntry> out;
  out.reserve(entries.size());
  // ShowInaccesibleDirectories wyłączone: bez katalogów, do których użytkownik nie wejdzie
  // (TRemoteFile::GetIsInaccessibleDirectory; za grupę użytkownika uznana grupa o jego nazwie)
  const QString user = session().UserName;
  const bool hideInaccessible = !config().ShowInaccesibleDirectories && !user.isEmpty();
  for (const RemoteEntry & r : entries)
  {
    if (hideInaccessible && r.IsDir && r.Mode && r.Name != "..")
    {
      const bool accessible = user == "root" || (r.Mode & 01) || ((r.Mode & 010) && r.Group == user) ||
                              ((r.Mode & 0100) && r.Owner == user);
      if (!accessible)
        continue;
    }
    DirEntry e;
    e.Name = r.Name;
    e.IsDir = r.IsDir;
    e.IsLink = r.IsLink;
    e.IsHidden = r.Name.startsWith('.');
    e.Size = r.IsDir ? 0 : r.Size;
    e.Modified = QDateTime::fromSecsSinceEpoch(r.MTime);
    e.ModifiedPrecision = r.MTimePrecision;
    e.Mode = r.Mode & 07777;
    e.Rights = r.Mode ? DirModel::rightsFromMode(r.Mode) : QString();   // WebDAV: brak uprawnień
    e.Owner = r.Owner;
    e.Group = r.Group;
    e.LinkTarget = r.LinkTarget;
    e.Type = DirModel::typeForName(r.Name, r.IsDir);
    e.Icon = DirModel::iconForName(r.Name, r.IsDir, r.IsLink);
    out.append(e);
  }
  emit listed(path, out);
}

// Okno klucza hosta (lub certyfikatu TLS) złożone z tych samych napisów co w WinSCP 6
// (HOSTKEY_* w TextsCore1.rc), więc tłumaczy się razem z resztą.
// Zwraca 0 = anuluj, 1 = połącz raz, 2 = akceptuj/aktualizuj.
int RemoteFileSystem::askHostKey(const QString & host, const QString & keyType, const QString & fingerprint,
                                 bool changed)
{
  const QString hostName = host.section(':', 0, -2);
  const QString port = host.section(':', -1);
  auto plain = [](QString b) { return b.remove('&'); };   // nazwa przycisku w zdaniu – bez klawisza skrótu
  const QString acceptText = changed ? tr("&Update") : tr("&Accept");
  const QString onceText = tr("Connect &Once");
  const QString cancelText = tr("Cancel");
  QString info = (changed ? tr("The host key does not match the one WinSCP has cached for this server:")
                          : tr("The host key is not cached for this server:")) +
                 "\n" + tr("%1 (port %2)").arg(hostName, port) + "\n\n" +
                 tr("The %1 key fingerprint is:").arg(keyType) + "\n" + fingerprint + "\n\n";
  if (changed)
    info += tr("This means that either %1, or %2.")
              .arg(tr("the server administrator has changed the host key"),
                   tr("you have actually connected to another computer pretending to be the server")) + "\n\n" +
            tr("If you want to carry on connecting but without updating the cache, select %1.").arg(plain(onceText)) +
            "\n" +
            tr("If you want to abandon the connection completely, select %1 to cancel. Selecting %2 is the ONLY "
               "guaranteed safe choice.").arg(plain(cancelText), plain(cancelText));
  else
    info += tr("You have no guarantee that the server is the computer you think it is.") + "\n\n" +
            tr("If you trust this host, select %1 to add the key to WinSCP's cache and carry on connecting.")
              .arg(plain(acceptText)) + "\n" +
            tr("If you want to carry on connecting just once, without adding the key to the cache, select %1.")
              .arg(plain(onceText)) + "\n" +
            tr("If you do not trust this host, select %1 to abandon the connection.").arg(plain(cancelText));
  info.replace("WinSCP", AppName);
  if (FPrompter.HostKey)
    return FPrompter.HostKey(info, fingerprint, changed);

  // TSecureShell::VerifyHostKey: Tak = Akceptuj, Nie = Połącz raz, Anuluj
  MessageDlg::Params p;
  p.Aliases = {{MessageDlg::Yes, acceptText}, {MessageDlg::No, onceText}, {MessageDlg::Cancel, cancelText}};
  if (changed)
    p.DefaultAnswer = MessageDlg::Cancel;
  const QString title = changed ? tr("Warning – Potential security breach!")
                                : tr("Continue connecting to an unknown server and add its host key to a cache?");
  const unsigned a = MessageDlg::show(FDialogParent, MessageDlg::mainInstruction(title) + "\n\n" + info,
                                      MessageDlg::Warning, MessageDlg::Yes | MessageDlg::No | MessageDlg::Cancel, p);
  return a == MessageDlg::Yes ? 2 : a == MessageDlg::No ? 1 : 0;
}

// TTerminal::ConfirmCertificate: VERIFY_CERT_PROMPT3, Tak = zapamiętaj, Nie = połącz bez zapamiętania,
// "Kopiuj klucz" kopiuje odciski do schowka i nie zamyka okna
int RemoteFileSystem::askCertificate(const QString &, const QString & details, const QString & fingerprints)
{
  if (FPrompter.Certificate)
    return FPrompter.Certificate(details, fingerprints);
  const QString prompt =
    tr("The server's certificate is not known. You have no guarantee that the server is the computer you think "
       "it is.\n\nServer's certificate details follow:\n\n%1\n\nIf you trust this certificate, press Yes. To connect "
       "without storing certificate, press No. To abandon the connection press Cancel.\n\nContinue connecting and "
       "store the certificate?").arg(details);
  // Pierwszy akapit pogrubiony (w WinSCP oznaczony "**", słownik ma tekst bez znaczników)
  const QString bold = prompt.section("\n\n", 0, 0), rest = prompt.section("\n\n", 1);
  MessageDlg::Params p;
  p.Aliases = {{MessageDlg::Retry, tr("&Copy Key"), [fingerprints] {
                  QGuiApplication::clipboard()->setText(QString("SHA-256: %1\nSHA-1: %2")
                                                          .arg(fingerprints.section('\n', 0, 0), fingerprints.section('\n', 1, 1)));
                }}};
  const unsigned a = MessageDlg::show(FDialogParent, MessageDlg::mainInstruction(bold) + "\n\n" + rest, MessageDlg::Warning,
                                      MessageDlg::Yes | MessageDlg::No | MessageDlg::Cancel | MessageDlg::Retry, p);
  return a == MessageDlg::Yes ? 2 : a == MessageDlg::No ? 1 : 0;
}

// SFTPConfirmResume: RESUME_TRANSFER2 (Tak/Nie/Anuluj) albo PARTIAL_BIGGER_THAN_SOURCE (OK/Przerwij)
int RemoteFileSystem::askResume(const QString & fileName, bool partialBigger)
{
  if (FPrompter.Resume)
    return FPrompter.Resume(fileName, partialBigger);
  if (partialBigger)
    return MessageDlg::show(FDialogParent,
                            tr("Target directory contains partially transferred file '%1', which is bigger than a source "
                               "file. The file will be deleted.").arg(fileName),
                            MessageDlg::Warning, MessageDlg::OK | MessageDlg::Abort) == MessageDlg::OK ? 2 : 0;
  const QString text = tr("Do you want to resume file transfer?\n\nTarget directory contains partially transferred file "
                          "'%1'.\n\nNote: Answering 'No' would delete partially transferred file and restart transfer.")
                         .arg(fileName);
  const unsigned a = MessageDlg::show(FDialogParent, MessageDlg::mainInstruction(text.section("\n\n", 0, 0)) + "\n\n" +
                                        text.section("\n\n", 1),
                                      MessageDlg::Confirmation, MessageDlg::Yes | MessageDlg::No | MessageDlg::Cancel);
  return a == MessageDlg::Yes ? 1 : a == MessageDlg::No ? 2 : 0;
}

QString RemoteFileSystem::askPassword(const QString & title, const QString & prompt, bool echo)
{
  if (FPrompter.Password)
    return FPrompter.Password(title, prompt, echo);
  bool ok = false;
  const QString s = QInputDialog::getText(FDialogParent, title, prompt,
                                          echo ? QLineEdit::Normal : QLineEdit::Password, QString(), &ok);
  return ok ? s : QString();
}

// Okno "Confirm" z FILE_OVERWRITE / LOCAL_FILE_OVERWRITE2 / REMOTE_FILE_OVERWRITE2 w WinSCP
int RemoteFileSystem::askOverwrite(const QString & fileName, bool remoteTarget, qint64 newSize,
                                   const QDateTime & newTime, qint64 oldSize, const QDateTime & oldTime)
{
  if (FPrompter.Overwrite)
    return FPrompter.Overwrite(fileName, remoteTarget);
  const QLocale l;
  const QString name = fileName.mid(fileName.lastIndexOf('/') + 1);
  // REMOTE_FILE_OVERWRITE2 / LOCAL_FILE_OVERWRITE2 ("**Nagłówek**\n\nOpis") + FILE_OVERWRITE_DETAILS
  const QString full = (remoteTarget ? tr("Overwrite remote file '%1'?\n\nDestination directory already contains file "
                                          "'%2'.\nChoose, if you want to overwrite the file or skip this transfer and "
                                          "keep existing file.")
                                     : tr("Overwrite local file '%1'?\n\nDestination directory already contains file "
                                          "'%2'.\nChoose, if you want to overwrite the file or skip this transfer and "
                                          "keep existing file."))
                         .arg(name, name);
  const QString details = tr("%1\n \nNew:      \t%2 bytes, %3\nExisting: \t%4 bytes, %5")
                            .arg(QString(), l.toString(newSize), l.toString(newTime, QLocale::ShortFormat),
                                 l.toString(oldSize), l.toString(oldTime, QLocale::ShortFormat)).trimmed();
  const unsigned a = MessageDlg::show(FDialogParent, MessageDlg::mainInstruction(full.section("\n\n", 0, 0)) + "\n\n" +
                                        full.section("\n\n", 1) + "\n\n" + details,
                                      MessageDlg::Confirmation,
                                      MessageDlg::Yes | MessageDlg::YesToAll | MessageDlg::No | MessageDlg::NoToAll |
                                        MessageDlg::Cancel);
  switch (a)
  {
    case MessageDlg::Yes: return 0;
    case MessageDlg::YesToAll: return 1;
    case MessageDlg::No: return 2;
    case MessageDlg::NoToAll: return 3;
  }
  return 4;
}

bool RemoteFileSystem::showBanner(const QString & sessionKey, const QString & banner)
{
  if (!config().showBanner(sessionKey, banner))
    return true;
  bool never = false;
  bool result = true;
  if (FPrompter.Banner)
    result = FPrompter.Banner(banner, never);
  else if (FPrompter.Password)   // tryb skryptowy bez okien – baner tylko w dzienniku
    return true;
  else
  {
    MessageDlg::Params p;
    p.MoreMessages = banner;
    p.NeverAskAgainCheck = true;
    p.NeverAskAgainCaption = tr("&Never show this banner again");
    p.NeverAskAgain = &never;
    p.Aliases = {{MessageDlg::OK, tr("Continue")}};
    MessageDlg::show(FDialogParent, tr("Authentication Banner"), MessageDlg::Information, MessageDlg::OK, p);
  }
  if (never)
  {
    config().neverShowBanner(sessionKey, banner);
    config().save();
  }
  return result;
}

int RemoteFileSystem::askError(const QString & message)
{
  if (FPrompter.Error)
    return FPrompter.Error(message);
  // Błąd w trakcie operacji: Ponów / Pomiń / Pomiń wszystkie / Przerwij, szczegóły serwera w polu
  MessageDlg::Params p;
  p.Aliases = {{MessageDlg::All, tr("Ski&p all")}};
  p.DefaultAnswer = MessageDlg::Skip;
  const int split = int(message.indexOf("\n\n"));
  if (split > 0)
    p.MoreMessages = message.mid(split + 2);
  const unsigned a = MessageDlg::show(FDialogParent, split > 0 ? message.left(split) : message, MessageDlg::Error,
                                      MessageDlg::Abort | MessageDlg::Retry | MessageDlg::Skip | MessageDlg::All, p);
  return a == MessageDlg::Retry ? 1 : a == MessageDlg::Skip ? 2 : a == MessageDlg::All ? 3 : 0;
}


// TSecureShell::TimeoutPrompt: przez "Limit czasu" strony bez danych – pytanie, czy czekać dalej;
// przy SessionReopenAutoStall po tym czasie samo "Przerwij" (połączenie zrywane i odnawiane)
void RemoteFileSystem::checkStall()
{
  const int protocol = FSession.Protocol;
  if (FActiveTransfers <= 0 || FStallPrompt || !(protocol == fsSFTP || protocol == fsSFTPonly || protocol == fsSCPonly))
    return;
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  // Wstrzymany transfer, czekające pytanie albo otwarte okno modalne (pytanie transferu) – to nie zawieszenie
  if (FWorker->FPaused.load() || FUserActionWaiting || QApplication::activeModalWidget())
  {
    FWorker->touch();
    return;
  }
  const int timeout = qMax(1, FSession.optionInt("Timeout", 15));
  if (now - FWorker->FLastActivity.load() < qint64(timeout) * 1000)
    return;
  Log::message(QString("Host is not communicating for %1 seconds.").arg(timeout));
  FStallPrompt = true;
  MessageDlg::Params p;
  const int stall = config().SessionReopenAutoStall;
  if (stall > 0)
  {
    p.Timeout = qMax(1, stall / 1000);
    p.TimeoutAnswer = MessageDlg::Abort;
  }
  // CONFIRM_PROLONG_TIMEOUT3 ("%0:d" w WinSCP = ten sam argument)
  const QString text = tr("Host is not communicating for %1 seconds.\n\nWait for another %0:d seconds?")
                         .replace("%0:d", "%1").arg(timeout);
  const unsigned answer = MessageDlg::show(FDialogParent,
                                           MessageDlg::mainInstruction(text.section("\n\n", 0, 0)) + "\n\n" + text.section("\n\n", 1),
                                           MessageDlg::Warning, MessageDlg::Retry | MessageDlg::Abort, p);
  FStallPrompt = false;
  FWorker->touch();
  if (answer == MessageDlg::Abort && FActiveTransfers > 0)
  {
    Log::message("Aborting stalled connection.");
    abortStalledConnection();
  }
}

void RemoteFileSystem::abortStalledConnection()
{
  FWorker->abortSocket();
}

#include "remotefilesystem.moc"
