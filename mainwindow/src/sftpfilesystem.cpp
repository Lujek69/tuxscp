// SPDX-License-Identifier: GPL-3.0-or-later
#include "sftpfilesystem.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QThread>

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

signals:
  void progress(const QString & message);
  void opened(const QString & home, const QString & protocolName);
  void openFailed(const QString & message);
  void listed(const QString & path, const QVector<RemoteEntry> & entries);
  void failed(const QString & path, const QString & message);
  void connectionLost(const QString & message);

private:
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
SftpFileSystem::SftpFileSystem(QWidget * dialogParent, QObject * parent)
  : FileSystem(parent), FDialogParent(dialogParent), FThread(new QThread(this)), FWorker(new SftpWorker(this))
{
  qRegisterMetaType<SessionData>();
  qRegisterMetaType<QVector<RemoteEntry>>();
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

// Odpowiednik okna "Warning – Continue connecting to an unknown server…" z WinSCP.
// Zwraca 0 = anuluj, 1 = połącz raz, 2 = akceptuj i zapisz w known_hosts.
int SftpFileSystem::askHostKey(const QString & host, const QString & keyType, const QString & fingerprint,
                               bool changed)
{
  QMessageBox box(FDialogParent);
  box.setWindowTitle(tr("Warning"));
  box.setIcon(QMessageBox::Warning);
  if (changed)
  {
    box.setText(tr("<b>WARNING – POTENTIAL SECURITY BREACH!</b>"));
    box.setInformativeText(
      tr("The server's host key does not match the one cached for %1. This means that either the server "
         "administrator has changed the host key, the server presents different key under certain circumstance, "
         "or you have actually connected to another computer pretending to be the server.\n\n"
         "The new %2 key details are:\nSHA-256 fingerprint: %3\n\n"
         "If you were expecting this change, trust the new key and want to continue connecting to the server, "
         "either press Update to update cache, or press Add to add the new key to the cache while keeping the "
         "old one(s). Otherwise press Cancel.").arg(host, keyType, fingerprint));
  }
  else
  {
    box.setText(tr("<b>Continue connecting to an unknown server and add its host key to a cache?</b>"));
    box.setInformativeText(
      tr("The server's host key was not found in the cache. You have no guarantee that the server is the "
         "computer you think it is.\n\nThe server's %1 key details are:\n\nSHA-256 fingerprint: %2\n\n"
         "If you trust this host, press Accept. To connect without adding host key to the cache, press "
         "Connect Once. To abandon the connection press Cancel.").arg(keyType, fingerprint));
  }
  QPushButton * accept = box.addButton(changed ? tr("&Update") : tr("&Accept"), QMessageBox::AcceptRole);
  QPushButton * once = box.addButton(tr("Connect &Once"), QMessageBox::ActionRole);
  QPushButton * cancel = box.addButton(QMessageBox::Cancel);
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

#include "sftpfilesystem.moc"
