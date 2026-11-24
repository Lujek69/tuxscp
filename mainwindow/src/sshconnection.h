// SPDX-License-Identifier: GPL-3.0-or-later
// Połączenie SSH wspólne dla SFTP i SCP: łączenie, weryfikacja klucza hosta, uwierzytelnianie.
#pragma once

#include "backend.h"

#include <libssh/libssh.h>

class SshConnection
{
public:
  ~SshConnection() { close(); }

  bool open(const SessionData & d, const RemoteBackend::Callbacks & cb, QString & error);
  void close();
  ssh_session session() const { return FSsh; }
  bool isConnected() const { return FSsh && ssh_is_connected(FSsh); }
  QString sshError() const { return FSsh ? QString::fromUtf8(ssh_get_error(FSsh)) : QString(); }

  // Polecenie powłoki (kanał exec) – dla SCP; zwraca kod wyjścia, -1 przy błędzie kanału
  int exec(const QString & command, QByteArray * out, QByteArray * err);
  // Stała sesja powłoki jak w TSCPFileSystem: polecenia jedno po drugim w tym samym kanale,
  // koniec wyniku rozpoznawany po znaczniku z kodem wyjścia ("end-of-file:$?")
  bool startShell();
  int shell(const QString & command, QByteArray * out, QByteArray * err);

private:
  bool verifyHostKey(const SessionData & d, QString & error);
  bool authenticate(const SessionData & d, QString & error);
  bool authPublicKeyFile(const QString & file, QString & error);
  bool authKeyboardInteractive(const QString & password = QString());
  void applyAlgorithms(const SessionData & d);

  ssh_session FSsh = nullptr;
  ssh_channel FShell = nullptr;
  QByteArray FMarker;
  QByteArray FShellBuffer;
  RemoteBackend::Callbacks FCb;
};

QString shellQuote(const QString & s);   // '…' z poprawnym '\''
