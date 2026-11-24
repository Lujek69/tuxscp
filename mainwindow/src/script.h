// SPDX-License-Identifier: GPL-3.0-or-later
// Tryb skryptowy i konsolowy (odpowiednik winscp.com: TScript, TManagementScript, TConsoleRunner).
//   linuxscp /script=plik [/parameter // arg1 arg2] [/log=plik] [/loglevel=n] [/xmllog=plik]
//   linuxscp /command "open sftp://..." "get *.txt" "exit"
//   linuxscp /console
// Polecenia jak w WinSCP: open, close, session, exit, pwd, cd, ls, lpwd, lcd, lls, get, put, rm,
// rmdir, mkdir, mv, cp, chmod, ln, stat, checksum, call, synchronize, option, echo, help.
#pragma once

#include "copyparam.h"
#include "dirmodel.h"
#include "remotefilesystem.h"
#include "sessiondata.h"

#include <QObject>
#include <QStringList>


class ScriptEngine : public QObject
{
  Q_OBJECT
public:
  enum Batch { BatchOff, BatchOn, BatchAbort, BatchContinue };

  ScriptEngine();
  ~ScriptEngine() override;

  // Pełny tryb konsolowy: argumenty programu; zwraca kod wyjścia (0 = bez błędów)
  static int run(const QStringList & args);
  static bool isScriptCommandLine(const QStringList & args);

  bool command(const QString & line);   // false = polecenie nie powiodło się
  bool exitRequested() const { return FExit; }
  void startInteractive();              // po skrypcie: batch off, confirm on (StartInteractive)
  Batch batch() const { return FBatch; }

private:
  struct Session
  {
    RemoteFileSystem * Fs = nullptr;
    SessionData Data;
    QString Cwd;
  };
  struct Params
  {
    QStringList Args;
    QStringList Switches;    // "-nazwa" albo "-nazwa=wartość" (bez "-")
    bool has(const QString & name) const;
    QString value(const QString & name, bool * present = nullptr) const;
  };
  using Handler = bool (ScriptEngine::*)(const Params &, const QString & rest);
  struct Command { QString Name; Handler Fn; int MinArgs; int MaxArgs; bool Switches; bool NeedsSession; };

  static QStringList tokenize(const QString & s, QString * error);
  void print(const QString & text);
  bool fail(const QString & message);
  bool checkSession();
  QString remotePath(const QString & path) const;
  QString localPath(const QString & path) const;

  // Operacje czekające na wynik z wątku połączenia
  bool listRemote(const QString & dir, QVector<DirEntry> & out, QString & error);
  bool waitOperation(int id, QString & error);
  bool transfer(bool upload, const QStringList & sources, const QString & targetDir, bool move, const CopyParam & params);
  bool runRemote(const QString & command, QString & output);
  bool expandRemote(const QString & pattern, QStringList & out, bool dirsToo = true);
  bool expandLocal(const QString & pattern, QStringList & out);
  bool copyParamFromSwitches(const Params & p, CopyParam & params, bool upload);
  QString listingLine(const DirEntry & e) const;
  void onProgress(const TransferProgress & p);
  void finishProgress();
  RemoteFileSystem::Prompter prompter();
  QChar ask(const QString & prompt, const QList<QPair<QChar, QString>> & buttons);
  QString readLine(bool echo);

  bool cmdHelp(const Params &, const QString &);
  bool cmdOpen(const Params &, const QString &);
  bool cmdClose(const Params &, const QString &);
  bool cmdSession(const Params &, const QString &);
  bool cmdExit(const Params &, const QString &);
  bool cmdPwd(const Params &, const QString &);
  bool cmdCd(const Params &, const QString &);
  bool cmdLs(const Params &, const QString &);
  bool cmdLpwd(const Params &, const QString &);
  bool cmdLcd(const Params &, const QString &);
  bool cmdLls(const Params &, const QString &);
  bool cmdGet(const Params &, const QString &);
  bool cmdPut(const Params &, const QString &);
  bool cmdRm(const Params &, const QString &);
  bool cmdRmdir(const Params &, const QString &);
  bool cmdMkdir(const Params &, const QString &);
  bool cmdMv(const Params &, const QString &);
  bool cmdCp(const Params &, const QString &);
  bool cmdChmod(const Params &, const QString &);
  bool cmdLn(const Params &, const QString &);
  bool cmdStat(const Params &, const QString &);
  bool cmdChecksum(const Params &, const QString &);
  bool cmdCall(const Params &, const QString &);
  bool cmdEcho(const Params &, const QString &);
  bool cmdOption(const Params &, const QString &);
  bool cmdAscii(const Params &, const QString &);
  bool cmdBinary(const Params &, const QString &);
  bool cmdSynchronize(const Params &, const QString &);
  bool cmdKeepUpToDate(const Params &, const QString &);

  QList<Command> FCommands;
  QList<Session *> FSessions;
  Session * FSession = nullptr;
  QString FLocalDir;
  Batch FBatch = BatchAbort;
  bool FConfirm = false;
  bool FEcho = false;
  bool FFailOnNoMatch = true;
  bool FExit = false;
  bool FInteractive = false;
  CopyParam FCopyParam;
  // Postęp przesyłania
  QString FProgressFile;
  QString FProgressLine;
  qint64 FProgressStart = 0;
  qint64 FLastPrint = 0;
  bool FTty = false;
  bool FAsciiFile = false;
  // Przełączniki "open" dla pytań o klucz hosta / certyfikat
  QString FHostKey, FCertificate;
  QString FPromptError;   // błąd zgłoszony pytaniem Abort/Retry/Skip w trybie wsadowym
};
