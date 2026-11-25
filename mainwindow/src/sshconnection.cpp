// SPDX-License-Identifier: GPL-3.0-or-later
#include "sshconnection.h"
#include "ppkkey.h"
#include "netconnect.h"
#include "sessionlog.h"

#include <libssh/callbacks.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QtEndian>
#include <QRandomGenerator>

#include <cerrno>
#include <cstring>
#include <netdb.h>
#include <unistd.h>
#include <sys/socket.h>
#include <poll.h>

namespace {
QString tr(const char * s) { return QCoreApplication::translate("RemoteWorker", s); }
}

QString shellQuote(const QString & s)
{
  QString q = s;
  q.replace('\'', "'\\''");
  return '\'' + q + '\'';
}

SshConnection::SshConnection() = default;
SshConnection::~SshConnection() { close(); }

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
  if (FTunnel)
  {
    FTunnel->close();
    FTunnel.reset();
  }
}

bool SshConnection::open(const SessionData & d, const RemoteBackend::Callbacks & cb, QString & error)
{
  close();
  FCb = cb;
  // Strona SCP/Powłoka: polecenie powłoki (np. "sudo su -") i przygotowanie jej jak TSCPFileSystem::DoStartup
  FShellCommand = d.option("Shell").trimmed();
  FClearAliases = d.optionBool("ClearAliases", true);
  FUnsetNationalVars = d.optionBool("UnsetNationalVars", true);
  // Zmienna kodu powrotu (ReturnVar): pusta = wykrywanie – w powłokach sh to "?", w csh "status"
  FReturnVar = d.option("ReturnVar").trimmed();
  if (FReturnVar.startsWith('$'))
    FReturnVar.remove(0, 1);
  if (FReturnVar.isEmpty())
    FReturnVar = QStringLiteral("?");
  FCb.Progress(tr("Searching for host..."));
  FSsh = ssh_new();
  // Poziomy Debug 1/2: komunikaty libssh w dzienniku (wywołania w wątku tej sesji – ten sam kanał)
  if (Log::level() >= 1)
  {
    ssh_set_log_callback([](int, const char *, const char * buffer, void *) {
      Log::message(QString::fromUtf8(buffer));
    });
    int verbosity = Log::level() >= 2 ? SSH_LOG_PACKET : SSH_LOG_PROTOCOL;
    ssh_set_log_level(verbosity);
    ssh_options_set(FSsh, SSH_OPTIONS_LOG_VERBOSITY, &verbosity);
  }
  const QByteArray host = d.HostName.toUtf8();
  const QByteArray user = d.UserName.toUtf8();
  int port = d.PortNumber;
  long timeout = d.optionInt("Timeout", 15);
  ssh_options_set(FSsh, SSH_OPTIONS_HOST, host.constData());
  ssh_options_set(FSsh, SSH_OPTIONS_PORT, &port);
  if (!user.isEmpty())
    ssh_options_set(FSsh, SSH_OPTIONS_USER, user.constData());
  ssh_options_set(FSsh, SSH_OPTIONS_TIMEOUT, &timeout);
  applyAlgorithms(d);

  // Połączenie TCP: bezpośrednio albo przez pośrednika (strona Proxy), z wybraną rodziną adresów
  const ProxySettings proxy = ProxySettings::fromSession(d);
  if (proxy.appliesTo(d.HostName) && proxy.Method == ProxySettings::Command)
  {
    const QByteArray command = proxy.expandCommand(d.HostName, d.PortNumber).toUtf8();
    ssh_options_set(FSsh, SSH_OPTIONS_PROXYCOMMAND, command.constData());
  }
  else if (proxy.appliesTo(d.HostName) && proxy.Method == ProxySettings::Telnet)
  {
    error = tr("The server does not support the operation.") + "\n(Telnet proxy)";
    close();
    return false;
  }
  else if (d.optionBool("Tunnel", false))
  {
    FTunnel = std::make_unique<SshTunnel>();
    const int fd = FTunnel->open(d, cb, error);
    if (fd < 0)
    {
      close();
      return false;
    }
    socket_t s = fd;
    ssh_options_set(FSsh, SSH_OPTIONS_FD, &s);
  }
  else
  {
    FCb.Progress(tr("Connecting to host..."));
    Log::message(QString("Looking up host \"%1\" for SSH connection").arg(d.HostName));
    if (proxy.appliesTo(d.HostName) && proxy.Method != ProxySettings::None)
      Log::message(QString("Connecting to %1 port %2 via proxy %3 port %4")
                     .arg(d.HostName).arg(d.PortNumber).arg(proxy.Host).arg(proxy.Port));
    else
      Log::message(QString("Connecting to %1 port %2").arg(d.HostName).arg(d.PortNumber));
    QString netError;
    const int fd = Net::connect(d.HostName, d.PortNumber, d.optionInt("AddressFamily", 0), int(timeout), proxy, netError);
    if (fd < 0)
    {
      error = netError;
      close();
      return false;
    }
    socket_t s = fd;
    ssh_options_set(FSsh, SSH_OPTIONS_FD, &s);   // libssh zamknie gniazdo przy rozłączeniu
  }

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
    Log::exception(error + (e.isEmpty() || e == error ? QString() : "\n" + e));
    close();
    return false;
  }
  // Jak dziennik WinSCP (PuTTY): wersje, wymiana kluczy, szyfry
  Log::message(QString("Server version: %1").arg(QString::fromUtf8(ssh_get_serverbanner(FSsh))));
  Log::message(QString("We claim version: %1").arg(QString::fromUtf8(ssh_get_clientbanner(FSsh))));
  Log::message("Using SSH protocol version 2");
  Log::message(QString("Doing %1 key exchange").arg(QString::fromUtf8(ssh_get_kex_algo(FSsh))));
  Log::message(QString("Initialised %1 client->server encryption (MAC %2)")
                 .arg(QString::fromUtf8(ssh_get_cipher_out(FSsh)), QString::fromUtf8(ssh_get_hmac_out(FSsh))));
  Log::message(QString("Initialised %1 server->client encryption (MAC %2)")
                 .arg(QString::fromUtf8(ssh_get_cipher_in(FSsh)), QString::fromUtf8(ssh_get_hmac_in(FSsh))));
  FInfo = SessionInfo();
  FInfo.SecurityProtocol = "SSH-2";
  FInfo.SshImplementation = QString::fromUtf8(ssh_get_serverbanner(FSsh)).remove(QRegularExpression("^SSH-[0-9.]+-"));
  FInfo.CipherCS = QString::fromUtf8(ssh_get_cipher_out(FSsh));
  FInfo.CipherSC = QString::fromUtf8(ssh_get_cipher_in(FSsh));
  // libssh nie podaje wynegocjowanej kompresji – według ustawienia strony
  FInfo.CompressionCS = FInfo.CompressionSC = d.option("Compression") == "1" ? QStringLiteral("zlib") : QString();
  if (!verifyHostKey(d, error) || !authenticate(d, error))
  {
    Log::exception(error);
    close();
    return false;
  }
  Log::message("Access granted");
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
  FInfo.HostKeyAlgorithm = keyType;
  FInfo.HostKeySha256 = fingerprint;
  if (ssh_get_publickey_hash(key, SSH_PUBLICKEY_HASH_MD5, &hash, &hlen) == 0)
  {
    char * hex = ssh_get_hexa(hash, hlen);
    FInfo.HostKeyMd5 = QString::fromLatin1(hex);
    ssh_string_free_char(hex);
    ssh_clean_pubkey_hash(&hash);
  }
  ssh_key_free(key);

  Log::message("Host key fingerprint is:");
  Log::message(QString("%1 SHA256:%2").arg(keyType, fingerprint));
  const enum ssh_known_hosts_e state = ssh_session_is_known_server(FSsh);
  if (state == SSH_KNOWN_HOSTS_OK)
  {
    Log::message("Host key matches cached key");
    return true;
  }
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
  Log::message(QString("Authenticating with public key \"%1\" from file \"%2\"").arg(QFileInfo(file).fileName(), file));
  rc = ssh_userauth_publickey(FSsh, nullptr, key);
  ssh_key_free(key);
  return rc == SSH_AUTH_SUCCESS;
}

// password: zapisane hasło jako odpowiedź na pierwsze ukryte pytanie (AuthKIPassword)
int SshConnection::authKeyboardInteractive(const QString & password, bool & prompted)
{
  prompted = false;
  bool passwordUsed = password.isEmpty();
  int rc = ssh_userauth_kbdint(FSsh, nullptr, nullptr);
  while (rc == SSH_AUTH_INFO)
  {
    const QString name = QString::fromUtf8(ssh_userauth_kbdint_getname(FSsh));
    const QString instr = QString::fromUtf8(ssh_userauth_kbdint_getinstruction(FSsh));
    const int n = ssh_userauth_kbdint_getnprompts(FSsh);
    // Runda bez pytań (np. "You are required to change your password immediately") – tylko informacja
    if (n == 0 && !instr.trimmed().isEmpty())
    {
      FCb.Progress(instr.trimmed());
      Log::message(QString("Server instructions: %1").arg(instr.trimmed()));
    }
    for (int i = 0; i < n; ++i)
    {
      char echo = 0;
      const QString prompt = QString::fromUtf8(ssh_userauth_kbdint_getprompt(FSsh, i, &echo));
      prompted = true;
      Log::message(QString("Prompt (keyboard interactive, \"%1\", \"%2\")").arg(name, prompt.trimmed()));
      if (!passwordUsed && !echo && n == 1)
      {
        passwordUsed = true;
        FCb.Progress(tr("Authenticating with pre-entered password."));
        ssh_userauth_kbdint_setanswer(FSsh, i, password.toUtf8().constData());
        continue;
      }
      const QString answer = FCb.Ask(name.isEmpty() ? tr("Server prompt") : name,
                                     instr.isEmpty() ? prompt : instr + "\n\n" + prompt, echo);
      if (answer.isNull())
        return -1;
      ssh_userauth_kbdint_setanswer(FSsh, i, answer.toUtf8().constData());
    }
    rc = ssh_userauth_kbdint(FSsh, nullptr, nullptr);
  }
  return rc == SSH_AUTH_SUCCESS ? 1 : 0;
}

// Kolejność szyfrów i wymiany kluczy z WinSCP (strony SSH i Wymiana klucza) na nazwy algorytmów
// libssh. Pozycje poniżej "WARN" zostają na końcu listy (WinSCP pyta wtedy o zgodę – tu bez pytania).
// Algorytmy, których libssh nie zna (DES, Arcfour, RSA kex, …), są pomijane.
void SshConnection::applyAlgorithms(const SessionData & d)
{
  static const QHash<QString, QStringList> ciphers = {
    {"aes", {"aes256-ctr", "aes192-ctr", "aes128-ctr", "aes256-cbc", "aes192-cbc", "aes128-cbc"}},
    {"chacha20", {"chacha20-poly1305@openssh.com"}},
    {"aesgcm", {"aes256-gcm@openssh.com", "aes128-gcm@openssh.com"}},
    {"3des", {"3des-cbc"}},
    {"blowfish", {"blowfish-cbc"}},
  };
  static const QHash<QString, QStringList> kexes = {
    {"ntru-curve25519", {"sntrup761x25519-sha512@openssh.com", "sntrup761x25519-sha512"}},
    {"mlkem-curve25519", {"mlkem768x25519-sha256"}},
    {"mlkem-nist", {"mlkem768nistp256-sha256", "mlkem1024nistp384-sha384"}},
    {"ecdh", {"curve25519-sha256", "curve25519-sha256@libssh.org", "ecdh-sha2-nistp256", "ecdh-sha2-nistp384",
              "ecdh-sha2-nistp521"}},
    {"dh-gex-sha1", {"diffie-hellman-group-exchange-sha256", "diffie-hellman-group-exchange-sha1"}},
    {"dh-group18-sha512", {"diffie-hellman-group18-sha512"}},
    {"dh-group16-sha512", {"diffie-hellman-group16-sha512"}},
    {"dh-group14-sha1", {"diffie-hellman-group14-sha256", "diffie-hellman-group14-sha1"}},
    {"dh-group1-sha1", {"diffie-hellman-group1-sha1"}},
  };
  auto apply = [this](const QString & stored, const QHash<QString, QStringList> & map, const QList<ssh_options_e> & opts) {
    if (stored.isEmpty())
      return;   // domyślne WinSCP ≈ domyślne libssh
    QStringList names;
    for (const QString & n : stored.split(',', Qt::SkipEmptyParts))
      names += map.value(n.trimmed());
    // libssh odrzuca listę z nieznanym algorytmem – sprawdzamy pojedynczo
    QStringList known;
    ssh_session probe = ssh_new();
    for (const QString & n : std::as_const(names))
      if (ssh_options_set(probe, opts[0], n.toUtf8().constData()) == SSH_OK)
        known << n;
    ssh_free(probe);
    const QByteArray list = known.join(',').toUtf8();
    if (!list.isEmpty())
      for (ssh_options_e o : opts)
        ssh_options_set(FSsh, o, list.constData());
  };
  apply(d.option("Cipher"), ciphers, {SSH_OPTIONS_CIPHERS_C_S, SSH_OPTIONS_CIPHERS_S_C});
  apply(d.option("KEX"), kexes, {SSH_OPTIONS_KEY_EXCHANGE});
  ssh_options_set(FSsh, SSH_OPTIONS_COMPRESSION, d.optionBool("Compression", false) ? "yes" : "no");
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

  Log::message(QString("Using username \"%1\".").arg(user));
  const int none = ssh_userauth_none(FSsh, nullptr);
  // Baner SSH_MSG_USERAUTH_BANNER (TSecureShell::DisplayBanner) – dostępny po pierwszym żądaniu uwierzytelnienia
  if (char * banner = ssh_get_issue_banner(FSsh))
  {
    const QString text = QString::fromUtf8(banner).trimmed();
    ssh_string_free_char(banner);
    if (!text.isEmpty() && FCb.Banner)
      FCb.Banner(text);
  }
  if (none == SSH_AUTH_SUCCESS)
    return true;
  if (d.optionBool("SshNoUserAuth", false))   // "Pomiń całkowicie uwierzytelnianie"
  {
    error = tr("Authentication failed.");
    return false;
  }
  const bool tryAgent = d.optionBool("TryAgent", true);
  const bool authKI = d.optionBool("AuthKI", true), authKIPassword = d.optionBool("AuthKIPassword", true);
  int methods = ssh_userauth_list(FSsh, nullptr);
  if (!authKI)
    methods &= ~SSH_AUTH_METHOD_INTERACTIVE;
  Log::message("Server offered these authentication methods: " +
               QStringList{(methods & SSH_AUTH_METHOD_PUBLICKEY) ? "publickey" : "",
                           (methods & SSH_AUTH_METHOD_PASSWORD) ? "password" : "",
                           (methods & SSH_AUTH_METHOD_INTERACTIVE) ? "keyboard-interactive" : ""}
                 .filter(QRegularExpression(".+")).join(","));
  if (methods & SSH_AUTH_METHOD_PUBLICKEY)
  {
    if (!d.PublicKeyFile.isEmpty())
    {
      if (authPublicKeyFile(d.PublicKeyFile, error))
        return true;
      if (!error.isEmpty())
        return false;
    }
    if (tryAgent)
      Log::message("Trying public key authentication using agent and default keys.");
    if (tryAgent && ssh_userauth_publickey_auto(FSsh, nullptr, nullptr) == SSH_AUTH_SUCCESS)   // agent i ~/.ssh
      return true;
  }
  // Hasło: najpierw zapisane w sesji, potem pytanie (do 3 prób jak WinSCP)
  if (methods & (SSH_AUTH_METHOD_PASSWORD | SSH_AUTH_METHOD_INTERACTIVE))
  {
    QString password = d.Password;
    for (int attempt = 0; attempt < 3; ++attempt)
    {
      // Kolejność jak w PuTTY/WinSCP: keyboard-interactive przed hasłem – tylko tak PAM może poprosić
      // o zmianę wygasłego hasła (metoda "password" przyjęłaby je, a serwer zamknąłby potem sesję)
      if (methods & SSH_AUTH_METHOD_INTERACTIVE)
      {
        bool prompted = false;
        const int r = authKeyboardInteractive(authKIPassword ? password : QString(), prompted);
        if (r > 0)
          return true;
        if (r < 0)
          break;   // anulowane pytanie
        password.clear();
        if (!prompted)
        {
          // Serwer nie zadał żadnego pytania (keyboard-interactive bez PAM) – dalej samym hasłem
          Log::message("Keyboard-interactive authentication without prompts failed, trying password.");
          methods &= ~SSH_AUTH_METHOD_INTERACTIVE;
          --attempt;
          continue;
        }
        FCb.Progress(tr("Access denied."));
        Log::message("Access denied");
      }
      else if (methods & SSH_AUTH_METHOD_PASSWORD)
      {
        if (password.isEmpty())
          password = FCb.Ask(tr("Password"), tr("Password:"), false);
        if (password.isNull())
          break;
        FCb.Progress(tr("Authenticating with pre-entered password."));
        Log::message(QString("Sent password (Password: %1)").arg(Log::sensitive(password)));
        if (ssh_userauth_password(FSsh, nullptr, password.toUtf8().constData()) == SSH_AUTH_SUCCESS)
          return true;
        FCb.Progress(tr("Access denied."));
        Log::message("Access denied");
        password.clear();
      }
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
  // Bez terminala (bez MOTD i znaków sterujących): domyślnie /bin/sh, albo polecenie powłoki
  // z ustawień strony (WinSCP: CONF_remote_cmd = Shell), np. "sudo su -"
  const QString command = FShellCommand.isEmpty() ? QStringLiteral("/bin/sh") : FShellCommand;
  if (ssh_channel_open_session(FShell) != SSH_OK || ssh_channel_request_exec(FShell, command.toUtf8().constData()) != SSH_OK)
  {
    ssh_channel_free(FShell);
    FShell = nullptr;
    return false;
  }
  FShellBuffer.clear();
  FMarker = QString("LinuxSCP: this is end-of-file %1:").arg(QRandomGenerator::global()->generate64(), 0, 16).toUtf8();
  if (!FShellCommand.isEmpty())
    Log::message(QString("Shell: %1").arg(FShellCommand));
  // ClearAliases / UnsetNationalVars (błędy pomijane, jak w WinSCP)
  if (FClearAliases)
  {
    Log::message("Clearing all aliases.");
    shell("for a in ls rm mv cp mkdir rmdir chmod chgrp chown ln touch cd pwd echo scp groups printenv unset; "
          "do unalias \"$a\" 2>/dev/null; done; true", nullptr, nullptr);
  }
  if (FUnsetNationalVars)
  {
    Log::message("Clearing national user variables.");
    shell("unset LANG LANGUAGE LC_CTYPE LC_COLLATE LC_MONETARY LC_NUMERIC LC_TIME LC_MESSAGES LC_ALL "
          "HUMAN_BLOCKS BLOCK_SIZE LS_BLOCK_SIZE 2>/dev/null; true", nullptr, nullptr);
  }
  return FShell != nullptr;
}

ssh_channel SshConnection::rawShell()
{
  if (FShell && (ssh_channel_is_closed(FShell) || ssh_channel_is_eof(FShell)))
    resetShell();
  if (!FShell && !startShell())
    return nullptr;
  return FShell;
}

void SshConnection::resetShell()
{
  if (FShell)
  {
    ssh_channel_close(FShell);
    ssh_channel_free(FShell);
    FShell = nullptr;
  }
  FShellBuffer.clear();
}

int SshConnection::shell(const QString & command, QByteArray * out, QByteArray * err)
{
  // Powłoka zakończona (np. "exit" w konsoli) – nowa w miejsce starej
  if (FShell && (ssh_channel_is_closed(FShell) || ssh_channel_is_eof(FShell)))
    resetShell();
  if (!FShell && !startShell())
    return -1;
  // Polecenie nie może czytać ze standardowego wejścia (to nasz kanał poleceń)
  const QByteArray line = "{ " + command.toUtf8() + "\n} </dev/null\necho \"" + FMarker + "$" + FReturnVar.toUtf8() + "\"\n";
  Log::sent(command);   // TSCPFileSystem: polecenie '>', wynik '<' (długie wyniki – tylko na poziomach Debug)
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
        if (Log::enabled())
        {
          const QStringList lines = QString::fromUtf8(FShellBuffer.left(idx)).split('\n', Qt::SkipEmptyParts);
          const int shown = Log::level() >= 1 ? int(lines.size()) : qMin(int(lines.size()), 10);
          for (int i = 0; i < shown; ++i)
            Log::received(lines[i]);
          if (shown < lines.size())
            Log::message(QString("(%1 more lines)").arg(lines.size() - shown));
          if (status != 0)
            Log::message(QString("Command exit code: %1").arg(status));
        }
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

int SshConnection::anyCommand(QString & dir, const QString & command, QString & output)
{
  QByteArray out, err;
  if (!dir.isEmpty() && shell("cd " + shellQuote(dir), nullptr, &err) != 0)
  {
    output = QString::fromUtf8(err).trimmed();
    return -1;
  }
  // eval: niedomknięty cudzysłów albo inny błąd składni kończy się komunikatem powłoki, a nie
  // oczekiwaniem stałej powłoki na dalszy ciąg polecenia; "cd" nadal zmienia jej katalog
  // ("command eval": błąd składni nie kończy nieinteraktywnej powłoki, jak przy samym eval w dash)
  const int status = shell("command eval " + shellQuote(command) + " 2>&1", &out, &err);
  output = QString::fromUtf8(out + err);
  QByteArray pwd;
  if (status >= 0 && shell("pwd", &pwd, nullptr) == 0 && !pwd.trimmed().isEmpty())
    dir = QString::fromUtf8(pwd.trimmed());
  return status;
}

// ---------------------------------------------------------------------------
int SshTunnel::open(const SessionData & d, const RemoteBackend::Callbacks & cb, QString & error)
{
  // Dane sesji tunelu: serwer pośredni z ustawień strony, reszta (pośrednik, limit czasu, szyfry)
  // jak w stronie głównej – tak jak TTerminal::OpenTunnel
  SessionData t = d;
  t.Options.remove("Tunnel");
  t.Options.remove("SftpServer");
  t.HostName = d.option("TunnelHostName");
  t.PortNumber = d.optionInt("TunnelPortNumber", 22);
  t.UserName = d.option("TunnelUserName");
  t.Password = d.TunnelPassword;
  t.PublicKeyFile = d.option("TunnelPublicKeyFile");
  t.Options.remove("Password");
  if (t.HostName.isEmpty())
  {
    error = tr("Host name must be specified.");
    return -1;
  }
  cb.Progress(tr("Opening tunnel..."));
  if (!FSsh.open(t, cb, error))
  {
    error = tr("Error while tunneling the connection.\n \n%1").arg(error);   // TUNNEL_ERROR
    return -1;
  }
  FChannel = ssh_channel_new(FSsh.session());
  if (!FChannel ||
      ssh_channel_open_forward(FChannel, d.HostName.toUtf8().constData(), d.PortNumber, "127.0.0.1", 0) != SSH_OK)
  {
    error = tr("Error while tunneling the connection.\n \n%1").arg(FSsh.sshError());
    close();
    return -1;
  }
  int fds[2];
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds) != 0)
  {
    error = QString::fromLocal8Bit(strerror(errno));
    close();
    return -1;
  }
  FStop = false;
  FThread = std::thread([this, fd = fds[1]] { pump(fd); });
  return fds[0];
}

void SshTunnel::pump(int fd)
{
  ssh_session s = FSsh.session();
  const int sshFd = ssh_get_fd(s);
  char buf[65536];
  auto writeAll = [](int f, const char * p, ssize_t n) {
    while (n > 0)
    {
      const ssize_t w = ::send(f, p, size_t(n), MSG_NOSIGNAL);
      if (w <= 0) return false;
      p += w;
      n -= w;
    }
    return true;
  };
  while (!FStop)
  {
    bool progress = false;
    // Kanał -> gniazdo (read_nonblocking przetwarza też dane czekające w gnieździe sesji)
    const int n = ssh_channel_read_nonblocking(FChannel, buf, sizeof buf, 0);
    if (n > 0)
    {
      if (!writeAll(fd, buf, n)) break;
      progress = true;
    }
    else if (n == SSH_ERROR || ssh_channel_is_eof(FChannel) || ssh_channel_is_closed(FChannel))
      break;
    // Gniazdo -> kanał
    pollfd p = {fd, POLLIN, 0};
    if (::poll(&p, 1, 0) > 0)
    {
      const ssize_t r = ::recv(fd, buf, sizeof buf, 0);
      if (r <= 0) break;
      if (ssh_channel_write(FChannel, buf, uint32_t(r)) != int(r)) break;
      progress = true;
    }
    if (!progress)
    {
      pollfd both[2] = {{fd, POLLIN, 0}, {sshFd, POLLIN, 0}};
      ::poll(both, 2, 50);
    }
  }
  if (FChannel && !ssh_channel_is_closed(FChannel))
    ssh_channel_send_eof(FChannel);
  ::shutdown(fd, SHUT_RDWR);
  ::close(fd);
}

void SshTunnel::close()
{
  FStop = true;
  if (FThread.joinable())
    FThread.join();
  if (FChannel)
  {
    ssh_channel_close(FChannel);
    ssh_channel_free(FChannel);
    FChannel = nullptr;
  }
  FSsh.close();
}

bool SshConnection::publicKeyLine(const QString & fileName, QString & line, QString & comment, QString & error)
{
  QFile f(fileName);
  if (!f.open(QIODevice::ReadOnly))
  {
    error = tr("Cannot read '%1'.").arg(fileName) + "\n\n" + f.errorString();
    return false;
  }
  const QByteArray data = f.readAll();
  if (Ppk::isPpk(data))
    return Ppk::publicKeyLine(data, line, comment, error);
  // Linia OpenSSH "typ base64 [komentarz]" – plik .pub (wybrany wprost albo obok klucza prywatnego)
  auto fromPub = [&](const QByteArray & text) {
    const QStringList parts = QString::fromUtf8(text).trimmed().section('\n', 0, 0).split(' ', Qt::SkipEmptyParts);
    if (parts.size() < 2)
      return false;
    // Blob klucza zaczyna się nazwą typu (uint32 długość + nazwa) – inaczej to nie jest linia klucza publicznego
    const QByteArray type = parts[0].toLatin1();
    const QByteArray blob = QByteArray::fromBase64(parts[1].toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (blob.size() < 4 + type.size() || blob.mid(4, type.size()) != type ||
        qFromBigEndian<quint32>(blob.constData()) != quint32(type.size()))
      return false;
    line = parts.join(' ');
    comment = parts.mid(2).join(' ');
    return true;
  };
  if (fromPub(data))
    return true;
  QFile pub(fileName + ".pub");
  if (pub.open(QIODevice::ReadOnly) && fromPub(pub.readAll()))
    return true;
  // Klucz prywatny OpenSSH/PEM bez .pub – część publiczna przez libssh (tylko klucz niezaszyfrowany)
  ssh_key key = nullptr;
  if (ssh_pki_import_privkey_base64(data.constData(), nullptr, nullptr, nullptr, &key) == SSH_OK)
  {
    char * b64 = nullptr;
    const bool ok = ssh_pki_export_pubkey_base64(key, &b64) == SSH_OK;
    if (ok)
    {
      line = QString::fromLatin1(ssh_key_type_to_char(ssh_key_type(key))) + ' ' + QString::fromLatin1(b64);
      comment = QFileInfo(fileName).fileName();
      ssh_string_free_char(b64);
    }
    ssh_key_free(key);
    if (ok)
      return true;
  }
  error = tr("Cannot read public key from file \"%1\". Select a PuTTY key (.ppk), an OpenSSH public key (.pub) "
             "or an unencrypted OpenSSH private key.").arg(fileName);
  return false;
}
