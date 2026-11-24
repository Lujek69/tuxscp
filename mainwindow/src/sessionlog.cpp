// SPDX-License-Identifier: GPL-3.0-or-later
#include "sessionlog.h"
#include "config.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSysInfo>
#include <QTimeZone>
#include <unistd.h>

namespace {

QString validFileName(QString s)
{
  return s.replace(QRegularExpression(R"([/\\:*?"<>|])"), "_");
}

QString xmlEscape(QString s)
{
  return s.replace('&', "&amp;").replace('"', "&quot;").replace('<', "&lt;").replace('>', "&gt;");
}

// StandardTimestamp: czas UTC z milisekundami i "Z"
QString standardTimestamp(const QDateTime & t = QDateTime::currentDateTimeUtc())
{
  return t.toUTC().toString("yyyy-MM-ddTHH:mm:ss.zzz") + "Z";
}

thread_local Log::Channel g_channel;

} // namespace

QString SessionLog::expandFileName(const QString & pattern, const QDateTime & started, const SessionData * d)
{
  // %ZMIENNA% (jak ExpandEnvironmentVariables), %TEMP% = katalog tymczasowy, ~ = katalog domowy
  QString s = pattern;
  static const QRegularExpression env(R"(%([A-Za-z_][A-Za-z0-9_]*)%)");
  for (auto m = env.match(s); m.hasMatch(); m = env.match(s))
  {
    const QString name = m.captured(1);
    QString v = qEnvironmentVariable(name.toLocal8Bit().constData());
    if (v.isEmpty() && (name.compare("TEMP", Qt::CaseInsensitive) == 0 || name.compare("TMP", Qt::CaseInsensitive) == 0))
      v = QDir::tempPath();
    s.replace(m.capturedStart(), m.capturedLength(), v);
  }
  if (s.startsWith("~/"))
    s = QDir::homePath() + s.mid(1);
  s.replace('\\', '/');
  QString out;
  for (int i = 0; i < s.size(); ++i)
  {
    if (s[i] != '!' || i + 1 >= s.size()) { out += s[i]; continue; }
    const QChar c = s[++i].toLower();
    if (c == 'y') out += started.toString("yyyy");
    else if (c == 'm') out += started.toString("MM");
    else if (c == 'd') out += started.toString("dd");
    else if (c == 't') out += started.toString("HHmmss");
    else if (c == 'p') out += QString::number(getpid());
    else if (c == '@') out += d ? validFileName(d->HostName) : QStringLiteral("nohost");
    else if (c == 's') out += d ? validFileName(d->sessionName()) : QStringLiteral("nosession");
    else if (c == '!') out += '!';
    else { out += '!'; out += s[i]; }
  }
  return out;
}

SessionLog::SessionLog(const SessionData & session)
{
  const Configuration & cfg = config();
  FLogging = cfg.Logging;
  FLevel = cfg.LogProtocol;
  FSensitive = cfg.LogSensitive;
  FAppend = cfg.LogFileAppend;
  FMaxSize = cfg.LogMaxSize;
  FMaxCount = cfg.LogMaxCount;
  const QDateTime started = QDateTime::currentDateTime();
  if (FLogging && !cfg.LogFileName.isEmpty())
    FFileName = expandFileName(cfg.LogFileName, started, &session);
  if (cfg.LogActions && !cfg.ActionsLogFileName.isEmpty())
  {
    FActionsFileName = expandFileName(cfg.ActionsLogFileName, started, &session);
    QDir().mkpath(QFileInfo(FActionsFileName).path());
    FActions.setFileName(FActionsFileName);
    if (FActions.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
      FActions.write("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
      FActions.write(QString("<session xmlns=\"http://winscp.net/schema/session/1.0\" name=\"%1\" start=\"%2\">\n")
                       .arg(xmlEscape(session.sessionName()), standardTimestamp()).toUtf8());
      FActions.flush();
    }
  }
}

SessionLog::~SessionLog()
{
  QMutexLocker l(&FMutex);
  if (FActions.isOpen())
  {
    FActions.write("</session>\n");
    FActions.close();
  }
}

void SessionLog::openFile()
{
  if (FFileName.isEmpty() || FFileFailed)
    return;
  QDir().mkpath(QFileInfo(FFileName).path());
  FFile.setFileName(FFileName);
  if (!FFile.open(QIODevice::WriteOnly | (FAppend ? QIODevice::Append : QIODevice::Truncate)))
    FFileFailed = true;   // jak WinSCP: wyłączenie zapisu do pliku po błędzie
  else
    checkSize(0);
}

// Rotacja (TSessionLog::CheckSize): plik -> plik.1 -> plik.2 …, najstarsze ponad LogMaxCount usuwane
void SessionLog::checkSize(qint64 addition)
{
  if (FMaxSize <= 0 || FFile.size() + addition < FMaxSize)
    return;
  FFile.close();
  auto part = [this](int i) { return i >= 1 ? QString("%1.%2").arg(FFileName).arg(i) : FFileName; };
  int index = 0;
  while (QFile::exists(part(index + 1)))
    ++index;
  for (; index >= 0; --index)
  {
    if (FMaxCount > 0 && index >= FMaxCount)
      QFile::remove(part(index));
    else
      QFile::rename(part(index), part(index + 1));
  }
  FFile.setFileName(FFileName);
  if (!FFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
    FFileFailed = true;
}

void SessionLog::write(const QByteArray & line)
{
  if (!FFile.isOpen())
    openFile();
  if (!FFile.isOpen())
    return;
  checkSize(line.size());
  FFile.write(line);
  FFile.flush();
}

void SessionLog::add(char mark, const QString & text, const QString & prefix)
{
  if (!FLogging)
    return;
  QMutexLocker l(&FMutex);
  const QString time = QDateTime::currentDateTime().toString(" yyyy-MM-dd HH:mm:ss.zzz ");
  for (const QString & line : text.split('\n'))
    write((QChar(QLatin1Char(mark)) + time + prefix + QString(line).remove('\r') + "\n").toUtf8());
}

void SessionLog::addSeparator(const QString & prefix)
{
  add('.', "--------------------------------------------------------------------------", prefix);
}

// DoAddStartupInfo: środowisko i dane sesji
void SessionLog::addStartupInfo(const SessionData & d, const QString & prefix)
{
  if (!FLogging)
    return;
  const QString level = (FLevel <= -1 ? "Reduced" : FLevel == 0 ? "Normal" : FLevel == 1 ? "Debug 1" : "Debug 2") +
                        QString(FSensitive ? ", Logging passwords" : "") +
                        (FMaxSize > 0 ? QString(", Rotating after: %1").arg(FMaxSize) +
                                          (FMaxCount > 0 ? QString(", Keeping at most %1 logs").arg(FMaxCount) : QString())
                                      : QString());
  auto sens = [this](const QString & s) { return FSensitive && !s.isEmpty() ? s : QString(s.isEmpty() ? "No" : "Yes"); };
  if (prefix.isEmpty())
  {
    addSeparator();
    const QString version = QCoreApplication::applicationVersion().isEmpty() ? QStringLiteral("(development)")
                                                                              : QCoreApplication::applicationVersion();
    add('.', QString("LinuxSCP Version %1 (OS %2, Qt %3)").arg(version, QSysInfo::prettyProductName(), qVersion()));
    add('.', "Configuration: " + Configuration::iniPath());
    add('.', "Log level: " + level);
    add('.', "Local account: " + qEnvironmentVariable("USER"));
    add('.', "Working directory: " + QDir::currentPath());
    add('.', QString("Process ID: %1").arg(getpid()));
    add('.', "Time zone: " + QString::fromUtf8(QTimeZone::systemTimeZoneId()));
    add('.', "Login time: " + QLocale().toString(QDateTime::currentDateTime(), QLocale::LongFormat));
    addSeparator();
  }
  static const char * const protocols[] = {"SCP", "SFTP (SCP)", "SFTP", "", "", "FTP", "WebDAV", "S3"};
  const int af = d.optionInt("AddressFamily", 0);
  add('.', "Session name: " + d.sessionName() + (d.Name.isEmpty() ? " (Ad-Hoc site)" : " (Site)"), prefix);
  add('.', QString("Host name: %1 (%2Port: %3)").arg(d.HostName, af == 1 ? "IPv4, " : af == 2 ? "IPv6, " : "").arg(d.PortNumber), prefix);
  add('.', QString("User name: %1 (Password: %2, Key file: %3)").arg(d.UserName, sens(d.Password), sens(d.PublicKeyFile)), prefix);
  const bool ssh = d.Protocol == fsSFTP || d.Protocol == fsSFTPonly || d.Protocol == fsSCPonly;
  if (ssh)
  {
    add('.', QString("Tunnel: %1").arg(d.optionBool("Tunnel", false) ? "Yes" : "No"), prefix);
    if (d.optionBool("Tunnel", false))
      add('.', QString("Tunnel: Host name: %1 (Port: %2)").arg(d.option("TunnelHostName")).arg(d.optionInt("TunnelPortNumber", 22)), prefix);
  }
  add('.', QString("Transfer Protocol: %1").arg(QString::fromLatin1(protocols[qBound(0, d.Protocol, 7)])), prefix);
  add('.', QString("Timeout: %1 sec").arg(d.optionInt("Timeout", 15)), prefix);
  static const char * const proxies[] = {"None", "SOCKS4", "SOCKS5", "HTTP", "Telnet", "Local"};
  const int pm = qBound(0, d.optionInt("ProxyMethod", 0), 5);
  add('.', QString("Proxy: %1").arg(QString::fromLatin1(proxies[pm])), prefix);
  if (pm)
    add('.', QString("Proxy: Host name: %1 (Port: %2); User name: %3 (Password: %4)")
               .arg(d.option("ProxyHost")).arg(d.optionInt("ProxyPort", 80)).arg(d.option("ProxyUsername"), sens(d.ProxyPassword)), prefix);
  if (ssh)
    add('.', QString("SSH protocol version: 2; Compression: %1").arg(d.optionBool("Compression", false) ? "Yes" : "No"), prefix);
  if (d.Protocol == fsFTP || d.Protocol == fsWebDAV || d.Protocol == fsS3)
    add('.', QString("FTPS/TLS: %1").arg(d.Ftps == 0 ? "None" : d.Ftps == 1 ? "Implicit" : "Explicit TLS"), prefix);
  add('.', "Local directory: " + (d.LocalDirectory.isEmpty() ? QString("default") : d.LocalDirectory) +
             ", Remote directory: " + (d.RemoteDirectory.isEmpty() ? QString("home") : d.RemoteDirectory), prefix);
  addSeparator(prefix);
}

void SessionLog::action(const Action & a)
{
  QMutexLocker l(&FMutex);
  if (!FActions.isOpen())
    return;
  QString s = QString("  <%1%2>\n").arg(a.Name, a.Recursive ? " recursive=\"true\"" : "");
  for (const auto & [name, value] : a.Parameters)
    s += value.isEmpty() ? QString("    <%1 />\n").arg(name) : QString("    <%1 value=\"%2\" />\n").arg(name, xmlEscape(value));
  if (a.Success)
    s += "    <result success=\"true\" />\n";
  else if (a.Error.isEmpty())
    s += "    <result success=\"false\" />\n";
  else
  {
    s += "    <result success=\"false\">\n";
    for (const QString & m : a.Error.split("\n\n", Qt::SkipEmptyParts))
      s += "      <message>" + xmlEscape(m.trimmed()) + "</message>\n";
    s += "    </result>\n";
  }
  s += QString("  </%1>\n").arg(a.Name);
  FActions.write(s.toUtf8());
  FActions.flush();
}

// ---------------------------------------------------------------------------
void Log::setChannel(const Channel & c) { g_channel = c; }
const Log::Channel & Log::channel() { return g_channel; }

void Log::message(const QString & s) { if (enabled()) g_channel.Log->add('.', s, g_channel.Prefix); }
void Log::sent(const QString & s) { if (enabled()) g_channel.Log->add('>', s, g_channel.Prefix); }
void Log::received(const QString & s) { if (enabled()) g_channel.Log->add('<', s, g_channel.Prefix); }
void Log::error(const QString & s) { if (enabled()) g_channel.Log->add('!', s, g_channel.Prefix); }
void Log::exception(const QString & s) { if (enabled()) g_channel.Log->add('*', s, g_channel.Prefix); }

QString Log::sensitive(const QString & s)
{
  if (enabled() && g_channel.Log->sensitive() && !s.isEmpty())
    return s;
  return s.isEmpty() ? QStringLiteral("No") : QStringLiteral("Yes");
}

void Log::action(const SessionLog::Action & a)
{
  if (g_channel.Log)
    g_channel.Log->action(a);
}
