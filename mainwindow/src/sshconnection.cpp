// SPDX-License-Identifier: GPL-3.0-or-later
#include "sshconnection.h"
#include "ppkkey.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QRandomGenerator>

#include <cerrno>
#include <cstring>
#include <netdb.h>

namespace {
QString tr(const char * s) { return QCoreApplication::translate("RemoteWorker", s); }
}

QString shellQuote(const QString & s)
{
  QString q = s;
  q.replace('\'', "'\\''");
  return '\'' + q + '\'';
}

void SshConnection::close()
{
  if (FShell)
  {
    ssh_channel_close(FShell);
    ssh_channel_free(FShell);
    FShell = nullptr;
  }
  if (FSsh)
  {
    if (ssh_is_connected(FSsh))
      ssh_disconnect(FSsh);
    ssh_free(FSsh);
    FSsh = nullptr;
  }
}

bool SshConnection::open(const SessionData & d, const RemoteBackend::Callbacks & cb, QString & error)
{
  close();
  FCb = cb;
  FCb.Progress(tr("Searching for host..."));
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

  FCb.Progress(tr("Connecting to host..."));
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
    close();
    return false;
  }
  if (!verifyHostKey(d, error) || !authenticate(d, error))
  {
    close();
    return false;
  }
  return true;
}

bool SshConnection::verifyHostKey(const SessionData & d, QString & error)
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
  const int answer = FCb.HostKey(QString("%1:%2").arg(d.HostName).arg(d.PortNumber), keyType, fingerprint, changed);
  if (answer == 0)
  {
    error = tr("Host key wasn't verified!");
    return false;
  }
  if (answer == 2 && ssh_session_update_known_hosts(FSsh) != SSH_OK)
    FCb.Progress(tr("Cannot save host key: %1").arg(sshError()));
  return true;
}

bool SshConnection::authPublicKeyFile(const QString & file, QString & error)
{
  const QByteArray path = QDir::cleanPath(file.startsWith("~/") ? QDir::homePath() + file.mid(1) : file).toLocal8Bit();
  ssh_key key = nullptr;
  int rc = SSH_ERROR;
  QFile f(QString::fromLocal8Bit(path));
  QByteArray contents;
  if (f.open(QIODevice::ReadOnly))
    contents = f.read(1024 * 1024);
  if (Ppk::isPpk(contents))
  {
    // Klucz PuTTY (domyślny format WinSCP) – konwersja w pamięci do formatu OpenSSH
    Ppk::Info info;
    QString pass, pemError;
    if (!Ppk::readInfo(contents, info, pemError))
    {
      error = pemError.arg(file);
      return false;
    }
    QByteArray pem;
    for (int attempt = 0;; ++attempt)
    {
      if (info.Encrypted)
      {
        pass = FCb.Ask(tr("Key passphrase"), tr("Passphrase for key '%1':").arg(info.Comment), false);
        if (pass.isNull())
        {
          error = tr("Authentication canceled.");
          return false;
        }
      }
      if (Ppk::toOpenSsh(contents, pass, pem, pemError))
        break;
      if (!info.Encrypted || attempt >= 2 || pemError != tr("Wrong passphrase."))
      {
        error = pemError.arg(file);
        return false;
      }
      FCb.Progress(pemError);
    }
    rc = ssh_pki_import_privkey_base64(pem.constData(), nullptr, nullptr, nullptr, &key);
    pem.fill('\0');
    if (rc != SSH_OK)
    {
      error = tr("Unable to load private key file \"%1\".").arg(file) + "\n" + info.Algorithm;
      return false;
    }
  }
  else
    rc = ssh_pki_import_privkey_file(path.constData(), nullptr, nullptr, nullptr, &key);
  if (rc != SSH_OK)
  {
    // Może klucz jest zaszyfrowany – zapytaj o hasło klucza (jak PuTTY/WinSCP)
    const QString pass = FCb.Ask(tr("Key passphrase"), tr("Passphrase for key '%1':").arg(QFileInfo(file).fileName()),
                                 false);
    if (pass.isNull() ||
        ssh_pki_import_privkey_file(path.constData(), pass.toUtf8().constData(), nullptr, nullptr, &key) != SSH_OK)
    {
      error = tr("Unable to load private key file \"%1\".").arg(file);
      return false;
    }
  }
  FCb.Progress(tr("Authenticating with public key \"%1\"...").arg(QFileInfo(file).fileName()));
  rc = ssh_userauth_publickey(FSsh, nullptr, key);
  ssh_key_free(key);
  return rc == SSH_AUTH_SUCCESS;
}

bool SshConnection::authKeyboardInteractive()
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
      const QString answer = FCb.Ask(name.isEmpty() ? tr("Server prompt") : name,
                                     instr.isEmpty() ? prompt : instr + "\n\n" + prompt, echo);
      if (answer.isNull())
        return false;
      ssh_userauth_kbdint_setanswer(FSsh, i, answer.toUtf8().constData());
    }
    rc = ssh_userauth_kbdint(FSsh, nullptr, nullptr);
  }
  return rc == SSH_AUTH_SUCCESS;
}

bool SshConnection::authenticate(const SessionData & d, QString & error)
{
  FCb.Progress(tr("Authenticating..."));
  QString user = d.UserName;
  if (user.isEmpty())
  {
    user = FCb.Ask(tr("Username"), tr("Username:"), true);
    if (user.isEmpty())
    {
      error = tr("Authentication canceled.");
      return false;
    }
    ssh_options_set(FSsh, SSH_OPTIONS_USER, user.toUtf8().constData());
  }
  FCb.Progress(tr("Using username \"%1\".").arg(user));

  if (ssh_userauth_none(FSsh, nullptr) == SSH_AUTH_SUCCESS)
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
    if (ssh_userauth_publickey_auto(FSsh, nullptr, nullptr) == SSH_AUTH_SUCCESS)   // agent i ~/.ssh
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
          password = FCb.Ask(tr("Password"), tr("Password:"), false);
        if (password.isNull())
          break;
        FCb.Progress(tr("Authenticating with pre-entered password."));
        if (ssh_userauth_password(FSsh, nullptr, password.toUtf8().constData()) == SSH_AUTH_SUCCESS)
          return true;
        FCb.Progress(tr("Access denied."));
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

int SshConnection::exec(const QString & command, QByteArray * out, QByteArray * err)
{
  ssh_channel ch = ssh_channel_new(FSsh);
  if (!ch)
    return -1;
  if (ssh_channel_open_session(ch) != SSH_OK ||
      ssh_channel_request_exec(ch, command.toUtf8().constData()) != SSH_OK)
  {
    ssh_channel_free(ch);
    return -1;
  }
  char buf[16384];
  // Czytaj stdout i stderr naprzemiennie, żeby żaden z buforów się nie zapchał
  while (!ssh_channel_is_eof(ch))
  {
    int n = ssh_channel_read_timeout(ch, buf, sizeof buf, 0, 50);
    if (n > 0 && out) out->append(buf, n);
    int e = ssh_channel_read_nonblocking(ch, buf, sizeof buf, 1);
    if (e > 0 && err) err->append(buf, e);
    if (n == SSH_ERROR || e == SSH_ERROR)
      break;
  }
  for (int n; (n = ssh_channel_read_nonblocking(ch, buf, sizeof buf, 0)) > 0;)
    if (out) out->append(buf, n);
  for (int n; (n = ssh_channel_read_nonblocking(ch, buf, sizeof buf, 1)) > 0;)
    if (err) err->append(buf, n);
  ssh_channel_send_eof(ch);
  ssh_channel_close(ch);
  int status = -1;
  for (int i = 0; i < 100 && status < 0; ++i)
  {
    uint32_t code = 0;
    if (ssh_channel_get_exit_state(ch, &code, nullptr, nullptr) == SSH_OK)
      status = int(code);
  }
  ssh_channel_free(ch);
  return status;
}

bool SshConnection::startShell()
{
  FShell = ssh_channel_new(FSsh);
  if (!FShell)
    return false;
  // /bin/sh bez terminala: bez MOTD i znaków sterujących, jak "Shell" w ustawieniach SCP WinSCP
  if (ssh_channel_open_session(FShell) != SSH_OK || ssh_channel_request_exec(FShell, "/bin/sh") != SSH_OK)
  {
    ssh_channel_free(FShell);
    FShell = nullptr;
    return false;
  }
  FMarker = QString("LinuxSCP: this is end-of-file %1:").arg(QRandomGenerator::global()->generate64(), 0, 16).toUtf8();
  return true;
}

int SshConnection::shell(const QString & command, QByteArray * out, QByteArray * err)
{
  if (!FShell && !startShell())
    return -1;
  // Polecenie nie może czytać ze standardowego wejścia (to nasz kanał poleceń)
  const QByteArray line = "{ " + command.toUtf8() + "\n} </dev/null\necho \"" + FMarker + "$?\"\n";
  if (ssh_channel_write(FShell, line.constData(), uint32_t(line.size())) != int(line.size()))
    return -1;
  char buf[16384];
  for (;;)
  {
    const int idx = FShellBuffer.indexOf(FMarker);
    if (idx >= 0)
    {
      const int eol = FShellBuffer.indexOf('\n', idx);
      if (eol >= 0)
      {
        if (out)
          *out = FShellBuffer.left(idx);
        const int status = FShellBuffer.mid(idx + FMarker.size(), eol - idx - FMarker.size()).trimmed().toInt();
        FShellBuffer.remove(0, eol + 1);
        for (int n; (n = ssh_channel_read_nonblocking(FShell, buf, sizeof buf, 1)) > 0;)
          if (err) err->append(buf, n);
        return status;
      }
    }
    const int n = ssh_channel_read_timeout(FShell, buf, sizeof buf, 0, 200);
    if (n > 0)
      FShellBuffer.append(buf, n);
    else if (n == SSH_ERROR || ssh_channel_is_eof(FShell))
      return -1;
    for (int e; (e = ssh_channel_read_nonblocking(FShell, buf, sizeof buf, 1)) > 0;)
      if (err) err->append(buf, e);
  }
}
