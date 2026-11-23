// SPDX-License-Identifier: GPL-3.0-or-later
#include "sftpfilesystem.h"
#include "config.h"
#include "sync.h"
#include "mainwindow.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QThread>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <atomic>
#include <functional>
#include <deque>
#include <fcntl.h>
#include <sys/time.h>

#include <cerrno>
#include <cstring>
#include <netdb.h>

#include <libssh/libssh.h>
#include <libssh/sftp.h>

// ---------------------------------------------------------------------------
// Wątek roboczy: jedna sesja libssh, wszystkie wywołania tylko z tego wątku.
class SftpWorker : public QObject
{
  Q_OBJECT
public:
  explicit SftpWorker(SftpFileSystem * ui) : FUi(ui) {}
  ~SftpWorker() override { doClose(); }

public slots:
  void open(const SessionData & data);
  void list(const QString & path);
  void close() { doClose(); }
  void transfer(int id, bool upload, const QStringList & sources, const QString & targetDir, bool move,
                bool noConfirm);
  void remove(int id, const QStringList & paths);
  void rename(int id, const QString & from, const QString & to);
  void mkdir(int id, const QString & path, int mode);
  void chmod(int id, const QStringList & paths, quint32 setBits, quint32 clearBits, bool recursive, bool addX);
  void calcSize(int id, const QStringList & paths);
  void syncCollect(int id, const SyncParams & params, const QString & localDir, const QString & remoteDir);
  void syncExecute(int id, const QVector<SyncItem> & items, bool timestamp);

public:
  std::atomic<int> FCancelId{0};   // ustawiane bezpośrednio z wątku GUI

signals:
  void progress(const QString & message);
  void opened(const QString & home, const QString & protocolName);
  void openFailed(const QString & message);
  void listed(const QString & path, const QVector<RemoteEntry> & entries);
  void failed(const QString & path, const QString & message);
  void connectionLost(const QString & message);
  void transferProgress(const TransferProgress & progress);
  void transferFinished(int id, const QString & error, bool canceled);
  void operationFinished(int id, const QString & error);
  void sizeCalculated(int id, qint64 bytes, int files, int directories);
  void syncCollected(int id, const QVector<SyncItem> & items, const QString & error, bool canceled);

private:
  bool listRemoteForSync(const QString & dir, QVector<SyncFileInfo> & out, QString & error);
  enum OpResult { OpOk, OpSkip, OpAbort };
  OpResult removeRecursive(const QString & path, int depth);
  OpResult chmodRecursive(const QString & path, quint32 setBits, quint32 clearBits, bool recursive, bool addX, int depth);
  void sizeRecursive(const QString & path, qint64 & bytes, int & files, int & dirs, int depth);
  // Wykonuje operację z pytaniem Retry/Skip/Abort przy błędzie
  OpResult withRetry(const std::function<bool()> & op, const QString & what, const QString & path);
  struct PlanItem { QString Src, Dst; bool Dir = false; qint64 Size = 0; qint64 MTime = 0; };
  enum Result { Ok, Skipped, Canceled, Failed };

  bool planUpload(const QString & src, const QString & dstDir, QVector<PlanItem> & plan, int depth);
  bool planDownload(const QString & src, const QString & dstDir, QVector<PlanItem> & plan, int depth);
  Result uploadFile(const PlanItem & item, QString & error);
  Result downloadFile(const PlanItem & item, QString & error);
  bool confirmOverwrite(const PlanItem & item, bool remoteTarget, qint64 oldSize, qint64 oldMTime, bool & cancel);
  int reportError(const QString & message);  // jak askError
  void reportProgress(bool force = false);
  bool canceled() const { return FCancelId.load() == FTransferId; }
  QString sftpErrorText(const QString & what, const QString & path);

  bool verifyHostKey(const SessionData & d, QString & error);
  bool authenticate(const SessionData & d, QString & error);
  bool authPublicKeyFile(const QString & file, QString & error);
  bool authKeyboardInteractive();
  QString sshError() const { return QString::fromUtf8(ssh_get_error(FSsh)); }
  QString sftpStatus(int code) const;
  QString ask(const QString & title, const QString & prompt, bool echo);
  void doClose();

  SftpFileSystem * FUi;
  ssh_session FSsh = nullptr;
  sftp_session FSftp = nullptr;

  // stan bieżącego transferu
  int FTransferId = 0;
  int FOverwriteAll = 0;   // 0 pytaj, 1 nadpisuj wszystko, 2 pomijaj wszystko
  bool FSkipAllErrors = false;
  QStringList FSkipped;
  TransferProgress FProgress;
  QElapsedTimer FProgressTimer;
};

QString SftpWorker::ask(const QString & title, const QString & prompt, bool echo)
{
  QString answer;
  QMetaObject::invokeMethod(FUi, "askPassword", Qt::BlockingQueuedConnection, qReturnArg(answer),
                            title, prompt, echo);
  return answer;
}

// Komunikaty jak SFTP_STATUS_* w TextsCore WinSCP
QString SftpWorker::sftpStatus(int code) const
{
  switch (code)
  {
    case SSH_FX_EOF: return tr("Unexpected end of file.");
    case SSH_FX_NO_SUCH_FILE: return tr("No such file or directory.");
    case SSH_FX_PERMISSION_DENIED: return tr("Permission denied.");
    case SSH_FX_FAILURE: return tr("General failure (server should provide error description).");
    case SSH_FX_BAD_MESSAGE: return tr("Bad message (badly formatted packet or protocol incompatibility).");
    case SSH_FX_NO_CONNECTION: return tr("No connection.");
    case SSH_FX_CONNECTION_LOST: return tr("Connection lost.");
    case SSH_FX_OP_UNSUPPORTED: return tr("The server does not support the operation.");
    default: return tr("Unknown error.");
  }
}

void SftpWorker::doClose()
{
  if (FSftp) { sftp_free(FSftp); FSftp = nullptr; }
  if (FSsh)
  {
    if (ssh_is_connected(FSsh))
      ssh_disconnect(FSsh);
    ssh_free(FSsh);
    FSsh = nullptr;
  }
}

void SftpWorker::open(const SessionData & d)
{
  doClose();
  QString error;
  emit progress(tr("Searching for host..."));
  FSsh = ssh_new();
  const QByteArray host = d.HostName.toUtf8();
  const QByteArray user = d.UserName.toUtf8();
  int port = d.PortNumber;
  long timeout = 15;
  ssh_options_set(FSsh, SSH_OPTIONS_HOST, host.constData());
  ssh_options_set(FSsh, SSH_OPTIONS_PORT, &port);
  if (!user.isEmpty())
    ssh_options_set(FSsh, SSH_OPTIONS_USER, user.constData());
  ssh_options_set(FSsh, SSH_OPTIONS_TIMEOUT, &timeout);

  emit progress(tr("Connecting to host..."));
  if (ssh_connect(FSsh) != SSH_OK)
  {
    // libssh podaje tekst strerror() w języku systemu – porównujemy z nim, nie z angielskim
    const QString e = sshError();
    auto has = [&](int err, const char * english) {
      return e.contains(QString::fromLocal8Bit(strerror(err)), Qt::CaseInsensitive) ||
             e.contains(QLatin1String(english), Qt::CaseInsensitive);
    };
    if (e.contains("resolve", Qt::CaseInsensitive) ||
        e.contains(QString::fromLocal8Bit(gai_strerror(EAI_NONAME)), Qt::CaseInsensitive))
      error = tr("Host \"%1\" does not exist.").arg(d.HostName);
    else if (has(ECONNREFUSED, "refused"))
      error = tr("Network error: Connection to \"%1\" refused.").arg(d.HostName);
    else if (has(ETIMEDOUT, "timed out") || e.contains("Timeout", Qt::CaseInsensitive))
      error = tr("Network error: Connection to \"%1\" timed out.").arg(d.HostName);
    else if (has(EHOSTUNREACH, "unreachable") || has(ENETUNREACH, "unreachable"))
      error = tr("Network error: No route to host \"%1\".").arg(d.HostName);
    else
      error = e;
    doClose();
    emit openFailed(error);
    return;
  }

  if (!verifyHostKey(d, error) || !authenticate(d, error))
  {
    doClose();
    emit openFailed(error);
    return;
  }

  emit progress(tr("Starting the session..."));
  FSftp = sftp_new(FSsh);
  if (!FSftp || sftp_init(FSftp) != SSH_OK)
  {
    error = tr("Cannot initialize SFTP protocol. Is the host running an SFTP server?") + "\n\n" + sshError();
    doClose();
    emit openFailed(error);
    return;
  }

  emit progress(tr("Reading remote directory..."));
  QString home = "/";
  if (char * p = sftp_canonicalize_path(FSftp, "."))
  {
    home = QString::fromUtf8(p);
    ssh_string_free_char(p);
  }
  emit opened(home, QString("SFTP-%1").arg(sftp_server_version(FSftp)));
}

bool SftpWorker::verifyHostKey(const SessionData & d, QString & error)
{
  ssh_key key = nullptr;
  if (ssh_get_server_publickey(FSsh, &key) != SSH_OK)
  {
    error = sshError();
    return false;
  }
  unsigned char * hash = nullptr;
  size_t hlen = 0;
  ssh_get_publickey_hash(key, SSH_PUBLICKEY_HASH_SHA256, &hash, &hlen);
  char * fp = ssh_get_fingerprint_hash(SSH_PUBLICKEY_HASH_SHA256, hash, hlen);
  const QString fingerprint = QString::fromLatin1(fp).remove("SHA256:");
  const QString keyType = QString::fromLatin1(ssh_key_type_to_char(ssh_key_type(key)));
  ssh_string_free_char(fp);
  ssh_clean_pubkey_hash(&hash);
  ssh_key_free(key);

  const enum ssh_known_hosts_e state = ssh_session_is_known_server(FSsh);
  if (state == SSH_KNOWN_HOSTS_OK)
    return true;
  if (state == SSH_KNOWN_HOSTS_ERROR)
  {
    error = sshError();
    return false;
  }
  const bool changed = (state == SSH_KNOWN_HOSTS_CHANGED || state == SSH_KNOWN_HOSTS_OTHER);
  int answer = 0;
  QMetaObject::invokeMethod(FUi, "askHostKey", Qt::BlockingQueuedConnection, qReturnArg(answer),
                            QString("%1:%2").arg(d.HostName).arg(d.PortNumber), keyType, fingerprint, changed);
  if (answer == 0)
  {
    error = tr("Host key wasn't verified!");
    return false;
  }
  if (answer == 2 && ssh_session_update_known_hosts(FSsh) != SSH_OK)
    emit progress(tr("Cannot save host key: %1").arg(sshError()));
  return true;
}

bool SftpWorker::authPublicKeyFile(const QString & file, QString & error)
{
  const QByteArray path = QDir::cleanPath(file.startsWith("~/") ? QDir::homePath() + file.mid(1) : file).toLocal8Bit();
  ssh_key key = nullptr;
  int rc = ssh_pki_import_privkey_file(path.constData(), nullptr, nullptr, nullptr, &key);
  if (rc != SSH_OK)
  {
    // Może klucz jest zaszyfrowany – zapytaj o hasło klucza (jak PuTTY/WinSCP)
    const QString pass = ask(tr("Key passphrase"),
                             tr("Passphrase for key '%1':").arg(QFileInfo(file).fileName()), false);
    if (pass.isNull())
    {
      error = tr("Unable to load private key file \"%1\".").arg(file);
      return false;
    }
    rc = ssh_pki_import_privkey_file(path.constData(), pass.toUtf8().constData(), nullptr, nullptr, &key);
    if (rc != SSH_OK)
    {
      error = tr("Unable to load private key file \"%1\".").arg(file);
      return false;
    }
  }
  emit progress(tr("Authenticating with public key \"%1\"...").arg(QFileInfo(file).fileName()));
  rc = ssh_userauth_publickey(FSsh, nullptr, key);
  ssh_key_free(key);
  return rc == SSH_AUTH_SUCCESS;
}

bool SftpWorker::authKeyboardInteractive()
{
  int rc = ssh_userauth_kbdint(FSsh, nullptr, nullptr);
  while (rc == SSH_AUTH_INFO)
  {
    const QString name = QString::fromUtf8(ssh_userauth_kbdint_getname(FSsh));
    const QString instr = QString::fromUtf8(ssh_userauth_kbdint_getinstruction(FSsh));
    const int n = ssh_userauth_kbdint_getnprompts(FSsh);
    for (int i = 0; i < n; ++i)
    {
      char echo = 0;
      const QString prompt = QString::fromUtf8(ssh_userauth_kbdint_getprompt(FSsh, i, &echo));
      const QString answer = ask(name.isEmpty() ? tr("Server prompt") : name,
                                 instr.isEmpty() ? prompt : instr + "\n\n" + prompt, echo);
      if (answer.isNull())
        return false;
      ssh_userauth_kbdint_setanswer(FSsh, i, answer.toUtf8().constData());
    }
    rc = ssh_userauth_kbdint(FSsh, nullptr, nullptr);
  }
  return rc == SSH_AUTH_SUCCESS;
}

bool SftpWorker::authenticate(const SessionData & d, QString & error)
{
  emit progress(tr("Authenticating..."));
  QString user = d.UserName;
  if (user.isEmpty())
  {
    user = ask(tr("Username"), tr("Username:"), true);
    if (user.isEmpty())
    {
      error = tr("Authentication canceled.");
      return false;
    }
    ssh_options_set(FSsh, SSH_OPTIONS_USER, user.toUtf8().constData());
  }
  emit progress(tr("Using username \"%1\".").arg(user));

  int rc = ssh_userauth_none(FSsh, nullptr);
  if (rc == SSH_AUTH_SUCCESS)
    return true;
  const int methods = ssh_userauth_list(FSsh, nullptr);

  if (methods & SSH_AUTH_METHOD_PUBLICKEY)
  {
    if (!d.PublicKeyFile.isEmpty())
    {
      if (authPublicKeyFile(d.PublicKeyFile, error))
        return true;
      if (!error.isEmpty())
        return false;
    }
    // Agent SSH i domyślne klucze z ~/.ssh
    if (ssh_userauth_publickey_auto(FSsh, nullptr, nullptr) == SSH_AUTH_SUCCESS)
      return true;
  }

  // Hasło: najpierw zapisane w sesji, potem pytanie (do 3 prób jak WinSCP)
  if (methods & (SSH_AUTH_METHOD_PASSWORD | SSH_AUTH_METHOD_INTERACTIVE))
  {
    QString password = d.Password;
    for (int attempt = 0; attempt < 3; ++attempt)
    {
      if (methods & SSH_AUTH_METHOD_PASSWORD)
      {
        if (password.isEmpty())
          password = ask(tr("Password"), tr("Password:"), false);
        if (password.isNull())
          break;
        emit progress(tr("Authenticating with pre-entered password."));
        if (ssh_userauth_password(FSsh, nullptr, password.toUtf8().constData()) == SSH_AUTH_SUCCESS)
          return true;
        emit progress(tr("Access denied."));
        password.clear();
      }
      else if (authKeyboardInteractive())
        return true;
      else
        break;
    }
  }
  error = tr("Authentication failed.") + "\n\n" +
          tr("Server offered these authentication methods: %1")
            .arg(QStringList{(methods & SSH_AUTH_METHOD_PUBLICKEY) ? "publickey" : "",
                             (methods & SSH_AUTH_METHOD_PASSWORD) ? "password" : "",
                             (methods & SSH_AUTH_METHOD_INTERACTIVE) ? "keyboard-interactive" : ""}
                   .filter(QRegularExpression(".+")).join(", "));
  return false;
}

void SftpWorker::list(const QString & path)
{
  if (!FSftp)
  {
    emit failed(path, tr("Not connected."));
    return;
  }
  const QByteArray p = path.toUtf8();
  sftp_dir dir = sftp_opendir(FSftp, p.constData());
  if (!dir)
  {
    const int code = sftp_get_error(FSftp);
    if (!ssh_is_connected(FSsh))
    {
      emit connectionLost(tr("Connection has been unexpectedly closed."));
      return;
    }
    // Jak WinSCP: "Error listing directory '...'." + status + kod
    emit failed(path, tr("Error listing directory '%1'.").arg(path) + "\n\n" + sftpStatus(code) + "\n" +
                        tr("Error code: %1").arg(code));
    return;
  }
  QVector<RemoteEntry> out;
  while (sftp_attributes a = sftp_readdir(FSftp, dir))
  {
    const QString name = QString::fromUtf8(a->name);
    if (name != "." && name != "..")
    {
      RemoteEntry e;
      e.Name = name;
      e.IsDir = a->type == SSH_FILEXFER_TYPE_DIRECTORY;
      e.IsLink = a->type == SSH_FILEXFER_TYPE_SYMLINK;
      e.Size = qint64(a->size);
      e.MTime = qint64(a->mtime64 ? a->mtime64 : a->mtime);
      e.Mode = a->permissions;
      e.Owner = a->owner ? QString::fromUtf8(a->owner) : QString::number(a->uid);
      e.Group = a->group ? QString::fromUtf8(a->group) : QString::number(a->gid);
      out.append(e);
    }
    sftp_attributes_free(a);
  }
  sftp_closedir(dir);

  // Dowiązania: cel i to, czy wskazuje na katalog (jak TSFTPFileSystem::ReadSymlink)
  for (RemoteEntry & e : out)
    if (e.IsLink)
    {
      const QByteArray full = FileSystem::join(path, e.Name).toUtf8();
      if (char * t = sftp_readlink(FSftp, full.constData()))
      {
        e.LinkTarget = QString::fromUtf8(t);
        ssh_string_free_char(t);
      }
      if (sftp_attributes st = sftp_stat(FSftp, full.constData()))
      {
        e.IsDir = st->type == SSH_FILEXFER_TYPE_DIRECTORY;
        if (!e.IsDir)
          e.Size = qint64(st->size);
        sftp_attributes_free(st);
      }
    }
  emit listed(path, out);
}

// ---------------------------------------------------------------------------
// Przesyłanie plików. Zachowanie jak domyślne TCopyParamType w WinSCP:
// tryb binarny, zachowanie czasu modyfikacji, pliki > 100 KB przez "<nazwa>.filepart"
// (ResumeSupport = rsSmart, ResumeThreshold = 100 KB), potem zmiana nazwy.
static constexpr int PipelineDepth = 16;   // równoległe żądania SFTP (wydajność na łączach z opóźnieniem)

QString SftpWorker::sftpErrorText(const QString & what, const QString & path)
{
  const int code = sftp_get_error(FSftp);
  return what.arg(path) + "\n\n" + sftpStatus(code) + "\n" + tr("Error code: %1").arg(code);
}

int SftpWorker::reportError(const QString & message)
{
  if (FSkipAllErrors)
    return 2;
  int answer = 0;
  QMetaObject::invokeMethod(FUi, "askError", Qt::BlockingQueuedConnection, qReturnArg(answer), message);
  if (answer == 3)
  {
    FSkipAllErrors = true;
    answer = 2;
  }
  return answer;
}

void SftpWorker::reportProgress(bool force)
{
  if (!force && FProgressTimer.isValid() && FProgressTimer.elapsed() < 150)
    return;
  FProgressTimer.restart();
  emit transferProgress(FProgress);
}

bool SftpWorker::confirmOverwrite(const PlanItem & item, bool remoteTarget, qint64 oldSize, qint64 oldMTime,
                                  bool & cancel)
{
  if (FOverwriteAll == 1) return true;
  if (FOverwriteAll == 2) return false;
  int answer = 4;
  QMetaObject::invokeMethod(FUi, "askOverwrite", Qt::BlockingQueuedConnection, qReturnArg(answer),
                            item.Dst, remoteTarget, item.Size, QDateTime::fromSecsSinceEpoch(item.MTime),
                            oldSize, QDateTime::fromSecsSinceEpoch(oldMTime));
  switch (answer)
  {
    case 0: return true;
    case 1: FOverwriteAll = 1; return true;
    case 2: return false;
    case 3: FOverwriteAll = 2; return false;
    default: cancel = true; return false;
  }
}

bool SftpWorker::planUpload(const QString & src, const QString & dstDir, QVector<PlanItem> & plan, int depth)
{
  const QFileInfo fi(src);
  if (!fi.exists())
    return true;  // np. zerwane dowiązanie – pomijamy jak WinSCP
  PlanItem item;
  item.Src = src;
  item.Dst = FileSystem::join(dstDir, fi.fileName());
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

bool SftpWorker::planDownload(const QString & src, const QString & dstDir, QVector<PlanItem> & plan, int depth)
{
  const QByteArray s = src.toUtf8();
  sftp_attributes a = sftp_stat(FSftp, s.constData());   // stat = podąża za dowiązaniami
  const QString name = src.mid(src.lastIndexOf('/') + 1);
  if (!a)
  {
    // zerwane dowiązanie / pętla / brak dostępu – zapytaj jak WinSCP
    const int answer = reportError(sftpErrorText(tr("Cannot get attributes of '%1'."), src));
    if (answer == 0) return false;
    if (answer == 1) return planDownload(src, dstDir, plan, depth);
    FSkipped << src;
    return true;
  }
  PlanItem item;
  item.Src = src;
  item.Dst = QDir(dstDir).filePath(name);
  item.MTime = qint64(a->mtime64 ? a->mtime64 : a->mtime);
  const bool dir = a->type == SSH_FILEXFER_TYPE_DIRECTORY;
  item.Size = dir ? 0 : qint64(a->size);
  sftp_attributes_free(a);
  plan.append(item);
  if (!dir)
    return true;
  plan.last().Dir = true;
  if (depth > 64)
    return true;

  sftp_dir d = sftp_opendir(FSftp, s.constData());
  if (!d)
  {
    const int answer = reportError(sftpErrorText(tr("Error listing directory '%1'."), src));
    if (answer == 1)
    {
      plan.removeLast();
      return planDownload(src, dstDir, plan, depth);
    }
    FSkipped << src;
    return answer != 0;
  }
  QStringList names;
  while (sftp_attributes c = sftp_readdir(FSftp, d))
  {
    const QString n = QString::fromUtf8(c->name);
    if (n != "." && n != "..")
      names.append(n);
    sftp_attributes_free(c);
  }
  sftp_closedir(d);
  names.sort();
  for (const QString & n : names)
    if (!planDownload(FileSystem::join(src, n), item.Dst, plan, depth + 1))
      return false;
  return true;
}

SftpWorker::Result SftpWorker::uploadFile(const PlanItem & item, QString & error)
{
  const QByteArray dst = item.Dst.toUtf8();
  if (sftp_attributes old = sftp_stat(FSftp, dst.constData()))
  {
    bool cancel = false;
    const bool ok = confirmOverwrite(item, true, qint64(old->size), qint64(old->mtime64 ? old->mtime64 : old->mtime), cancel);
    sftp_attributes_free(old);
    if (cancel) return Canceled;
    if (!ok) return Skipped;
  }

  QFile in(item.Src);
  if (!in.open(QIODevice::ReadOnly))
  {
    error = tr("Cannot open file '%1'.").arg(item.Src) + "\n\n" + in.errorString();
    return Failed;
  }
  const QString tmpName = item.Size > g_ResumeThreshold.load() ? item.Dst + ".filepart" : item.Dst;
  const QByteArray tmp = tmpName.toUtf8();
  sftp_file f = sftp_open(FSftp, tmp.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (!f)
  {
    error = sftpErrorText(tr("Cannot create remote file '%1'."), tmpName);
    return Failed;
  }

  sftp_limits_t lim = sftp_limits(FSftp);
  const size_t chunk = lim ? size_t(qMin<quint64>(lim->max_write_length, 256 * 1024)) : 32768;
  sftp_limits_free(lim);
  std::deque<sftp_aio> inflight;
  QByteArray buf(int(chunk), Qt::Uninitialized);
  Result result = Ok;
  bool eof = false;
  while (!eof || !inflight.empty())
  {
    while (!eof && inflight.size() < PipelineDepth)
    {
      const qint64 n = in.read(buf.data(), qint64(chunk));
      if (n <= 0) { eof = true; break; }
      sftp_aio aio = nullptr;
      if (sftp_aio_begin_write(f, buf.constData(), size_t(n), &aio) < 0)
      {
        error = sftpErrorText(tr("Error writing to file '%1'."), tmpName);
        result = Failed;
        eof = true;
        break;
      }
      inflight.push_back(aio);
    }
    if (inflight.empty())
      break;
    sftp_aio aio = inflight.front();
    inflight.pop_front();
    const ssize_t written = sftp_aio_wait_write(&aio);
    if (written < 0)
    {
      if (result == Ok)
      {
        error = sftpErrorText(tr("Error writing to file '%1'."), tmpName);
        result = Failed;
      }
      eof = true;
      continue;
    }
    FProgress.FileDone += written;
    FProgress.Done += written;
    reportProgress();
    if (result == Ok && canceled())
    {
      result = Canceled;
      eof = true;  // dokończ oczekujące żądania, potem posprzątaj
    }
  }
  sftp_close(f);
  if (result != Ok)
  {
    sftp_unlink(FSftp, tmp.constData());
    return result;
  }
  if (tmpName != item.Dst && sftp_rename(FSftp, tmp.constData(), dst.constData()) < 0)
  {
    // SFTP v3 nie nadpisuje przy rename – usuń stary plik i spróbuj ponownie
    sftp_unlink(FSftp, dst.constData());
    if (sftp_rename(FSftp, tmp.constData(), dst.constData()) < 0)
    {
      error = sftpErrorText(tr("Cannot rename file '%1'."), tmpName);
      return Failed;
    }
  }
  // PreserveTime = true
  struct timeval times[2];
  times[0].tv_sec = times[1].tv_sec = time_t(item.MTime);
  times[0].tv_usec = times[1].tv_usec = 0;
  sftp_utimes(FSftp, dst.constData(), times);
  return Ok;
}

SftpWorker::Result SftpWorker::downloadFile(const PlanItem & item, QString & error)
{
  QFileInfo existing(item.Dst);
  if (existing.exists())
  {
    bool cancel = false;
    const bool ok = confirmOverwrite(item, false, existing.size(), existing.lastModified().toSecsSinceEpoch(), cancel);
    if (cancel) return Canceled;
    if (!ok) return Skipped;
  }
  const QByteArray src = item.Src.toUtf8();
  sftp_file f = sftp_open(FSftp, src.constData(), O_RDONLY, 0);
  if (!f)
  {
    error = sftpErrorText(tr("Cannot open file '%1'."), item.Src);
    return Failed;
  }
  const QString tmpName = item.Size > g_ResumeThreshold.load() ? item.Dst + ".filepart" : item.Dst;
  QFile out(tmpName);
  if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
  {
    sftp_close(f);
    error = tr("Cannot create file '%1'.").arg(tmpName) + "\n\n" + out.errorString();
    return Failed;
  }

  sftp_limits_t lim = sftp_limits(FSftp);
  const size_t chunk = lim ? size_t(qMin<quint64>(lim->max_read_length, 256 * 1024)) : 32768;
  sftp_limits_free(lim);
  std::deque<sftp_aio> inflight;
  QByteArray buf(int(chunk), Qt::Uninitialized);
  qint64 requested = 0;
  Result result = Ok;
  bool eof = false;
  while (!eof || !inflight.empty())
  {
    // Rozmiar znany z planu – nie prosimy dalej niż koniec pliku (+1 żądanie, gdy plik urósł)
    while (!eof && inflight.size() < PipelineDepth && requested <= item.Size)
    {
      sftp_aio aio = nullptr;
      if (sftp_aio_begin_read(f, chunk, &aio) < 0)
      {
        error = sftpErrorText(tr("Error reading file '%1'."), item.Src);
        result = Failed;
        eof = true;
        break;
      }
      inflight.push_back(aio);
      requested += qint64(chunk);
    }
    if (inflight.empty())
      break;
    sftp_aio aio = inflight.front();
    inflight.pop_front();
    const ssize_t n = sftp_aio_wait_read(&aio, buf.data(), size_t(buf.size()));
    if (n < 0)
    {
      if (result == Ok)
      {
        error = sftpErrorText(tr("Error reading file '%1'."), item.Src);
        result = Failed;
      }
      eof = true;
      continue;
    }
    if (n == 0)
    {
      eof = true;
      continue;
    }
    if (result == Ok && out.write(buf.constData(), n) != n)
    {
      error = tr("Cannot write to file '%1'.").arg(tmpName) + "\n\n" + out.errorString();
      result = Failed;
      eof = true;
      continue;
    }
    FProgress.FileDone += n;
    FProgress.Done += n;
    reportProgress();
    if (n < ssize_t(chunk) && requested > item.Size)
      eof = true;  // krótka odpowiedź na ostatnie żądanie = koniec pliku
    if (result == Ok && canceled())
    {
      result = Canceled;
      eof = true;
    }
  }
  sftp_close(f);
  out.close();
  if (result != Ok)
  {
    QFile::remove(tmpName);
    return result;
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
  QFile done(item.Dst);
  if (done.open(QIODevice::ReadWrite))
    done.setFileTime(QDateTime::fromSecsSinceEpoch(item.MTime), QFileDevice::FileModificationTime);
  return Ok;
}

void SftpWorker::transfer(int id, bool upload, const QStringList & sources, const QString & targetDir, bool move,
                          bool noConfirm)
{
  FTransferId = id;
  FOverwriteAll = noConfirm ? 1 : 0;   // odsyłanie edytowanego pliku nadpisuje bez pytania
  FSkipAllErrors = false;
  FSkipped.clear();
  FProgress = TransferProgress();
  FProgress.Id = id;
  FProgressTimer.invalidate();
  if (!FSftp)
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
      emit transferFinished(id, QString(), true);
      return;
    }
  }
  for (const PlanItem & p : std::as_const(plan))
    if (!p.Dir)
    {
      FProgress.Total += p.Size;
      ++FProgress.FilesTotal;
    }
  reportProgress(true);

  // 2. Przesyłanie
  QStringList & skipped = FSkipped;
  for (const PlanItem & item : std::as_const(plan))
  {
    if (canceled())
    {
      emit transferFinished(id, QString(), true);
      return;
    }
    FProgress.File = item.Src;
    FProgress.FileDone = 0;
    FProgress.FileSize = item.Size;
    reportProgress(true);

    for (;;)
    {
      QString error;
      Result r = Ok;
      if (item.Dir)
      {
        if (upload)
        {
          const QByteArray d = item.Dst.toUtf8();
          if (sftp_mkdir(FSftp, d.constData(), 0755) < 0)
          {
            sftp_attributes a = sftp_stat(FSftp, d.constData());
            const bool isDir = a && a->type == SSH_FILEXFER_TYPE_DIRECTORY;
            if (a) sftp_attributes_free(a);
            if (!isDir)
            {
              error = sftpErrorText(tr("Cannot create remote directory '%1'."), item.Dst);
              r = Failed;
            }
          }
        }
        else if (!QDir().mkpath(item.Dst))
        {
          error = tr("Cannot create directory '%1'.").arg(item.Dst);
          r = Failed;
        }
      }
      else
      {
        const qint64 before = FProgress.Done;
        r = upload ? uploadFile(item, error) : downloadFile(item, error);
        if (r != Ok)
          FProgress.Done = before;  // nieudany/pominięty plik nie liczy się do przesłanych
      }

      if (r == Canceled)
      {
        emit transferFinished(id, QString(), true);
        return;
      }
      if (r == Failed)
      {
        if (!ssh_is_connected(FSsh))
        {
          emit transferFinished(id, tr("Connection has been unexpectedly closed."), false);
          return;
        }
        const int answer = reportError(error);
        if (answer == 1) continue;           // Retry
        if (answer == 0)                     // Abort
        {
          emit transferFinished(id, QString(), true);
          return;
        }
        skipped << item.Src;                 // Skip
      }
      break;
    }
    if (!item.Dir)
    {
      ++FProgress.FilesDone;
      // Move ("Upload and Delete" / "Download and Delete"): usuń oryginał po udanym przesłaniu
      if (move && !skipped.contains(item.Src))
      {
        const bool deleted = upload ? QFile::remove(item.Src)
                                    : sftp_unlink(FSftp, item.Src.toUtf8().constData()) == 0;
        if (!deleted)
          skipped << item.Src;
      }
    }
  }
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
      if (!clean)
        continue;
      const bool removed = upload ? QDir().rmdir(d.Src) : sftp_rmdir(FSftp, d.Src.toUtf8().constData()) == 0;
      if (!removed)
        skipped << d.Src;
    }
  }
  reportProgress(true);
  emit transferFinished(id, skipped.isEmpty() ? QString()
                                              : tr("%n file(s) skipped:", nullptr, int(skipped.size())) + "\n" +
                                                  skipped.mid(0, 10).join('\n'),
                        false);
}


// ---------------------------------------------------------------------------
// Operacje na plikach (TSFTPFileSystem::DeleteFile, RenameFile, CreateDirectory, ChangeFileProperties)
SftpWorker::OpResult SftpWorker::withRetry(const std::function<bool()> & op, const QString & what, const QString & path)
{
  for (;;)
  {
    if (op())
      return OpOk;
    if (!ssh_is_connected(FSsh))
      return OpAbort;
    const int answer = reportError(sftpErrorText(what, path));
    if (answer == 1) continue;
    return answer == 0 ? OpAbort : OpSkip;
  }
}

SftpWorker::OpResult SftpWorker::removeRecursive(const QString & path, int depth)
{
  const QByteArray p = path.toUtf8();
  sftp_attributes a = sftp_lstat(FSftp, p.constData());   // lstat: dowiązań nie śledzimy
  const bool dir = a && a->type == SSH_FILEXFER_TYPE_DIRECTORY;
  if (a) sftp_attributes_free(a);
  if (dir && depth < 64)
  {
    if (sftp_dir d = sftp_opendir(FSftp, p.constData()))
    {
      QStringList names;
      while (sftp_attributes c = sftp_readdir(FSftp, d))
      {
        const QString n = QString::fromUtf8(c->name);
        if (n != "." && n != "..") names << n;
        sftp_attributes_free(c);
      }
      sftp_closedir(d);
      for (const QString & n : names)
        if (removeRecursive(FileSystem::join(path, n), depth + 1) == OpAbort)
          return OpAbort;
    }
    return withRetry([&] { return sftp_rmdir(FSftp, p.constData()) == 0; }, tr("Error deleting file '%1'."), path);
  }
  return withRetry([&] { return sftp_unlink(FSftp, p.constData()) == 0; }, tr("Error deleting file '%1'."), path);
}

void SftpWorker::remove(int id, const QStringList & paths)
{
  FSkipAllErrors = false;
  for (const QString & p : paths)
    if (removeRecursive(p, 0) == OpAbort)
      break;
  emit operationFinished(id, ssh_is_connected(FSsh) ? QString() : tr("Connection has been unexpectedly closed."));
}

void SftpWorker::rename(int id, const QString & from, const QString & to)
{
  const QByteArray t = to.toUtf8();
  if (sftp_attributes a = sftp_lstat(FSftp, t.constData()))
  {
    sftp_attributes_free(a);
    emit operationFinished(id, tr("File or folder '%1' already exists.").arg(to.mid(to.lastIndexOf('/') + 1)));
    return;
  }
  if (sftp_rename(FSftp, from.toUtf8().constData(), t.constData()) < 0)
    emit operationFinished(id, sftpErrorText(tr("Error renaming file '%1' to '%2'.").arg(from, "%1"), to));
  else
    emit operationFinished(id, QString());
}

void SftpWorker::mkdir(int id, const QString & path, int mode)
{
  const QByteArray p = path.toUtf8();
  if (sftp_mkdir(FSftp, p.constData(), mode < 0 ? 0755 : mode_t(mode)) < 0)
  {
    emit operationFinished(id, sftpErrorText(tr("Error creating folder '%1'."), path));
    return;
  }
  if (mode >= 0)
    sftp_chmod(FSftp, p.constData(), mode_t(mode));   // serwer stosuje umask przy mkdir
  emit operationFinished(id, QString());
}

SftpWorker::OpResult SftpWorker::chmodRecursive(const QString & path, quint32 setBits, quint32 clearBits,
                                                bool recursive, bool addX, int depth)
{
  const QByteArray p = path.toUtf8();
  sftp_attributes a = sftp_lstat(FSftp, p.constData());
  if (!a)
    return withRetry([] { return false; }, tr("Cannot get attributes of '%1'."), path);
  const bool link = a->type == SSH_FILEXFER_TYPE_SYMLINK;
  const bool dir = a->type == SSH_FILEXFER_TYPE_DIRECTORY;
  quint32 m = (a->permissions & 07777 & ~clearBits) | setBits;
  sftp_attributes_free(a);
  if (link)
    return OpOk;   // jak WinSCP: uprawnień dowiązań nie zmieniamy
  if (addX && dir)
    m |= ((m & 0444) >> 2);
  const OpResult r = withRetry([&] { return sftp_chmod(FSftp, p.constData(), mode_t(m)) == 0; },
                               tr("Error changing properties of file '%1'."), path);
  if (r == OpAbort || !recursive || !dir || depth >= 64)
    return r;
  if (sftp_dir d = sftp_opendir(FSftp, p.constData()))
  {
    QStringList names;
    while (sftp_attributes c = sftp_readdir(FSftp, d))
    {
      const QString n = QString::fromUtf8(c->name);
      if (n != "." && n != "..") names << n;
      sftp_attributes_free(c);
    }
    sftp_closedir(d);
    for (const QString & n : names)
      if (chmodRecursive(FileSystem::join(path, n), setBits, clearBits, true, addX, depth + 1) == OpAbort)
        return OpAbort;
  }
  return OpOk;
}

void SftpWorker::chmod(int id, const QStringList & paths, quint32 setBits, quint32 clearBits, bool recursive, bool addX)
{
  FSkipAllErrors = false;
  for (const QString & p : paths)
    if (chmodRecursive(p, setBits, clearBits, recursive, addX, 0) == OpAbort)
      break;
  emit operationFinished(id, QString());
}

void SftpWorker::sizeRecursive(const QString & path, qint64 & bytes, int & files, int & dirs, int depth)
{
  const QByteArray p = path.toUtf8();
  sftp_attributes a = sftp_lstat(FSftp, p.constData());
  if (!a)
    return;
  const bool dir = a->type == SSH_FILEXFER_TYPE_DIRECTORY;
  if (!dir)
  {
    bytes += qint64(a->size);
    ++files;
    sftp_attributes_free(a);
    return;
  }
  sftp_attributes_free(a);
  ++dirs;
  if (depth >= 64)
    return;
  if (sftp_dir d = sftp_opendir(FSftp, p.constData()))
  {
    QStringList names;
    while (sftp_attributes c = sftp_readdir(FSftp, d))
    {
      const QString n = QString::fromUtf8(c->name);
      if (n != "." && n != "..") names << n;
      sftp_attributes_free(c);
    }
    sftp_closedir(d);
    for (const QString & n : names)
      sizeRecursive(FileSystem::join(path, n), bytes, files, dirs, depth + 1);
  }
}

void SftpWorker::calcSize(int id, const QStringList & paths)
{
  qint64 bytes = 0;
  int files = 0, dirs = 0;
  for (const QString & p : paths)
    sizeRecursive(p, bytes, files, dirs, 0);
  emit sizeCalculated(id, bytes, files, dirs);
}


// ---------------------------------------------------------------------------
// Synchronizacja: zbieranie listy kontrolnej i jej wykonanie (TTerminal::SynchronizeApply)
bool SftpWorker::listRemoteForSync(const QString & dir, QVector<SyncFileInfo> & out, QString & error)
{
  const QByteArray p = dir.toUtf8();
  sftp_dir d = sftp_opendir(FSftp, p.constData());
  if (!d)
  {
    error = sftpErrorText(tr("Error listing directory '%1'."), dir);
    return false;
  }
  QVector<SyncFileInfo> links;
  while (sftp_attributes a = sftp_readdir(FSftp, d))
  {
    const QString n = QString::fromUtf8(a->name);
    if (n != "." && n != "..")
    {
      SyncFileInfo f;
      f.Name = n;
      f.IsDir = a->type == SSH_FILEXFER_TYPE_DIRECTORY;
      f.Size = qint64(a->size);
      f.MTime = qint64(a->mtime64 ? a->mtime64 : a->mtime);
      (a->type == SSH_FILEXFER_TYPE_SYMLINK ? links : out).append(f);
    }
    sftp_attributes_free(a);
  }
  sftp_closedir(d);
  // Dowiązania: według celu (jak WinSCP); zerwane i pętle pomijamy
  for (SyncFileInfo f : std::as_const(links))
    if (sftp_attributes st = sftp_stat(FSftp, FileSystem::join(dir, f.Name).toUtf8().constData()))
    {
      f.IsDir = st->type == SSH_FILEXFER_TYPE_DIRECTORY;
      f.Size = f.IsDir ? 0 : qint64(st->size);
      f.MTime = qint64(st->mtime64 ? st->mtime64 : st->mtime);
      sftp_attributes_free(st);
      out.append(f);
    }
  return true;
}

void SftpWorker::syncCollect(int id, const SyncParams & params, const QString & localDir, const QString & remoteDir)
{
  FTransferId = id;
  QVector<SyncItem> items;
  QString error;
  const bool ok = collectSynchronization(
    params, localDir, remoteDir, &listLocalDirectory,
    [this](const QString & d, QVector<SyncFileInfo> & o, QString & e) { return listRemoteForSync(d, o, e); },
    [this] { return canceled(); }, items, error);
  emit syncCollected(id, items, ok ? QString() : error, !ok && canceled());
}

void SftpWorker::syncExecute(int id, const QVector<SyncItem> & items, bool timestamp)
{
  FTransferId = id;
  FOverwriteAll = 1;   // synchronizacja nadpisuje bez pytania (spNoConfirmation)
  FSkipAllErrors = false;
  FSkipped.clear();
  FProgress = TransferProgress();
  FProgress.Id = id;
  FProgressTimer.invalidate();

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
      emit transferFinished(id, QString(), true);
      return;
    }
    FProgress.File = it.isDownload() || it.Act == SyncItem::DeleteRemote ? it.remotePath() : it.localPath();
    FProgress.FileDone = 0;
    FProgress.FileSize = 0;
    reportProgress(true);

    if (timestamp && (it.isUpload() || it.isDownload()))
    {
      // "Synchronize timestamps": czas modyfikacji strony docelowej = czas źródła
      if (it.isUpload())
      {
        struct timeval times[2];
        times[0].tv_sec = times[1].tv_sec = time_t(it.LocalTime);
        times[0].tv_usec = times[1].tv_usec = 0;
        withRetry([&] { return sftp_utimes(FSftp, it.remotePath().toUtf8().constData(), times) == 0; },
                  tr("Cannot set attributes of file '%1'."), it.remotePath());
      }
      else
      {
        QFile f(it.localPath());
        if (!(f.open(QIODevice::ReadWrite) &&
              f.setFileTime(QDateTime::fromSecsSinceEpoch(it.RemoteTime), QFileDevice::FileModificationTime)))
          FSkipped << it.localPath();
      }
      continue;
    }
    if (it.Act == SyncItem::DeleteRemote)
    {
      if (removeRecursive(it.remotePath(), 0) == OpAbort)
      {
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
        Result r = Ok;
        if (p.Dir)
        {
          if (it.isUpload())
          {
            const QByteArray d = p.Dst.toUtf8();
            if (sftp_mkdir(FSftp, d.constData(), 0755) < 0)
            {
              sftp_attributes a = sftp_stat(FSftp, d.constData());
              const bool isDir = a && a->type == SSH_FILEXFER_TYPE_DIRECTORY;
              if (a) sftp_attributes_free(a);
              if (!isDir) { error = sftpErrorText(tr("Cannot create remote directory '%1'."), p.Dst); r = Failed; }
            }
          }
          else if (!QDir().mkpath(p.Dst))
          {
            error = tr("Cannot create directory '%1'.").arg(p.Dst);
            r = Failed;
          }
        }
        else
        {
          const qint64 before = FProgress.Done;
          FProgress.File = p.Src;
          FProgress.FileDone = 0;
          FProgress.FileSize = p.Size;
          r = it.isUpload() ? uploadFile(p, error) : downloadFile(p, error);
          if (r != Ok)
            FProgress.Done = before;
          else
            ++FProgress.FilesDone;
        }
        if (r == Canceled)
        {
          emit transferFinished(id, QString(), true);
          return;
        }
        if (r == Failed)
        {
          if (!ssh_is_connected(FSsh))
          {
            emit transferFinished(id, tr("Connection has been unexpectedly closed."), false);
            return;
          }
          const int answer = reportError(error);
          if (answer == 1) continue;
          if (answer == 0)
          {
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
  emit transferFinished(id, FSkipped.isEmpty() ? QString()
                                               : tr("%n file(s) skipped:", nullptr, int(FSkipped.size())) + "\n" +
                                                   FSkipped.mid(0, 10).join('\n'),
                        false);
}

// ---------------------------------------------------------------------------
SftpFileSystem::SftpFileSystem(QWidget * dialogParent, QObject * parent)
  : FileSystem(parent), FDialogParent(dialogParent), FThread(new QThread(this)), FWorker(new SftpWorker(this))
{
  qRegisterMetaType<SessionData>();
  qRegisterMetaType<QVector<RemoteEntry>>();
  qRegisterMetaType<TransferProgress>();
  qRegisterMetaType<SyncParams>();
  qRegisterMetaType<SyncItem>();
  qRegisterMetaType<QVector<SyncItem>>();
  FWorker->moveToThread(FThread);
  connect(FThread, &QThread::finished, FWorker, &QObject::deleteLater);
  connect(FWorker, &SftpWorker::progress, this, &SftpFileSystem::progress);
  connect(FWorker, &SftpWorker::opened, this, [this](const QString & home, const QString & proto) {
    FHome = home;
    FProtocolName = proto;
    emit opened(home);
  });
  connect(FWorker, &SftpWorker::openFailed, this, &SftpFileSystem::openFailed);
  connect(FWorker, &SftpWorker::listed, this, &SftpFileSystem::onListed);
  connect(FWorker, &SftpWorker::failed, this, &SftpFileSystem::failed);
  connect(FWorker, &SftpWorker::connectionLost, this, &SftpFileSystem::connectionLost);
  connect(FWorker, &SftpWorker::transferProgress, this, &SftpFileSystem::transferProgress);
  connect(FWorker, &SftpWorker::transferFinished, this, &SftpFileSystem::transferFinished);
  connect(FWorker, &SftpWorker::operationFinished, this, &FileSystem::operationFinished);
  connect(FWorker, &SftpWorker::sizeCalculated, this, &FileSystem::sizeCalculated);
  connect(FWorker, &SftpWorker::syncCollected, this, &SftpFileSystem::syncCollected);
  FThread->start();
}

SftpFileSystem::~SftpFileSystem()
{
  QMetaObject::invokeMethod(FWorker, "close", Qt::BlockingQueuedConnection);
  FThread->quit();
  FThread->wait();
}

void SftpFileSystem::open(const SessionData & data)
{
  FSession = data;
  QMetaObject::invokeMethod(FWorker, "open", Qt::QueuedConnection, Q_ARG(SessionData, data));
}

void SftpFileSystem::close()
{
  QMetaObject::invokeMethod(FWorker, "close", Qt::QueuedConnection);
}

int SftpFileSystem::transfer(bool upload, const QStringList & sources, const QString & targetDir, bool move,
                             bool noConfirm)
{
  const int id = FNextTransferId++;
  QMetaObject::invokeMethod(FWorker, "transfer", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(bool, upload),
                            Q_ARG(QStringList, sources), Q_ARG(QString, targetDir), Q_ARG(bool, move),
                            Q_ARG(bool, noConfirm));
  return id;
}

int SftpFileSystem::remove(const QStringList & paths)
{
  const int id = nextOperationId();
  QMetaObject::invokeMethod(FWorker, "remove", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(QStringList, paths));
  return id;
}

int SftpFileSystem::rename(const QString & from, const QString & to)
{
  const int id = nextOperationId();
  QMetaObject::invokeMethod(FWorker, "rename", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(QString, from),
                            Q_ARG(QString, to));
  return id;
}

int SftpFileSystem::createDirectory(const QString & path, int mode)
{
  const int id = nextOperationId();
  QMetaObject::invokeMethod(FWorker, "mkdir", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(QString, path),
                            Q_ARG(int, mode));
  return id;
}

int SftpFileSystem::changeMode(const QStringList & paths, quint32 setBits, quint32 clearBits, bool recursive, bool addX)
{
  const int id = nextOperationId();
  QMetaObject::invokeMethod(FWorker, "chmod", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(QStringList, paths),
                            Q_ARG(quint32, setBits), Q_ARG(quint32, clearBits), Q_ARG(bool, recursive),
                            Q_ARG(bool, addX));
  return id;
}

int SftpFileSystem::calculateSize(const QStringList & paths)
{
  const int id = nextOperationId();
  QMetaObject::invokeMethod(FWorker, "calcSize", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(QStringList, paths));
  return id;
}

int SftpFileSystem::synchronizeCollect(const SyncParams & params, const QString & localDir, const QString & remoteDir)
{
  const int id = FNextTransferId++;
  QMetaObject::invokeMethod(FWorker, "syncCollect", Qt::QueuedConnection, Q_ARG(int, id), Q_ARG(SyncParams, params),
                            Q_ARG(QString, localDir), Q_ARG(QString, remoteDir));
  return id;
}

int SftpFileSystem::synchronizeExecute(const QVector<SyncItem> & items, bool timestamp)
{
  const int id = FNextTransferId++;
  QMetaObject::invokeMethod(FWorker, "syncExecute", Qt::QueuedConnection, Q_ARG(int, id),
                            Q_ARG(QVector<SyncItem>, items), Q_ARG(bool, timestamp));
  return id;
}

void SftpFileSystem::cancelTransfer(int id)
{
  FWorker->FCancelId.store(id);
}

void SftpFileSystem::list(const QString & path)
{
  QMetaObject::invokeMethod(FWorker, "list", Qt::QueuedConnection, Q_ARG(QString, path));
}

void SftpFileSystem::onListed(const QString & path, const QVector<RemoteEntry> & entries)
{
  QVector<DirEntry> out;
  out.reserve(entries.size());
  for (const RemoteEntry & r : entries)
  {
    DirEntry e;
    e.Name = r.Name;
    e.IsDir = r.IsDir;
    e.IsLink = r.IsLink;
    e.IsHidden = r.Name.startsWith('.');
    e.Size = r.IsDir ? 0 : r.Size;
    e.Modified = QDateTime::fromSecsSinceEpoch(r.MTime);
    e.Mode = r.Mode & 07777;
    e.Rights = DirModel::rightsFromMode(r.Mode);
    e.Owner = r.Owner;
    e.Group = r.Group;
    e.LinkTarget = r.LinkTarget;
    e.Type = DirModel::typeForName(r.Name, r.IsDir);
    e.Icon = DirModel::iconForName(r.Name, r.IsDir, r.IsLink);
    out.append(e);
  }
  emit listed(path, out);
}

// Okno klucza hosta złożone z tych samych napisów co w WinSCP 6 (HOSTKEY_* w TextsCore1.rc),
// więc tłumaczy się razem z resztą. Zwraca 0 = anuluj, 1 = połącz raz, 2 = akceptuj/aktualizuj.
int SftpFileSystem::askHostKey(const QString & host, const QString & keyType, const QString & fingerprint,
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

  QMessageBox box(FDialogParent);
  box.setWindowTitle(tr("Warning"));
  box.setIcon(QMessageBox::Warning);
  box.setText("<b>" + (changed ? tr("Warning – Potential security breach!")
                               : tr("Continue connecting to an unknown server and add its host key to a cache?"))
                        .toHtmlEscaped() + "</b>");
  box.setInformativeText(info);
  QPushButton * accept = box.addButton(acceptText, QMessageBox::AcceptRole);
  QPushButton * once = box.addButton(onceText, QMessageBox::ActionRole);
  QPushButton * cancel = box.addButton(cancelText, QMessageBox::RejectRole);
  box.setDefaultButton(changed ? cancel : accept);
  box.exec();
  if (box.clickedButton() == accept) return 2;
  if (box.clickedButton() == once) return 1;
  return 0;
}

QString SftpFileSystem::askPassword(const QString & title, const QString & prompt, bool echo)
{
  bool ok = false;
  const QString s = QInputDialog::getText(FDialogParent, title, prompt,
                                          echo ? QLineEdit::Normal : QLineEdit::Password, QString(), &ok);
  return ok ? s : QString();
}

// Okno "Confirm" z FILE_OVERWRITE / LOCAL_FILE_OVERWRITE2 / REMOTE_FILE_OVERWRITE2 w WinSCP
int SftpFileSystem::askOverwrite(const QString & fileName, bool remoteTarget, qint64 newSize, const QDateTime & newTime,
                                 qint64 oldSize, const QDateTime & oldTime)
{
  const QLocale l;
  const QString name = fileName.mid(fileName.lastIndexOf('/') + 1);
  QMessageBox box(FDialogParent);
  box.setWindowTitle(tr("Confirm"));
  box.setIcon(QMessageBox::Question);
  // REMOTE_FILE_OVERWRITE2 / LOCAL_FILE_OVERWRITE2 ("**Nagłówek**\n\nOpis") + FILE_OVERWRITE_DETAILS
  const QString full = (remoteTarget ? tr("Overwrite remote file '%1'?\n\nDestination directory already contains file "
                                          "'%2'.\nChoose, if you want to overwrite the file or skip this transfer and "
                                          "keep existing file.")
                                     : tr("Overwrite local file '%1'?\n\nDestination directory already contains file "
                                          "'%2'.\nChoose, if you want to overwrite the file or skip this transfer and "
                                          "keep existing file."))
                         .arg(name, name);
  box.setText("<b>" + full.section("\n\n", 0, 0).toHtmlEscaped() + "</b>");
  box.setInformativeText(full.section("\n\n", 1) + "\n\n" +
                         tr("%1\n \nNew:      \t%2 bytes, %3\nExisting: \t%4 bytes, %5")
                           .arg(QString(), l.toString(newSize), l.toString(newTime, QLocale::ShortFormat),
                                l.toString(oldSize), l.toString(oldTime, QLocale::ShortFormat)).trimmed());
  QPushButton * yes = box.addButton(tr("&Yes"), QMessageBox::YesRole);
  QPushButton * yesAll = box.addButton(tr("Yes to &All"), QMessageBox::YesRole);
  QPushButton * no = box.addButton(tr("&No"), QMessageBox::NoRole);
  QPushButton * noAll = box.addButton(tr("N&o to All"), QMessageBox::NoRole);
  box.addButton(QMessageBox::Cancel);
  box.setDefaultButton(yes);
  box.exec();
  if (box.clickedButton() == yes) return 0;
  if (box.clickedButton() == yesAll) return 1;
  if (box.clickedButton() == no) return 2;
  if (box.clickedButton() == noAll) return 3;
  return 4;
}

int SftpFileSystem::askError(const QString & message)
{
  QMessageBox box(FDialogParent);
  box.setWindowTitle(tr("Error"));
  box.setIcon(QMessageBox::Critical);
  box.setText(message);
  QPushButton * abort = box.addButton(tr("&Abort"), QMessageBox::RejectRole);
  QPushButton * retry = box.addButton(tr("&Retry"), QMessageBox::AcceptRole);
  QPushButton * skip = box.addButton(tr("&Skip"), QMessageBox::AcceptRole);
  QPushButton * skipAll = box.addButton(tr("Ski&p all"), QMessageBox::AcceptRole);
  box.setDefaultButton(skip);
  box.exec();
  if (box.clickedButton() == retry) return 1;
  if (box.clickedButton() == skip) return 2;
  if (box.clickedButton() == skipAll) return 3;
  Q_UNUSED(abort);
  return 0;
}

#include "sftpfilesystem.moc"
