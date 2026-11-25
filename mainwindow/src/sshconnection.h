// SPDX-License-Identifier: GPL-3.0-or-later
// Połączenie SSH wspólne dla SFTP i SCP: łączenie, weryfikacja klucza hosta, uwierzytelnianie.
#pragma once

#include "backend.h"

#include <libssh/libssh.h>

#include <atomic>
#include <memory>
#include <thread>

class SshTunnel;

class SshConnection
{
public:
  SshConnection();
  ~SshConnection();

  bool open(const SessionData & d, const RemoteBackend::Callbacks & cb, QString & error);
  // GetPublicKeyLine: linia klucza publicznego do authorized_keys z pliku klucza prywatnego (.ppk,
  // OpenSSH – z pliku .pub obok albo odczytana przez libssh) lub z samego pliku .pub
  static bool publicKeyLine(const QString & fileName, QString & line, QString & comment, QString & error);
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
  // Kanał stałej powłoki do własnego protokołu (scp przez polecenie powłoki z ustawień);
  // bufor odpowiedzi musi być pusty. resetShell zamyka ją (następne polecenie otworzy nową).
  ssh_channel rawShell();
  void resetShell();
  bool customShell() const { return !FShellCommand.isEmpty(); }
  // AnyCommand w powłoce: "cd" do katalogu, polecenie (stderr razem z stdout), potem "pwd"
  int anyCommand(QString & dir, const QString & command, QString & output);
  const SessionInfo & info() const { return FInfo; }   // wersja serwera, szyfry, klucz hosta

private:
  bool verifyHostKey(const SessionData & d, QString & error);
  bool authenticate(const SessionData & d, QString & error);
  bool authPublicKeyFile(const QString & file, QString & error);
  int authKeyboardInteractive(const QString & password, bool & prompted);   // 1 sukces, 0 odmowa, -1 anulowano
  void applyAlgorithms(const SessionData & d);

  ssh_session FSsh = nullptr;
  ssh_channel FShell = nullptr;
  QByteArray FMarker;
  QByteArray FShellBuffer;
  QString FShellCommand;
  QString FReturnVar = QStringLiteral("?");
  bool FClearAliases = true, FUnsetNationalVars = true;
  RemoteBackend::Callbacks FCb;
  std::unique_ptr<SshTunnel> FTunnel;
  SessionInfo FInfo;
};

// Tunel SSH (strona Tunel, TTerminal::OpenTunnel): sesja do serwera pośredniego, kanał
// direct-tcpip do celu i para gniazd – jeden koniec dostaje główna sesja libssh (SSH_OPTIONS_FD),
// drugi obsługuje wątek przepisujący dane, bo sesji libssh używa tylko jeden wątek.
class SshTunnel
{
public:
  ~SshTunnel() { close(); }
  // Zwraca gniazdo dla głównej sesji albo -1
  int open(const SessionData & d, const RemoteBackend::Callbacks & cb, QString & error);
  void close();

private:
  void pump(int fd);

  SshConnection FSsh;
  ssh_channel FChannel = nullptr;
  std::thread FThread;
  std::atomic<bool> FStop{false};
};

QString shellQuote(const QString & s);   // '…' z poprawnym '\''
