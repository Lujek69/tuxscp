// SPDX-License-Identifier: GPL-3.0-or-later
#include "script.h"
#include "config.h"
#include "customcommand.h"
#include "filemasks.h"
#include "sessionlog.h"
#include "sync.h"
#include "translator.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <csignal>
#include <QSet>
#include <QDirIterator>
#include <QFileSystemWatcher>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <cstdio>
#include <termios.h>
#include <unistd.h>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("Script", s); }

const char * const MonthNames[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

QString fmtSize(qint64 s)
{
  return s < 1024 ? QString("%1 B").arg(s) : QString("%1 KB").arg(s / 1024);
}

bool hasWildcard(const QString & s)
{
  return s.contains('*') || s.contains('?') || s.contains('[');
}

QString unixParent(const QString & p)
{
  const int slash = int(p.lastIndexOf('/'));
  return slash <= 0 ? QStringLiteral("/") : p.left(slash);
}

QString unixName(const QString & p)
{
  return p.mid(p.lastIndexOf('/') + 1);
}

// MinimizeName: "…" w środku, żeby ścieżka zmieściła się w limicie (ScriptProgressFileNameLimit = 25)
QString minimize(const QString & s, int limit)
{
  if (s.size() <= limit)
    return s;
  return "..." + s.right(limit - 3);
}

// Pomoc poleceń z WinSCP (tools/gen_script_help.py)
QJsonArray helpData()
{
  static QJsonArray data = [] {
    QFile f(":/script_help.json");
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).array() : QJsonArray();
  }();
  return data;
}

} // namespace

bool ScriptEngine::Params::has(const QString & name) const
{
  bool present = false;
  value(name, &present);
  return present;
}

QString ScriptEngine::Params::value(const QString & name, bool * present) const
{
  for (const QString & s : Switches)
  {
    const QString key = s.section('=', 0, 0);
    if (key.compare(name, Qt::CaseInsensitive) == 0)
    {
      if (present) *present = true;
      return s.contains('=') ? s.section('=', 1) : QString();
    }
  }
  if (present) *present = false;
  return QString();
}

ScriptEngine::ScriptEngine()
{
  FLocalDir = QDir::currentPath();
  FTty = isatty(fileno(stdout));
  FCopyParam = config().DefaultCopyParam;
  // TScript::Init / TManagementScript (kolejność jak w "help")
  auto add = [this](const QString & name, Handler fn, int minArgs, int maxArgs, bool switches, bool session) {
    FCommands.append({name, fn, minArgs, maxArgs, switches, session});
  };
  add("help", &ScriptEngine::cmdHelp, 0, -1, false, false);
  add("man", &ScriptEngine::cmdHelp, 0, -1, false, false);
  add("call", &ScriptEngine::cmdCall, 1, -1, false, true);
  add("!", &ScriptEngine::cmdCall, 1, -1, false, true);
  add("pwd", &ScriptEngine::cmdPwd, 0, 0, false, true);
  add("cd", &ScriptEngine::cmdCd, 0, 1, false, true);
  add("ls", &ScriptEngine::cmdLs, 0, 1, false, true);
  add("dir", &ScriptEngine::cmdLs, 0, 1, false, true);
  add("rm", &ScriptEngine::cmdRm, 1, -1, false, true);
  add("rmdir", &ScriptEngine::cmdRmdir, 1, -1, false, true);
  add("mv", &ScriptEngine::cmdMv, 2, -1, false, true);
  add("rename", &ScriptEngine::cmdMv, 2, -1, false, true);
  add("cp", &ScriptEngine::cmdCp, 2, -1, false, true);
  add("chmod", &ScriptEngine::cmdChmod, 2, -1, false, true);
  add("ln", &ScriptEngine::cmdLn, 2, 2, false, true);
  add("symlink", &ScriptEngine::cmdLn, 2, 2, false, true);
  add("mkdir", &ScriptEngine::cmdMkdir, 1, 1, false, true);
  add("get", &ScriptEngine::cmdGet, 1, -1, true, true);
  add("recv", &ScriptEngine::cmdGet, 1, -1, true, true);
  add("mget", &ScriptEngine::cmdGet, 1, -1, true, true);
  add("put", &ScriptEngine::cmdPut, 1, -1, true, true);
  add("send", &ScriptEngine::cmdPut, 1, -1, true, true);
  add("mput", &ScriptEngine::cmdPut, 1, -1, true, true);
  add("option", &ScriptEngine::cmdOption, 0, 2, false, false);
  add("ascii", &ScriptEngine::cmdAscii, 0, 0, false, false);
  add("binary", &ScriptEngine::cmdBinary, 0, 0, false, false);
  add("synchronize", &ScriptEngine::cmdSynchronize, 1, 3, true, true);
  add("keepuptodate", &ScriptEngine::cmdKeepUpToDate, 0, 2, true, true);
  add("echo", &ScriptEngine::cmdEcho, 0, -1, false, false);
  add("stat", &ScriptEngine::cmdStat, 1, 1, false, true);
  add("checksum", &ScriptEngine::cmdChecksum, 2, 2, false, true);
  add("exit", &ScriptEngine::cmdExit, 0, 0, false, false);
  add("bye", &ScriptEngine::cmdExit, 0, 0, false, false);
  add("open", &ScriptEngine::cmdOpen, 0, -1, true, false);
  add("close", &ScriptEngine::cmdClose, 0, 1, false, true);
  add("session", &ScriptEngine::cmdSession, 0, 1, false, false);
  add("lpwd", &ScriptEngine::cmdLpwd, 0, 0, false, false);
  add("lcd", &ScriptEngine::cmdLcd, 1, 1, false, false);
  add("lls", &ScriptEngine::cmdLls, 0, 1, false, false);
}

ScriptEngine::~ScriptEngine()
{
  for (Session * s : std::as_const(FSessions))
  {
    s->Fs->close();
    delete s->Fs;
    delete s;
  }
}

void ScriptEngine::startInteractive()
{
  FBatch = BatchOff;
  FConfirm = true;
  FInteractive = true;
}

void ScriptEngine::print(const QString & text)
{
  finishProgress();
  QByteArray b = text.toUtf8();
  if (!b.endsWith('\n'))
    b += '\n';
  std::fwrite(b.constData(), 1, size_t(b.size()), stdout);
  std::fflush(stdout);
}

bool ScriptEngine::fail(const QString & message)
{
  print(message.trimmed());
  return false;
}

bool ScriptEngine::checkSession()
{
  if (FSession)
    return true;
  return fail(tr("No session."));
}

QString ScriptEngine::remotePath(const QString & path) const
{
  if (path.isEmpty())
    return FSession ? FSession->Cwd : QString();
  const QString p = path.startsWith('/') ? path : (FSession ? FSession->Cwd : QString("/")) + "/" + path;
  return QDir::cleanPath(p);
}

QString ScriptEngine::localPath(const QString & path) const
{
  if (path.isEmpty())
    return FLocalDir;
  QString p = path;
  if (p == "~" || p.startsWith("~/"))
    p = QDir::homePath() + p.mid(1);
  return QDir::cleanPath(QDir(FLocalDir).absoluteFilePath(p));
}

// TScriptProcParams::Parse: słowa oddzielone spacjami, "…" z "" w środku jako cudzysłów
QStringList ScriptEngine::tokenize(const QString & s, QString * error)
{
  QStringList out;
  QString cur;
  bool inQuote = false, have = false;
  for (int i = 0; i < s.size(); ++i)
  {
    const QChar c = s[i];
    if (inQuote)
    {
      if (c == '"')
      {
        if (i + 1 < s.size() && s[i + 1] == '"')
        {
          cur += '"';
          ++i;
        }
        else
          inQuote = false;
      }
      else
        cur += c;
    }
    else if (c == '"')
    {
      inQuote = true;
      have = true;
    }
    else if (c.isSpace())
    {
      if (have || !cur.isEmpty())
        out << cur;
      cur.clear();
      have = false;
    }
    else
      cur += c;
  }
  if (inQuote && error)
    *error = tr("Unterminated quote.");
  if (have || !cur.isEmpty())
    out << cur;
  return out;
}

// TScript::Command: polecenie (także jednoznaczny skrót nazwy), parametry, przełączniki
bool ScriptEngine::command(const QString & rawLine)
{
  QString line = rawLine.trimmed();
  if (line.isEmpty() || line.startsWith('#'))
    return true;
  if (FEcho)
    print(line);
  // "!polecenie" bez spacji – jak w WinSCP
  QString name, rest;
  if (line.startsWith('!'))
  {
    name = "!";
    rest = line.mid(1).trimmed();
  }
  else
  {
    const int sp = int(line.indexOf(QRegularExpression("\\s")));
    name = sp < 0 ? line : line.left(sp);
    rest = sp < 0 ? QString() : line.mid(sp + 1).trimmed();
  }
  const Command * cmd = nullptr;
  QStringList matches;
  for (const Command & c : std::as_const(FCommands))
  {
    if (c.Name.compare(name, Qt::CaseInsensitive) == 0)
    {
      cmd = &c;
      break;
    }
    if (c.Name.startsWith(name, Qt::CaseInsensitive))
      matches << c.Name;
  }
  if (!cmd && matches.size() == 1)
    for (const Command & c : std::as_const(FCommands))
      if (c.Name == matches.first())
        cmd = &c;
  if (!cmd)
    return fail(matches.size() > 1 ? tr("Ambiguous command '%1'. Possible matches are: %2").arg(name, matches.join(", "))
                                   : tr("Unknown command '%1'.").arg(name));
  QString error;
  Params p;
  for (const QString & t : tokenize(rest, &error))
  {
    if (cmd->Switches && t.startsWith('-') && t.size() > 1)
      p.Switches << t.mid(1);
    else
      p.Args << t;
  }
  if (!error.isEmpty())
    return fail(error);
  // Dozwolone przełączniki (TScript: CheckParams – "Unknown switch '%s'.")
  static const QHash<QString, QStringList> allowed = {
    {"get", {"delete", "resume", "append", "preservetime", "nopreservetime", "speed", "transfer", "filemask",
             "resumesupport", "neweronly", "noneweronly", "latest", "permissions", "nopermissions"}},
    {"put", {"delete", "resume", "append", "preservetime", "nopreservetime", "speed", "transfer", "filemask",
             "resumesupport", "neweronly", "noneweronly", "latest", "permissions", "nopermissions"}},
    {"synchronize", {"preview", "delete", "mirror", "criteria", "filemask", "transfer", "speed", "preservetime",
                     "nopreservetime", "permissions", "nopermissions", "resumesupport", "nopreview"}},
    {"open", {"hostkey", "certificate", "privatekey", "password", "passive", "timeout", "rawsettings", "explicit",
              "implicit", "explicitssl", "implicittls", "explicittls", "passphrase"}},
    {"keepuptodate", {"delete", "filemask", "transfer", "speed", "permissions", "nopermissions"}},
  };
  const QString group = cmd->Fn == &ScriptEngine::cmdGet ? "get" : cmd->Fn == &ScriptEngine::cmdPut ? "put" : cmd->Name;
  for (const QString & sw : std::as_const(p.Switches))
    if (!allowed.value(group).contains(sw.section('=', 0, 0).toLower()))
      return fail(tr("Unknown switch '%1'.").arg(sw.section('=', 0, 0)));
  if (p.Args.size() < cmd->MinArgs)
    return fail(tr("Missing parameter for command '%1'.").arg(cmd->Name));
  if (cmd->MaxArgs >= 0 && p.Args.size() > cmd->MaxArgs && cmd->Name != "open")
    return fail(tr("Too many parameters for command '%1'.").arg(cmd->Name));
  if (cmd->NeedsSession && !checkSession())
    return false;
  return (this->*cmd->Fn)(p, rest);
}

// ---------------------------------------------------------------------------
// Pytania w konsoli (TConsoleRunner::Query) – w trybie wsadowym odpowiedzi automatyczne
QString ScriptEngine::readLine(bool echo)
{
  termios old {};
  const bool tty = isatty(fileno(stdin));
  if (!echo && tty)
  {
    tcgetattr(fileno(stdin), &old);
    termios t = old;
    t.c_lflag &= ~tcflag_t(ECHO);
    tcsetattr(fileno(stdin), TCSANOW, &t);
  }
  QByteArray line;
  int c;
  while ((c = std::fgetc(stdin)) != EOF && c != '\n')
    line += char(c);
  if (!echo && tty)
  {
    tcsetattr(fileno(stdin), TCSANOW, &old);
    std::fputc('\n', stdout);
  }
  if (c == EOF && line.isEmpty())
    return QString();
  return QString::fromUtf8(line).trimmed();
}

// TConsoleRunner::Query: przyciski jak w oknie – "&Tak" -> "(T)ak", odpowiedź pierwszą literą
QChar ScriptEngine::ask(const QString & prompt, const QList<QPair<QChar, QString>> & buttons)
{
  finishProgress();
  QStringList shown;
  QHash<QChar, QChar> keys;
  for (const auto & [code, caption] : buttons)
  {
    QString c = tr(caption.toUtf8().constData());
    const int amp = int(c.indexOf('&'));
    QChar key = amp >= 0 && amp + 1 < c.size() ? c[amp + 1].toLower() : QChar();
    if (amp >= 0 && amp + 1 < c.size())
      c = c.left(amp) + "(" + c[amp + 1] + ")" + c.mid(amp + 2);
    else
      key = c.isEmpty() ? QChar() : c[0].toLower();
    shown << c;
    keys.insert(key, code);
  }
  for (;;)
  {
    std::fputs(((prompt.isEmpty() ? QString() : prompt + "\n") + shown.join(", ") + ": ").toUtf8().constData(), stdout);
    std::fflush(stdout);
    const QString a = readLine(true);
    if (a.isNull())
      return QChar();   // koniec wejścia
    const QChar k = a.isEmpty() ? QChar() : a[0].toLower();
    if (keys.contains(k))
      return keys.value(k);
  }
}

RemoteFileSystem::Prompter ScriptEngine::prompter()
{
  RemoteFileSystem::Prompter p;
  // Klucz hosta: -hostkey (dowolny fragment odcisku albo "*"), w trybie wsadowym bez niego błąd
  p.HostKey = [this](const QString & info, const QString & fingerprint, bool changed) {
    if (!FHostKey.isEmpty())
    {
      const QStringList expected = FHostKey.split(';', Qt::SkipEmptyParts);
      for (const QString & e : expected)
        if (e.trimmed() == "*" || fingerprint.contains(e.trimmed().section(' ', -1)))
          return 1;
      print(tr("Host key does not match configured key fingerprint \"%1\"!").arg(FHostKey));
      return 0;
    }
    if (FBatch != BatchOff)
    {
      print(info.section("\n\n", 0, 1));   // błąd "Host key wasn't verified!" zgłasza samo połączenie
      return 0;
    }
    print(info);
    const QChar a = ask(changed ? tr("Continue connecting and update the cached key?")
                                : tr("Continue connecting to an unknown server and add its host key to a cache?"),
                        {{'y', QT_TR_NOOP("&Yes")}, {'n', QT_TR_NOOP("&No")}, {'a', QT_TR_NOOP("&Abort")}});
    return a == 'y' ? 2 : a == 'n' ? 1 : 0;
  };
  p.Certificate = [this](const QString & details, const QString & fingerprints) {
    if (!FCertificate.isEmpty())
      return (FCertificate == "*" || fingerprints.contains(FCertificate.trimmed(), Qt::CaseInsensitive)) ? 1 : 0;
    if (FBatch != BatchOff)
    {
      print(details);
      return 0;
    }
    print(details + "\n" + fingerprints);
    const QChar a = ask(tr("Continue connecting and store the certificate?"),
                        {{'y', QT_TR_NOOP("&Yes")}, {'n', QT_TR_NOOP("&No")}, {'a', QT_TR_NOOP("&Abort")}});
    return a == 'y' ? 2 : a == 'n' ? 1 : 0;
  };
  p.Password = [this](const QString &, const QString & prompt, bool echo) {
    if (FBatch != BatchOff || !isatty(fileno(stdin)))
      return QString();
    finishProgress();
    std::fputs((prompt.trimmed() + " ").toUtf8().constData(), stdout);
    std::fflush(stdout);
    return readLine(echo);
  };
  // 0 = Yes, 1 = Yes to All, 2 = No, 3 = No to All, 4 = Cancel
  p.Overwrite = [this](const QString & fileName, bool) {
    if (!FConfirm)
      return 1;
    if (FBatch != BatchOff)
      return 2;   // tryb wsadowy: odpowiedzi przeczące
    const QChar a = ask(tr("Overwrite file '%1'?").arg(unixName(fileName)),
                        {{'y', QT_TR_NOOP("&Yes")}, {'n', QT_TR_NOOP("&No")}, {'a', QT_TR_NOOP("Yes to &All")},
                         {'o', QT_TR_NOOP("N&o to All")}, {'c', QT_TR_NOOP("&Cancel")}});
    return a == 'y' ? 0 : a == 'a' ? 1 : a == 'n' ? 2 : a == 'o' ? 3 : 4;
  };
  p.Resume = [this](const QString & fileName, bool partialBigger) {
    if (FBatch != BatchOff)
      return partialBigger ? 2 : 1;
    const QChar a = ask(tr("Resume transfer of '%1'?").arg(unixName(fileName)),
                        {{'y', QT_TR_NOOP("&Yes")}, {'n', QT_TR_NOOP("&No")}, {'c', QT_TR_NOOP("&Cancel")}});
    return a == 'y' ? 1 : a == 'n' ? 2 : 0;
  };
  // 0 = Abort, 1 = Retry, 2 = Skip, 3 = Skip All
  p.Error = [this](const QString & message) {
    // Tryb wsadowy: błąd operacji kończy polecenie błędem (continue: pomija plik i idzie dalej)
    if (FBatch != BatchOff)
    {
      if (FPromptError.isEmpty())
        FPromptError = message;
      else
        print(message);
      return FBatch == BatchContinue ? 2 : 0;
    }
    print(message);
    const QChar a = ask(QString(), {{'a', QT_TR_NOOP("&Abort")}, {'r', QT_TR_NOOP("&Retry")}, {'s', QT_TR_NOOP("&Skip")},
                                    {'p', QT_TR_NOOP("Ski&p all")}});
    return a == 'r' ? 1 : a == 's' ? 2 : a == 'p' ? 3 : 0;
  };
  return p;
}

// ---------------------------------------------------------------------------
bool ScriptEngine::listRemote(const QString & dir, QVector<DirEntry> & out, QString & error)
{
  QEventLoop loop;
  bool ok = false;
  auto c1 = connect(FSession->Fs, &FileSystem::listed, &loop, [&](const QString & path, const QVector<DirEntry> & e) {
    if (path == dir) { out = e; ok = true; loop.quit(); }
  });
  auto c2 = connect(FSession->Fs, &FileSystem::failed, &loop, [&](const QString & path, const QString & message) {
    if (path == dir) { error = message; loop.quit(); }
  });
  auto c3 = connect(FSession->Fs, &RemoteFileSystem::connectionLost, &loop, [&](const QString & message) {
    error = message;
    loop.quit();
  });
  FSession->Fs->list(dir);
  loop.exec();
  disconnect(c1);
  disconnect(c2);
  disconnect(c3);
  return ok;
}

bool ScriptEngine::waitOperation(int id, QString & error)
{
  QEventLoop loop;
  auto c = connect(FSession->Fs, &FileSystem::operationFinished, &loop, [&](int i, const QString & e) {
    if (i == id) { error = e; loop.quit(); }
  });
  loop.exec();
  disconnect(c);
  if (error.isEmpty() && !FPromptError.isEmpty())
    error = FPromptError;
  FPromptError.clear();
  return error.isEmpty();
}

bool ScriptEngine::runRemote(const QString & command, QString & output)
{
  if (!FSession->Fs->canExecute())
    return fail(tr("Operation not supported."));
  RemoteCommandJob job;
  job.Directory = FSession->Cwd;
  job.Command = QString(command).replace("!", "!!");
  QEventLoop loop;
  QString error, dir;
  const int id = FSession->Fs->runCommand(job);
  auto c1 = connect(FSession->Fs, &RemoteFileSystem::commandOutput, &loop, [&](int i, const QString &, const QString & o) {
    if (i == id) output += o;
  });
  auto c2 = connect(FSession->Fs, &RemoteFileSystem::commandFinished, &loop, [&](int i, const QString & d, const QString & e) {
    if (i == id) { dir = d; error = e; loop.quit(); }
  });
  loop.exec();
  disconnect(c1);
  disconnect(c2);
  if (!error.isEmpty())
    return fail(error);
  return true;
}

// Maska w ostatnim członie ścieżki (get, rm, chmod…): pliki z katalogu nadrzędnego pasujące do maski
bool ScriptEngine::expandRemote(const QString & pattern, QStringList & out, bool dirsToo)
{
  const QString full = remotePath(pattern);
  if (!hasWildcard(unixName(full)))
  {
    out << full;
    return true;
  }
  QVector<DirEntry> entries;
  QString error;
  const QString dir = unixParent(full);
  if (!listRemote(dir, entries, error))
    return fail(error);
  const QString mask = unixName(full);
  const int before = int(out.size());
  for (const DirEntry & e : std::as_const(entries))
    if (e.Name != "." && e.Name != ".." && (dirsToo || !e.IsDir) && FileMasks::matchesWildcard(mask, e.Name))
      out << (dir == "/" ? QString() : dir) + "/" + e.Name;
  if (out.size() == before && FFailOnNoMatch)
    return fail(tr("No file matching '%1' found.").arg(mask));
  return true;
}

bool ScriptEngine::expandLocal(const QString & pattern, QStringList & out)
{
  const QString full = localPath(pattern);
  const QFileInfo fi(full);
  if (!hasWildcard(fi.fileName()))
  {
    out << full;
    return true;
  }
  const QDir dir(fi.path());
  const QStringList names = dir.entryList({fi.fileName()}, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDir::Name);
  for (const QString & n : names)
    out << dir.filePath(n);
  if (names.isEmpty() && FFailOnNoMatch)
    return fail(tr("No file matching '%1' found.").arg(fi.fileName()));
  return true;
}

// Przełączniki get/put/synchronize (TScript::CopyParamParams / TransferParamParams)
bool ScriptEngine::copyParamFromSwitches(const Params & p, CopyParam & c, bool upload)
{
  c = FCopyParam;
  bool present = false;
  const QString transfer = p.value("transfer", &present);
  if (present)
  {
    if (QString("binary").startsWith(transfer, Qt::CaseInsensitive)) c.Mode = tmBinary;
    else if (QString("ascii").startsWith(transfer, Qt::CaseInsensitive)) c.Mode = tmAscii;
    else if (QString("automatic").startsWith(transfer, Qt::CaseInsensitive)) c.Mode = tmAutomatic;
    else return fail(tr("Unknown value '%1' of option '%2'.").arg(transfer, "transfer"));
  }
  if (p.has("nopreservetime")) c.PreserveTime = false;
  if (p.has("preservetime"))
  {
    c.PreserveTime = true;
    c.PreserveTimeDirs = p.value("preservetime").contains("all", Qt::CaseInsensitive);
  }
  if (p.has("nopermissions")) c.PreserveRights = false;
  const QString perms = p.value("permissions", &present);
  if (present)
  {
    quint32 mode = 0;
    if (!CopyParam::parseRights(perms, mode))
      return fail(tr("Invalid rights description '%1'").arg(perms));
    c.PreserveRights = true;
    c.Rights = mode;
  }
  const QString speed = p.value("speed", &present);
  if (present)
    c.CPSLimit = quint32(speed.toUInt() * 1024);
  const QString mask = p.value("filemask", &present);
  if (present)
  {
    QString error;
    if (!FileMasks(mask).isValid(&error))
      return fail(error);
    c.IncludeFileMask = mask;
  }
  if (p.has("resume")) c.ResumeSupport = 0;   // rsOn
  if (p.has("append"))
  {
    // -append: tylko put i tylko SFTP (jak w WinSCP – SSH_FXF_APPEND)
    if (!upload || !FSession || !FSession->Fs->canAppend())
      return fail(tr("Operation not supported."));
    c.Append = true;
  }
  if (p.has("neweronly")) c.NewerOnly = true;
  if (p.has("noneweronly")) c.NewerOnly = false;
  const QString resume = p.value("resumesupport", &present);
  if (present)
    c.ResumeSupport = resume == "on" ? 0 : resume == "off" ? 2 : 1;
  Q_UNUSED(upload);
  return true;
}

// TManagementScript::TerminalOperationProgress: "plik | rozmiar | KB/s | tryb | %"
void ScriptEngine::onProgress(const TransferProgress & p)
{
  if (p.File.isEmpty())
    return;
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  if (p.File != FProgressFile)
  {
    finishProgress();
    FProgressFile = p.File;
    FProgressStart = now;
    FLastPrint = 0;
    const CopyParam & c = FCopyParam;
    FAsciiFile = c.Mode == tmAscii ||
                 (c.Mode == tmAutomatic && FileMasks(c.AsciiFileMask).matches(unixName(p.File), false, QString(), 0, 0));
  }
  const double secs = qMax<qint64>(1, now - FProgressStart) / 1000.0;
  const int pct = p.FileSize > 0 ? int(p.FileDone * 100 / p.FileSize) : 100;
  const QString name = FTty ? minimize(p.File, 25) : p.File;
  FProgressLine = QString("%1 | %2 | %3 KB/s | %4 | %5%")
                    .arg(name, -25)
                    .arg(fmtSize(p.FileDone), 14)
                    .arg(QString::number(p.FileDone / 1024.0 / secs, 'f', 1), 6)
                    .arg(QString(FAsciiFile ? "ascii" : "binary"), -6)
                    .arg(pct, 3);
  if (FTty && now - FLastPrint >= 1000)
  {
    FLastPrint = now;
    std::fputs(("\r" + FProgressLine).toUtf8().constData(), stdout);
    std::fflush(stdout);
  }
}

void ScriptEngine::finishProgress()
{
  if (FProgressLine.isEmpty())
    return;
  const QString line = FProgressLine;
  FProgressLine.clear();
  FProgressFile.clear();
  std::fputs(((FTty ? "\r" : "") + line + "\n").toUtf8().constData(), stdout);
  std::fflush(stdout);
}

bool ScriptEngine::transfer(bool upload, const QStringList & sources, const QString & targetDir, bool move,
                            const CopyParam & params)
{
  const CopyParam saved = FCopyParam;
  FCopyParam = params;
  QEventLoop loop;
  QString error;
  bool canceled = false;
  const int id = FSession->Fs->transfer(upload, sources, targetDir, move, false, params);
  auto c1 = connect(FSession->Fs, &RemoteFileSystem::transferProgress, &loop, [&](const TransferProgress & p) {
    if (p.Id == id) onProgress(p);
  });
  auto c2 = connect(FSession->Fs, &RemoteFileSystem::transferFinished, &loop, [&](int i, const QString & e, bool c) {
    if (i == id) { error = e; canceled = c; loop.quit(); }
  });
  loop.exec();
  disconnect(c1);
  disconnect(c2);
  // Ostatni plik na 100 % (postęp przychodzi co jakiś czas)
  if (!FProgressLine.isEmpty() && !canceled && error.isEmpty())
    FProgressLine.replace(QRegularExpression("\\|\\s*\\d+%$"), "| 100%");
  finishProgress();
  FCopyParam = saved;
  const QString promptError = std::exchange(FPromptError, QString());
  if (!promptError.isEmpty())
    return fail(promptError);
  if (canceled)
    return fail(tr("Operation cancelled."));
  if (!error.isEmpty())
    return fail(error);
  return true;
}

// TRemoteFile::ListingStr
QString ScriptEngine::listingLine(const DirEntry & e) const
{
  const QDateTime t = e.Modified.toLocalTime();
  QString time;
  if (e.Modified.isValid())
  {
    const QDate d = t.date();
    const QTime tm = t.time();
    switch (e.ModifiedPrecision)
    {
      case 2: time = QString("%1 %2 %3").arg(MonthNames[d.month() - 1]).arg(d.day(), 2).arg(d.year()); break;
      case 1: time = QString("%1 %2 %3:%4 %5").arg(MonthNames[d.month() - 1]).arg(d.day(), 2).arg(tm.hour(), 2)
                       .arg(tm.minute(), 2, 10, QChar('0')).arg(d.year(), 4); break;
      default: time = QString("%1 %2 %3:%4:%5 %6").arg(MonthNames[d.month() - 1]).arg(d.day(), 2).arg(tm.hour(), 2)
                        .arg(tm.minute(), 2, 10, QChar('0')).arg(tm.second(), 2, 10, QChar('0')).arg(d.year(), 4);
    }
  }
  const QChar type = e.IsLink ? 'l' : e.IsDir ? 'd' : '-';
  const QString rights = e.Rights.isEmpty() ? QString("---------") : e.Rights.right(9);
  return QString("%1%2 %3 %4 %5 %6 %7 %8%9")
    .arg(type).arg(rights).arg("0", 3).arg(e.Owner, -8).arg(e.Group, -8).arg(e.Size, 9).arg(time, -12).arg(e.Name)
    .arg(e.IsLink && !e.LinkTarget.isEmpty() ? " -> " + e.LinkTarget : QString());
}

// ---------------------------------------------------------------------------
bool ScriptEngine::cmdHelp(const Params & p, const QString &)
{
  const QJsonArray data = helpData();
  if (p.Args.isEmpty())
  {
    QString out;
    for (const auto & v : data)
    {
      const QJsonObject o = v.toObject();
      if (!o["desc"].toString().isEmpty())
        out += QString("%1 %2\n").arg(o["name"].toString(), -8).arg(tr(o["desc"].toString().toUtf8().constData()));
    }
    print(out.trimmed());
    return true;
  }
  for (const QString & a : p.Args)
  {
    bool found = false;
    for (const auto & v : data)
      if (v.toObject()["name"].toString().compare(a, Qt::CaseInsensitive) == 0)
      {
        print(tr(v.toObject()["help"].toString().toUtf8().constData()).trimmed());
        found = true;
        break;
      }
    if (!found)
      return fail(tr("Unknown command '%1'.").arg(a));
  }
  return true;
}

// open [ protokół:// ][ użytkownik[:hasło]@ ]host[:port][/ścieżka] | strona, przełączniki
bool ScriptEngine::cmdOpen(const Params & p, const QString &)
{
  SessionData d;
  QString target = p.Args.value(0);
  if (target.isEmpty())
  {
    if (FBatch != BatchOff)
      return fail(tr("Missing parameter for command '%1'.").arg("open"));
    std::fputs(tr("Host: ").toUtf8().constData(), stdout);   // SCRIPT_HOST_PROMPT
    std::fflush(stdout);
    target = readLine(true);
    if (target.isEmpty())
      return false;
  }
  bool found = false;
  if (target.contains("://") || target.contains('@') || !target.contains('/'))
    found = SessionData::parseUrl(target.contains("://") ? target : "sftp://" + target, d);
  // Zapisana strona (WinSCP: SCRIPT_SITE_WARNING – lepiej podawać adres)
  for (const SessionData & site : SiteStore::load())
    if (site.Name == target)
    {
      d = site;
      found = true;
      QString error;
      if (!d.loadPasswords(config().masterPassword(false), error))
        print(error);
      break;
    }
  if (!found || d.HostName.isEmpty())
    return fail(tr("Host name must be specified."));
  // -rawsettings klucz=wartość … (wszystkie argumenty po nim)
  bool raw = false;
  for (const QString & sw : p.Switches)
    if (sw.compare("rawsettings", Qt::CaseInsensitive) == 0)
      raw = true;
  if (raw)
    for (int i = 1; i < p.Args.size(); ++i)
      d.setOption(p.Args[i].section('=', 0, 0), p.Args[i].section('=', 1), QString(QChar(0)));
  bool present = false;
  QString v = p.value("privatekey", &present);
  if (present) d.PublicKeyFile = localPath(v);
  v = p.value("password", &present);
  if (present) d.Password = v;
  v = p.value("passive", &present);
  if (present) d.setOptionBool("FtpPasvMode", v != "off" && v != "0", true);
  v = p.value("timeout", &present);
  if (present) d.setOptionInt("Timeout", v.toInt(), 15);
  if (p.has("explicit")) d.Ftps = 3;
  if (p.has("implicit")) d.Ftps = 1;
  FHostKey = p.value("hostkey");
  FCertificate = p.value("certificate");

  auto * session = new Session;
  session->Data = d;
  session->Fs = new RemoteFileSystem(nullptr);
  session->Fs->setPrompter(prompter());
  const auto log = std::make_shared<SessionLog>(d);
  log->addStartupInfo(d);
  session->Fs->setLog(log, QString());
  QEventLoop loop;
  QString error, home;
  bool ok = false;
  connect(session->Fs, &RemoteFileSystem::progress, &loop, [this](const QString & m) { print(m); });
  connect(session->Fs, &RemoteFileSystem::opened, &loop, [&](const QString & h) { home = h; ok = true; loop.quit(); });
  connect(session->Fs, &RemoteFileSystem::openFailed, &loop, [&](const QString & m) { error = m; loop.quit(); });
  session->Fs->open(d);
  loop.exec();
  disconnect(session->Fs, nullptr, &loop, nullptr);
  if (!ok)
  {
    delete session->Fs;
    delete session;
    return fail(error);
  }
  session->Cwd = d.RemoteDirectory.isEmpty() ? home : QDir::cleanPath(d.RemoteDirectory);
  FSessions << session;
  FSession = session;
  // Utrata połączenia: sesja zamknięta
  connect(session->Fs, &RemoteFileSystem::connectionLost, this, [this, session](const QString & m) {
    print(m);
    print(tr("Session '%1' closed.").arg(session->Data.sessionName()));
    FSessions.removeAll(session);
    if (FSession == session)
      FSession = FSessions.isEmpty() ? nullptr : FSessions.last();
    session->Fs->deleteLater();
    delete session;
  });
  print(tr("Active session: [%1] %2").arg(FSessions.size()).arg(d.sessionName()));
  return true;
}

bool ScriptEngine::cmdClose(const Params & p, const QString &)
{
  Session * s = FSession;
  if (!p.Args.isEmpty())
  {
    const int i = p.Args.first().toInt();
    if (i <= 0 || i > FSessions.size())
      return fail(tr("Invalid session number '%1'.").arg(p.Args.first()));
    s = FSessions[i - 1];
  }
  print(tr("Session '%1' closed.").arg(s->Data.sessionName()));
  disconnect(s->Fs, nullptr, this, nullptr);
  s->Fs->close();
  delete s->Fs;
  FSessions.removeAll(s);
  delete s;
  if (FSession == s)
  {
    FSession = FSessions.isEmpty() ? nullptr : FSessions.last();
    if (FSession)
      print(tr("Active session: [%1] %2").arg(FSessions.indexOf(FSession) + 1).arg(FSession->Data.sessionName()));
  }
  return true;
}

bool ScriptEngine::cmdSession(const Params & p, const QString &)
{
  if (!p.Args.isEmpty())
  {
    const int i = p.Args.first().toInt();
    if (i <= 0 || i > FSessions.size())
      return fail(tr("Invalid session number '%1'.").arg(p.Args.first()));
    FSession = FSessions[i - 1];
    print(tr("Active session: [%1] %2").arg(i).arg(FSession->Data.sessionName()));
    return true;
  }
  if (FSessions.isEmpty())
    return fail(tr("No session."));
  for (int i = 0; i < FSessions.size(); ++i)
    print(QString("%1%2  %3").arg(FSessions[i] == FSession ? "*" : " ").arg(i + 1, 3).arg(FSessions[i]->Data.sessionName()));
  return true;
}

bool ScriptEngine::cmdExit(const Params &, const QString &)
{
  FExit = true;
  return true;
}

bool ScriptEngine::cmdPwd(const Params &, const QString &)
{
  print(FSession->Cwd);
  return true;
}

bool ScriptEngine::cmdCd(const Params & p, const QString &)
{
  const QString dir = p.Args.isEmpty() ? FSession->Fs->homeDirectory() : remotePath(p.Args.first());
  QVector<DirEntry> entries;
  QString error;
  if (!listRemote(dir, entries, error))
    return fail(error);
  FSession->Cwd = dir;
  print(dir);
  return true;
}

bool ScriptEngine::cmdLs(const Params & p, const QString &)
{
  QString dir = remotePath(p.Args.value(0));
  QString mask;
  if (!p.Args.isEmpty() && hasWildcard(unixName(dir)))
  {
    mask = unixName(dir);
    dir = unixParent(dir);
  }
  QVector<DirEntry> entries;
  QString error;
  if (!listRemote(dir, entries, error))
    return fail(error);
  QString out;
  int n = 0;
  for (const DirEntry & e : std::as_const(entries))
    if (mask.isEmpty() || FileMasks::matchesWildcard(mask, e.Name))
    {
      out += listingLine(e) + "\n";
      ++n;
    }
  if (n == 0 && !mask.isEmpty() && FFailOnNoMatch)
    return fail(tr("No file matching '%1' found.").arg(mask));
  if (!out.isEmpty())
    print(out.trimmed());
  return true;
}

bool ScriptEngine::cmdLpwd(const Params &, const QString &)
{
  print(FLocalDir);
  return true;
}

bool ScriptEngine::cmdLcd(const Params & p, const QString &)
{
  const QString dir = localPath(p.Args.first());
  if (!QFileInfo(dir).isDir())
    return fail(tr("Error changing directory to '%1'.").arg(dir));
  FLocalDir = dir;
  QDir::setCurrent(dir);
  print(dir);
  return true;
}

// TManagementScript::LLsProc: "data  czas    rozmiar|<DIR> nazwa"
bool ScriptEngine::cmdLls(const Params & p, const QString &)
{
  QString dir = localPath(p.Args.value(0));
  QString mask = "*";
  if (!p.Args.isEmpty() && hasWildcard(QFileInfo(dir).fileName()))
  {
    mask = QFileInfo(dir).fileName();
    dir = QFileInfo(dir).path();
  }
  const QFileInfoList list = QDir(dir).entryInfoList({mask}, QDir::AllEntries | QDir::Hidden | QDir::NoDot, QDir::Name);
  if (list.isEmpty() && FFailOnNoMatch)
    return fail(tr("No file matching '%1' found.").arg(mask));
  const QLocale l;
  QString out;
  for (const QFileInfo & fi : list)
  {
    const QDateTime t = fi.lastModified();
    out += QString("%1  %2    %3 %4\n")
             .arg(l.toString(t.date(), QLocale::ShortFormat))
             .arg(t.time().toString("HH:mm:ss"))
             .arg(fi.isDir() ? QString("<DIR>").leftJustified(14) : QString("%1").arg(l.toString(fi.size()), 14))
             .arg(fi.fileName());
  }
  print(out.trimmed());
  return true;
}

// get [ -delete ] <plik> [ [ <plik2> … ] <katalog lokalny>/[ <maska> ] ]
bool ScriptEngine::cmdGet(const Params & p, const QString &)
{
  CopyParam c;
  if (!copyParamFromSwitches(p, c, false))
    return false;
  QStringList args = p.Args;
  QString target = FLocalDir + "/";
  if (args.size() > 1)
    target = args.takeLast();
  QStringList sources;
  for (const QString & a : args)
    if (!expandRemote(a, sources))
      return false;
  // -latest: tylko najnowszy plik spośród wybranych
  if (p.has("latest") && sources.size() > 1)
  {
    QString best;
    QDateTime bestTime;
    QHash<QString, QVector<DirEntry>> dirs;
    for (const QString & s : std::as_const(sources))
    {
      const QString parent = unixParent(s);
      if (!dirs.contains(parent))
      {
        QString error;
        listRemote(parent, dirs[parent], error);
      }
      for (const DirEntry & e : std::as_const(dirs[parent]))
        if (e.Name == unixName(s) && !e.IsDir && (best.isEmpty() || e.Modified > bestTime))
        {
          best = s;
          bestTime = e.Modified;
        }
    }
    sources = best.isEmpty() ? QStringList() : QStringList{best};
  }
  // Cel: katalog (z "/" na końcu albo istniejący) albo katalog + maska / nowa nazwa
  QString dir = localPath(target);
  if (!target.endsWith('/') && !QFileInfo(dir).isDir())
  {
    c.OperationMask = QFileInfo(dir).fileName();
    dir = QFileInfo(dir).path();
  }
  return transfer(false, sources, dir, p.has("delete"), c);
}

// put [ -delete ] <plik> [ [ <plik2> … ] <katalog zdalny>/[ <maska> ] ]
bool ScriptEngine::cmdPut(const Params & p, const QString &)
{
  CopyParam c;
  if (!copyParamFromSwitches(p, c, true))
    return false;
  QStringList args = p.Args;
  QString target = FSession->Cwd + "/";
  if (args.size() > 1)
    target = args.takeLast();
  QStringList sources;
  for (const QString & a : args)
    if (!expandLocal(a, sources))
      return false;
  if (p.has("latest") && sources.size() > 1)
  {
    QString best;
    for (const QString & s : std::as_const(sources))
      if (QFileInfo(s).isFile() && (best.isEmpty() || QFileInfo(s).lastModified() > QFileInfo(best).lastModified()))
        best = s;
    sources = best.isEmpty() ? QStringList() : QStringList{best};
  }
  QString dir = remotePath(target);
  if (!target.endsWith('/'))
  {
    // Istniejący katalog zdalny – cel; inaczej nazwa/maska w katalogu nadrzędnym
    QVector<DirEntry> entries;
    QString error;
    if (!listRemote(dir, entries, error))
    {
      c.OperationMask = unixName(dir);
      dir = unixParent(dir);
    }
  }
  return transfer(true, sources, dir, p.has("delete"), c);
}

bool ScriptEngine::cmdRm(const Params & p, const QString &)
{
  QStringList paths;
  for (const QString & a : p.Args)
    if (!expandRemote(a, paths))
      return false;
  QString error;
  if (!waitOperation(FSession->Fs->remove(paths), error))
    return fail(error);
  for (const QString & f : std::as_const(paths))
    print(f);
  return true;
}

bool ScriptEngine::cmdRmdir(const Params & p, const QString & rest)
{
  return cmdRm(p, rest);
}

bool ScriptEngine::cmdMkdir(const Params & p, const QString &)
{
  QString error;
  const QString dir = remotePath(p.Args.first());
  if (!waitOperation(FSession->Fs->createDirectory(dir, -1), error))
    return fail(error);
  print(dir);
  return true;
}

// mv <plik> [ <plik2> … ] <katalog zdalny>/[ <nowa nazwa> ]
bool ScriptEngine::cmdMv(const Params & p, const QString &)
{
  QStringList args = p.Args;
  const QString target = args.takeLast();
  QStringList sources;
  for (const QString & a : args)
    if (!expandRemote(a, sources))
      return false;
  QString targetPath = remotePath(target);
  QVector<DirEntry> entries;
  QString error;
  const bool targetIsDir = target.endsWith('/') || listRemote(targetPath, entries, error);
  if (sources.size() > 1 && !targetIsDir)
    return fail(tr("Target must be a directory."));
  for (const QString & s : std::as_const(sources))
  {
    const QString to = targetIsDir ? (targetPath == "/" ? QString() : targetPath) + "/" + unixName(s) : targetPath;
    if (!waitOperation(FSession->Fs->rename(s, to), error))
      return fail(error);
    print(s);
  }
  return true;
}

// cp – kopia na serwerze ("cp -p -r -f" w powłoce, jak TSCPFileSystem::CopyFile)
bool ScriptEngine::cmdCp(const Params & p, const QString &)
{
  QStringList args = p.Args;
  const QString target = remotePath(args.takeLast());
  QStringList sources;
  for (const QString & a : args)
    if (!expandRemote(a, sources))
      return false;
  QStringList quoted;
  for (const QString & s : std::as_const(sources))
    quoted << "\"" + CustomCommand::delimit(s, '"') + "\"";
  QString out;
  if (!runRemote(QString("cp -p -r -f %1 \"%2\"").arg(quoted.join(' '), CustomCommand::delimit(target, '"')), out))
    return false;
  if (!out.trimmed().isEmpty())
    return fail(out);
  for (const QString & s : std::as_const(sources))
    print(s);
  return true;
}

// chmod <tryb> <plik> [ <plik2> … ] – tryb ósemkowy albo "rwxr-xr-x"
bool ScriptEngine::cmdChmod(const Params & p, const QString &)
{
  QStringList args = p.Args;
  const QString modeStr = args.takeFirst();
  quint32 mode = 0;
  if (!CopyParam::parseRights(modeStr, mode))
    return fail(tr("Invalid rights description '%1'").arg(modeStr));
  QStringList paths;
  for (const QString & a : args)
    if (!expandRemote(a, paths))
      return false;
  QString error;
  if (!waitOperation(FSession->Fs->changeMode(paths, mode, ~mode & 07777, false, false), error))
    return fail(error);
  for (const QString & f : std::as_const(paths))
    print(f);
  return true;
}

// ln <cel> <dowiązanie>
bool ScriptEngine::cmdLn(const Params & p, const QString &)
{
  QString out;
  const QString link = remotePath(p.Args[1]);
  if (!runRemote(QString("ln -s \"%1\" \"%2\"").arg(CustomCommand::delimit(p.Args[0], '"'), CustomCommand::delimit(link, '"')), out))
    return false;
  if (!out.trimmed().isEmpty())
    return fail(out);
  print(link);
  return true;
}

bool ScriptEngine::cmdStat(const Params & p, const QString &)
{
  const QString path = remotePath(p.Args.first());
  QVector<DirEntry> entries;
  QString error;
  if (!listRemote(unixParent(path), entries, error))
    return fail(error);
  for (const DirEntry & e : std::as_const(entries))
    if (e.Name == unixName(path))
    {
      print(listingLine(e));
      return true;
    }
  return fail(tr("File or folder '%1' does not exist.").arg(path));
}

// checksum <algorytm> <plik> – w powłoce (sha256sum, sha1sum, md5sum, sha512sum)
bool ScriptEngine::cmdChecksum(const Params & p, const QString &)
{
  const QString alg = p.Args[0].toLower().remove('-');
  static const QMap<QString, QString> tools = {{"sha256", "sha256sum"}, {"sha1", "sha1sum"}, {"md5", "md5sum"},
                                               {"sha512", "sha512sum"}, {"sha384", "sha384sum"}, {"sha224", "sha224sum"}};
  if (!tools.contains(alg))
    return fail(tr("Unknown checksum algorithm '%1'.").arg(p.Args[0]));
  const QString path = remotePath(p.Args[1]);
  QString out;
  if (!runRemote(QString("%1 -- \"%2\"").arg(tools[alg], CustomCommand::delimit(path, '"')), out))
    return false;
  const QString hash = out.section(' ', 0, 0).trimmed();
  if (!QRegularExpression("^[0-9a-f]+$").match(hash).hasMatch())
    return fail(out);
  print(QString("%1 %2").arg(hash, path));
  return true;
}

bool ScriptEngine::cmdCall(const Params &, const QString & rest)
{
  QString out;
  if (!runRemote(rest, out))
    return false;
  if (!out.isEmpty())
    print(out.endsWith('\n') ? out.chopped(1) : out);
  return true;
}

bool ScriptEngine::cmdEcho(const Params &, const QString & rest)
{
  QString error;
  print(tokenize(rest, &error).join(' '));
  return true;
}

// option [ <opcja> [ <wartość> ] ] – lista w formacie "%-15s %-10s"
bool ScriptEngine::cmdOption(const Params & p, const QString &)
{
  static const QStringList names = {"echo", "batch", "confirm", "transfer", "synchdelete", "exclude", "include",
                                    "reconnecttime", "failonnomatch"};
  static const QStringList batchNames = {"off", "on", "abort", "continue"};
  auto line = [](const QString & n, const QString & v) { return QString("%1 %2").arg(n, -15).arg(v, -10).trimmed(); };
  auto toggle = [](bool b) { return b ? QStringLiteral("on") : QStringLiteral("off"); };
  QString name;
  if (!p.Args.isEmpty())
  {
    for (const QString & n : names)
      if (n.startsWith(p.Args[0], Qt::CaseInsensitive))
      {
        name = n;
        break;
      }
    if (name.isEmpty())
      return fail(tr("Unknown option '%1'.").arg(p.Args[0]));
  }
  const QString value = p.Args.value(1).toLower();
  const bool set = p.Args.size() > 1;
  auto parseToggle = [&](bool & target) {
    if (value != "on" && value != "off")
      return fail(tr("Unknown value '%1' of option '%2'.").arg(value, name));
    target = value == "on";
    return true;
  };
  QStringList out;
  if (name.isEmpty() || name == "echo")
  {
    if (set && !parseToggle(FEcho)) return false;
    out << line("echo", toggle(FEcho));
  }
  if (name.isEmpty() || name == "batch")
  {
    if (set)
    {
      const int i = int(batchNames.indexOf(value));
      if (i < 0)
        return fail(tr("Unknown value '%1' of option '%2'.").arg(value, name));
      FBatch = Batch(i);
    }
    out << line("batch", batchNames[FBatch]);
  }
  if (name.isEmpty() || name == "confirm")
  {
    if (set && !parseToggle(FConfirm)) return false;
    out << line("confirm", toggle(FConfirm));
  }
  if (name.isEmpty() || name == "transfer")
  {
    if (set)
    {
      if (QString("binary").startsWith(value)) FCopyParam.Mode = tmBinary;
      else if (QString("ascii").startsWith(value)) FCopyParam.Mode = tmAscii;
      else if (QString("automatic").startsWith(value)) FCopyParam.Mode = tmAutomatic;
      else return fail(tr("Unknown value '%1' of option '%2'.").arg(value, name));
    }
    out << line("transfer", FCopyParam.Mode == tmBinary ? "binary" : FCopyParam.Mode == tmAscii ? "ascii" : "automatic");
  }
  if (name.isEmpty() || name == "include" || name == "exclude")
  {
    if (set)
      FCopyParam.IncludeFileMask = name == "include" ? p.Args[1] : "| " + p.Args[1];
    out << line(name.isEmpty() ? "include" : name, FCopyParam.IncludeFileMask);
  }
  if (name.isEmpty() || name == "failonnomatch")
  {
    if (set && !parseToggle(FFailOnNoMatch)) return false;
    out << line("failonnomatch", toggle(FFailOnNoMatch));
  }
  if (name == "synchdelete" || name == "reconnecttime")
    out << line(name, set ? value : QString("off"));
  print(out.join('\n'));
  return true;
}

bool ScriptEngine::cmdAscii(const Params &, const QString &)
{
  FCopyParam.Mode = tmAscii;
  return true;
}

bool ScriptEngine::cmdBinary(const Params &, const QString &)
{
  FCopyParam.Mode = tmBinary;
  return true;
}

// synchronize local|remote|both [ <katalog lokalny> [ <katalog zdalny> ] ]
bool ScriptEngine::cmdSynchronize(const Params & p, const QString &)
{
  SyncParams sp;
  const QString mode = p.Args[0].toLower();
  if (QString("remote").startsWith(mode)) sp.Mode = SyncParams::Remote;
  else if (QString("local").startsWith(mode)) sp.Mode = SyncParams::Local;
  else if (QString("both").startsWith(mode)) sp.Mode = SyncParams::Both;
  else return fail(tr("Unknown value '%1' of option '%2'.").arg(p.Args[0], "synchronize"));
  const QString localDir = localPath(p.Args.value(1));
  const QString remoteDir = remotePath(p.Args.value(2));
  sp.Delete = p.has("delete");
  sp.Mirror = p.has("mirror");
  sp.PreviewChanges = false;
  bool present = false;
  const QString criteria = p.value("criteria", &present).toLower();
  if (present)
  {
    sp.ByTime = criteria.contains("time") || criteria == "either";
    sp.BySize = criteria.contains("size") || criteria == "either";
    sp.ByChecksum = criteria.contains("checksum");
  }
  CopyParam c;
  if (!copyParamFromSwitches(p, c, sp.Mode != SyncParams::Local))
    return false;
  sp.IncludeFileMask = c.IncludeFileMask;
  print(tr("Local '%1' %2 Remote '%3'").arg(localDir, sp.Mode == SyncParams::Both ? "<=>" : sp.Mode == SyncParams::Remote ? "=>" : "<=",
                                            remoteDir));
  print(tr("Comparing..."));
  QVector<SyncItem> items;
  QString error;
  {
    QEventLoop loop;
    const int id = FSession->Fs->synchronizeCollect(sp, localDir, remoteDir);
    auto c1 = connect(FSession->Fs, &RemoteFileSystem::syncCollected, &loop,
                      [&](int i, const QVector<SyncItem> & it, const QString & e, bool) {
      if (i == id) { items = it; error = e; loop.quit(); }
    });
    loop.exec();
    disconnect(c1);
  }
  if (!error.isEmpty())
    return fail(error);
  QVector<SyncItem> checked;
  for (const SyncItem & it : std::as_const(items))
    if (it.Checked)
      checked << it;
  if (checked.isEmpty())
  {
    print(tr("Nothing to synchronize."));
    return true;
  }
  if (p.has("preview"))
  {
    // SCRIPT_SYNC_*: lista różnic bez wykonania
    print(tr("Differences found:"));
    for (const SyncItem & it : std::as_const(checked))
    {
      QString s;
      switch (it.Act)
      {
        case SyncItem::UploadNew: s = tr("New local file %1").arg(it.localPath()); break;
        case SyncItem::DownloadNew: s = tr("New remote file %1").arg(it.remotePath()); break;
        case SyncItem::UploadUpdate: s = tr("Local file %1 newer than remote file %2").arg(it.localPath(), it.remotePath()); break;
        case SyncItem::DownloadUpdate: s = tr("Remote file %1 newer than local file %2").arg(it.remotePath(), it.localPath()); break;
        case SyncItem::DeleteRemote: s = tr("Orphan remote file %1").arg(it.remotePath()); break;
        case SyncItem::DeleteLocal: s = tr("Orphan local file %1").arg(it.localPath()); break;
        default: continue;
      }
      print(s);
    }
    return true;
  }
  print(tr("Synchronizing..."));
  const CopyParam saved = FCopyParam;
  FCopyParam = c;
  QEventLoop loop;
  bool canceled = false;
  const int id = FSession->Fs->synchronizeExecute(checked, false, c);
  auto c1 = connect(FSession->Fs, &RemoteFileSystem::transferProgress, &loop, [&](const TransferProgress & pr) {
    if (pr.Id == id) onProgress(pr);
  });
  auto c2 = connect(FSession->Fs, &RemoteFileSystem::transferFinished, &loop, [&](int i, const QString & e, bool cn) {
    if (i == id) { error = e; canceled = cn; loop.quit(); }
  });
  loop.exec();
  disconnect(c1);
  disconnect(c2);
  if (!FProgressLine.isEmpty() && !canceled && error.isEmpty())
    FProgressLine.replace(QRegularExpression("\\|\\s*\\d+%$"), "| 100%");
  finishProgress();
  FCopyParam = saved;
  for (const SyncItem & it : std::as_const(checked))
    if (it.Act == SyncItem::DeleteRemote || it.Act == SyncItem::DeleteLocal)
      print(tr("'%1' deleted").arg(it.Act == SyncItem::DeleteRemote ? it.remotePath() : it.localPath()));
  if (canceled)
    return fail(tr("Operation cancelled."));
  if (!error.isEmpty())
    return fail(error);
  return true;
}

// TScript::KeepUpToDateProc + TConsoleRunner::ScriptSynchronizeStartStop (TSynchronizeController):
// obserwacja katalogu lokalnego (z podkatalogami) i odzwierciedlanie zmian na zdalnym, aż do Ctrl-C
namespace
{
volatile std::sig_atomic_t KeepUpToDateAborted = 0;
void keepUpToDateSigint(int) { KeepUpToDateAborted = 1; }
}

bool ScriptEngine::cmdKeepUpToDate(const Params & p, const QString &)
{
  const QString localDir = localPath(p.Args.value(0));
  const QString remoteDir = remotePath(p.Args.value(1));
  if (!QFileInfo(localDir).isDir())
    return fail(tr("Error listing directory '%1'.").arg(localDir));
  CopyParam c;
  if (!copyParamFromSwitches(p, c, true))
    return false;
  // spNoConfirmation | spNoRecurse | spSubDirs (+ spDelete): każdy zmieniony katalog osobno
  SyncParams sp;
  sp.Mode = SyncParams::Remote;
  sp.Delete = p.has("delete");
  sp.PreviewChanges = false;
  sp.NoRecurse = true;
  sp.SubDirs = true;
  sp.IncludeFileMask = c.IncludeFileMask;
  print(tr("Watching for changes, press Ctrl-C to abort..."));   // SCRIPT_KEEPING_UP_TO_DATE

  auto remoteFor = [&](const QString & dir) {
    const QString rel = QDir(localDir).relativeFilePath(dir);
    return rel == "." ? remoteDir : FileSystem::join(remoteDir, rel);
  };
  QFileSystemWatcher watcher;
  auto watchTree = [&](const QString & dir) {
    QStringList dirs{dir};
    QDirIterator it(dir, QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext())
      dirs << it.next();
    QStringList add;
    for (const QString & d : std::as_const(dirs))
      if (!watcher.directories().contains(d))
        add << d;
    if (!add.isEmpty())
      watcher.addPaths(add);
  };
  print(tr("Scanning '%1' for subdirectories...").arg(localDir));   // SYNCHRONIZE_SCAN
  watchTree(localDir);
  print(tr("Watching for changes in %1 directories...").arg(watcher.directories().size()));   // SYNCHRONIZE_START

  // Jedna synchronizacja katalogu (TScript::Synchronize): porównanie i wysłanie bez potwierdzeń
  auto synchronize = [&](const QString & dir) -> bool {
    QVector<SyncItem> items;
    QString error;
    {
      QEventLoop loop;
      const int id = FSession->Fs->synchronizeCollect(sp, dir, remoteFor(dir));
      auto c1 = connect(FSession->Fs, &RemoteFileSystem::syncCollected, &loop,
                        [&](int i, const QVector<SyncItem> & it, const QString & e, bool) {
        if (i == id) { items = it; error = e; loop.quit(); }
      });
      loop.exec();
      disconnect(c1);
    }
    QVector<SyncItem> checked;
    for (const SyncItem & it : std::as_const(items))
      if (it.Checked)
        checked << it;
    if (error.isEmpty() && !checked.isEmpty())
    {
      QEventLoop loop;
      bool canceled = false;
      const int id = FSession->Fs->synchronizeExecute(checked, false, c);
      auto c1 = connect(FSession->Fs, &RemoteFileSystem::transferProgress, &loop, [&](const TransferProgress & pr) {
        if (pr.Id == id) onProgress(pr);
      });
      auto c2 = connect(FSession->Fs, &RemoteFileSystem::transferFinished, &loop, [&](int i, const QString & e, bool cn) {
        if (i == id) { error = e; canceled = cn; loop.quit(); }
      });
      loop.exec();
      disconnect(c1);
      disconnect(c2);
      if (!FProgressLine.isEmpty() && !canceled && error.isEmpty())
        FProgressLine.replace(QRegularExpression("\\|\\s*\\d+%$"), "| 100%");
      finishProgress();
      for (const SyncItem & it : std::as_const(checked))
        if (it.Act == SyncItem::DeleteRemote)
          print(tr("'%1' deleted").arg(it.remotePath()));   // SCRIPT_SYNCHRONIZE_DELETED
    }
    if (!error.isEmpty())
    {
      // jak SynchronizeControllerSynchronize: przy "option batch continue" błąd nie przerywa obserwacji
      print(error.trimmed());
      return FBatch == BatchContinue;
    }
    return true;
  };

  KeepUpToDateAborted = 0;
  struct sigaction sa = {}, old = {};
  sa.sa_handler = keepUpToDateSigint;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGINT, &sa, &old);

  QSet<QString> pending;
  QElapsedTimer sinceChange;
  bool ok = true;
  connect(&watcher, &QFileSystemWatcher::directoryChanged, &watcher, [&](const QString & d) {
    pending.insert(d);
    sinceChange.restart();
  });
  QEventLoop loop;
  QTimer tick;
  tick.setInterval(100);
  bool busy = false;
  connect(&tick, &QTimer::timeout, &loop, [&] {
    if (KeepUpToDateAborted)
    {
      loop.quit();
      return;
    }
    // Zmiany zbierane przez chwilę (seria zapisów to jedna synchronizacja)
    if (busy || pending.isEmpty() || sinceChange.elapsed() < 500)
      return;
    busy = true;
    QStringList dirs(pending.begin(), pending.end());
    pending.clear();
    dirs.sort();
    for (const QString & d : std::as_const(dirs))
    {
      if (!QFileInfo(d).isDir())
        continue;   // usunięty katalog – zmianę zgłasza katalog nadrzędny
      print(tr("Change in '%1' detected.").arg(d));   // SYNCHRONIZE_CHANGE
      watchTree(d);
      if (!synchronize(d))
      {
        ok = false;
        loop.quit();
        break;
      }
      if (KeepUpToDateAborted)
        break;
    }
    busy = false;
  });
  tick.start();
  loop.exec();
  sigaction(SIGINT, &old, nullptr);
  if (!ok)
    return false;
  // Ctrl-C (TConsoleRunner::Aborted): "Terminated by user.", koniec skryptu z kodem 1
  print(tr("Terminated by user."));
  FExit = true;
  return false;
}

// ---------------------------------------------------------------------------
bool ScriptEngine::isScriptCommandLine(const QStringList & args)
{
  for (const QString & a : args)
  {
    const QString l = a.toLower();
    if (l.startsWith("/script=") || l.startsWith("-script=") || l == "/command" || l == "-command" ||
        l == "/console" || l == "-console")
      return true;
  }
  return false;
}

// TConsoleRunner::Run: skrypt, potem polecenia z /command, potem wejście (prompt "tuxscp> ", w WinSCP "winscp> ")
int ScriptEngine::run(const QStringList & args)
{
  QStringList commands;
  QString scriptFile;
  QStringList parameters;
  bool console = false, nonInteractive = false;
  for (int i = 1; i < args.size(); ++i)
  {
    const QString a = args[i];
    const QString l = a.toLower();
    const QString opt = l.startsWith('-') || l.startsWith('/') ? l.mid(1) : QString();
    if (opt.startsWith("script="))
      scriptFile = a.mid(8);
    else if (opt == "command")
    {
      while (i + 1 < args.size() && !args[i + 1].startsWith('/') && !args[i + 1].startsWith('-'))
        commands << args[++i];
    }
    else if (opt == "parameter")
    {
      if (i + 1 < args.size() && args[i + 1] == "//")
        ++i;
      while (i + 1 < args.size())
        parameters << args[++i];
    }
    else if (opt.startsWith("log="))
    {
      config().Logging = true;
      config().LogFileName = a.mid(5);
    }
    else if (opt.startsWith("loglevel="))
      config().LogProtocol = qBound(-1, l.mid(10).toInt(), 2);
    else if (opt.startsWith("xmllog="))
    {
      config().LogActions = true;
      config().ActionsLogFileName = a.mid(8);
    }
    else if (opt == "console")
      console = true;
    else if (opt == "nointeractiveinput")
      nonInteractive = true;
  }

  ScriptEngine engine;
  // Hasło główne (zapisane strony) – pytanie w konsoli
  config().MasterPasswordPrompt = [&engine] {
    std::fputs(tr("Master password: ").toUtf8().constData(), stdout);
    std::fflush(stdout);
    return engine.readLine(false);
  };
  // %1%, %2% … (/parameter) i %TIMESTAMP#format% (TConsoleRunner::ExpandCommand)
  auto expand = [&](QString cmd) {
    for (int i = 0; i < parameters.size(); ++i)
      cmd.replace(QString("%%1%").arg(i + 1), parameters[i]);
    static const QRegularExpression ts("%TIMESTAMP(?:#([^%]*))?%", QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch m;
    while ((m = ts.match(cmd)).hasMatch())
    {
      QString fmt = m.captured(1).isEmpty() ? QString("yyyymmddhhnnss") : m.captured(1);
      // Format Delphi: yyyy mm dd hh nn ss -> Qt
      fmt.replace("nn", "mm_MINUTES_").replace("mm", "MM").replace("MM_MINUTES_", "mm").replace("hh", "HH");
      cmd.replace(m.capturedStart(), m.capturedLength(), QDateTime::currentDateTime().toString(fmt));
    }
    return cmd;
  };
  bool anyError = false;
  auto runList = [&](const QStringList & list) {
    for (const QString & c : list)
    {
      const bool ok = engine.command(expand(c));
      if (!ok)
      {
        anyError = true;
        if (engine.batch() == BatchAbort)
          return false;
      }
      if (engine.exitRequested())
        return false;
    }
    return true;
  };
  bool go = true;
  if (!scriptFile.isEmpty())
  {
    QFile f(QDir::current().absoluteFilePath(scriptFile));
    if (!f.open(QIODevice::ReadOnly))
    {
      engine.print(tr("Cannot open file '%1'.").arg(scriptFile));
      return 1;
    }
    go = runList(QString::fromUtf8(f.readAll()).split('\n'));
  }
  if (go && !commands.isEmpty())
    go = runList(commands);
  // Dalej polecenia ze standardowego wejścia (interaktywnie na terminalu)
  if (go && !engine.exitRequested() && !nonInteractive)
  {
    const bool tty = isatty(fileno(stdin));
    if (tty || console || (scriptFile.isEmpty() && commands.isEmpty()))
    {
      engine.startInteractive();
      for (;;)
      {
        if (tty)
        {
          std::fputs("tuxscp> ", stdout);   // WinSCP: "winscp> "
          std::fflush(stdout);
        }
        const QString line = engine.readLine(true);
        if (line.isNull())
          break;
        if (!engine.command(expand(line)))
          anyError = true;
        if (engine.exitRequested())
          break;
      }
    }
  }
  return anyError ? 1 : 0;
}
