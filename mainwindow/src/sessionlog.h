// SPDX-License-Identifier: GPL-3.0-or-later
// Dziennik sesji (TSessionLog) i dziennik XML (TActionLog) w formatach WinSCP.
//   Dziennik: "<znak> rrrr-mm-dd gg:mm:ss.zzz treść", znaki: '.' komunikat, '>' wysłane, '<' odebrane,
//   '!' wyjście błędów, '*' wyjątek; połączenie w tle z przedrostkiem "[Background 1] ".
//   XML: <session xmlns="http://winscp.net/schema/session/1.0" …> z <upload>, <download>, <mkdir>, …
// Ustawienia w [Configuration\Logging]. Plik ze wzorcami !S !@ !Y !M !D !T !P !!, rotacja .1, .2, …
// Wątki zapisują przez kanał przypisany do bieżącego wątku (Log::*), więc backendy nie muszą
// dostawać obiektu dziennika.
#pragma once

#include "sessiondata.h"

#include <QDateTime>
#include <QFile>
#include <QMutex>
#include <QStringList>
#include <memory>

class SessionLog
{
public:
  explicit SessionLog(const SessionData & session);
  ~SessionLog();

  bool logging() const { return FLogging; }
  int level() const { return FLevel; }            // LogProtocol: -1 ograniczony, 0 normalny, 1, 2 – debug
  bool sensitive() const { return FSensitive; }
  QString fileName() const { return FFileName; }
  QString actionsFileName() const { return FActionsFileName; }

  void add(char mark, const QString & text, const QString & prefix = QString());
  void addSeparator(const QString & prefix = QString());
  void addStartupInfo(const SessionData & d, const QString & prefix = QString());

  // Dziennik XML: jedna akcja (TSessionActionRecord)
  struct Action
  {
    QString Name;                                 // upload, download, mkdir, rm, mv, chmod, touch
    QList<QPair<QString, QString>> Parameters;    // filename, destination, size, permissions, modification
    bool Recursive = false;
    bool Success = true;
    QString Error;
  };
  void action(const Action & a);

  // Wzorce nazw pliku dziennika (GetExpandedLogFileName)
  static QString expandFileName(const QString & pattern, const QDateTime & started, const SessionData * d);

private:
  void write(const QByteArray & line);
  void openFile();
  void checkSize(qint64 addition);

  mutable QMutex FMutex;
  bool FLogging = false, FSensitive = false, FAppend = true;
  int FLevel = 0;
  qint64 FMaxSize = 0;
  int FMaxCount = 0;
  QString FFileName, FActionsFileName;
  QFile FFile, FActions;
  bool FFileFailed = false;
};

// Kanał dziennika bieżącego wątku (wątek RemoteWorker) – ustawiany przez Log::Scope
namespace Log
{
  struct Channel
  {
    std::shared_ptr<SessionLog> Log;
    QString Prefix;   // "[Background 1] " dla połączenia kolejki
  };
  void setChannel(const Channel & c);
  const Channel & channel();
  inline bool enabled() { return channel().Log && channel().Log->logging(); }
  inline int level() { return enabled() ? channel().Log->level() : -2; }
  void message(const QString & s);    // '.'
  void sent(const QString & s);       // '>'
  void received(const QString & s);   // '<'
  void error(const QString & s);      // '!'
  void exception(const QString & s);  // '*'
  QString sensitive(const QString & s);   // hasło albo "Yes"/"No" jak LogSensitive
  void action(const SessionLog::Action & a);
}
