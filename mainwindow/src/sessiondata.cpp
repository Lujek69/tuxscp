// SPDX-License-Identifier: GPL-3.0-or-later
#include "sessiondata.h"

#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QTextStream>
#include <QUrl>

QString SessionData::defaultName() const
{
  QString host = HostName;
  if (PortNumber != defaultPort(Protocol))
    host += ':' + QString::number(PortNumber);
  return UserName.isEmpty() ? host : UserName + '@' + host;
}

int SessionData::defaultPort(int protocol)
{
  switch (protocol)
  {
    case fsFTP: return 21;
    case fsWebDAV: return 80;
    case fsS3: return 443;
    default: return 22;
  }
}

bool SessionData::parseUrl(const QString & url, SessionData & out)
{
  const QUrl u(url, QUrl::TolerantMode);
  const QString scheme = u.scheme().toLower();
  if (scheme == "sftp") out.Protocol = fsSFTPonly;
  else if (scheme == "scp") out.Protocol = fsSCPonly;
  else if (scheme == "ftp") out.Protocol = fsFTP;
  else if (scheme == "dav" || scheme == "http") out.Protocol = fsWebDAV;
  else return false;
  if (u.host().isEmpty())
    return false;
  out.HostName = u.host();
  out.PortNumber = u.port(defaultPort(out.Protocol));
  out.UserName = u.userName();
  out.Password = u.password();
  if (!u.path().isEmpty() && u.path() != "/")
    out.RemoteDirectory = u.path();
  return true;
}

// ---------------------------------------------------------------------------
// WinSCP koduje nazwy stron jak URL (spacja = %20, '/' zostaje jako separator folderów)
QString SiteStore::encodeName(const QString & name)
{
  QString out;
  for (const QChar c : name)
  {
    const ushort u = c.unicode();
    if ((u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') ||
        QStringLiteral("-_.@/~!*'()").contains(c))
      out += c;
    else
      for (const char b : QString(c).toUtf8())
        out += QString("%%1").arg(uchar(b), 2, 16, QChar('0')).toUpper();
  }
  return out;
}

QString SiteStore::decodeName(const QString & encoded)
{
  return QUrl::fromPercentEncoding(encoded.toUtf8());
}

QString SiteStore::path()
{
  return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/LinuxSCP/WinSCP.ini";
}

QList<SessionData> SiteStore::load()
{
  QList<SessionData> out;
  QFile f(path());
  if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
    return out;
  QTextStream in(&f);
  SessionData * cur = nullptr;
  while (!in.atEnd())
  {
    const QString line = in.readLine().trimmed();
    if (line.startsWith('['))
    {
      cur = nullptr;
      const QString section = line.mid(1, line.size() - 2);
      if (section.startsWith("Sessions\\"))
      {
        out.append(SessionData());
        cur = &out.last();
        cur->Name = decodeName(section.mid(9));
      }
      continue;
    }
    if (!cur)
      continue;
    const int eq = line.indexOf('=');
    if (eq <= 0)
      continue;
    const QString key = line.left(eq);
    const QString value = line.mid(eq + 1);
    if (key == "HostName") cur->HostName = value;
    else if (key == "PortNumber") cur->PortNumber = value.toInt();
    else if (key == "UserName") cur->UserName = value;
    else if (key == "FSProtocol") cur->Protocol = value.toInt();
    else if (key == "PublicKeyFile") cur->PublicKeyFile = decodeName(value);
    else if (key == "RemoteDirectory") cur->RemoteDirectory = decodeName(value);
    else if (key == "LocalDirectory") cur->LocalDirectory = decodeName(value);
    else if (key == "Note") cur->Note = decodeName(value);
  }
  // Domyślny port, gdy brak w pliku (WinSCP nie zapisuje wartości domyślnych)
  for (SessionData & s : out)
    if (s.PortNumber == 0)
      s.PortNumber = SessionData::defaultPort(s.Protocol);
  return out;
}

bool SiteStore::save(const QList<SessionData> & sites)
{
  QDir().mkpath(QFileInfo(path()).path());
  QFile f(path());
  if (!f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate))
    return false;
  QTextStream out(&f);
  for (const SessionData & s : sites)
  {
    out << "[Sessions\\" << encodeName(s.Name) << "]\n";
    out << "HostName=" << s.HostName << "\n";
    if (s.PortNumber != SessionData::defaultPort(s.Protocol))
      out << "PortNumber=" << s.PortNumber << "\n";
    out << "UserName=" << s.UserName << "\n";
    if (s.Protocol != fsSFTP)
      out << "FSProtocol=" << s.Protocol << "\n";
    if (!s.PublicKeyFile.isEmpty())
      out << "PublicKeyFile=" << encodeName(s.PublicKeyFile) << "\n";
    if (!s.RemoteDirectory.isEmpty())
      out << "RemoteDirectory=" << encodeName(s.RemoteDirectory) << "\n";
    if (!s.LocalDirectory.isEmpty())
      out << "LocalDirectory=" << encodeName(s.LocalDirectory) << "\n";
    if (!s.Note.isEmpty())
      out << "Note=" << encodeName(s.Note) << "\n";
    out << "\n";
  }
  return true;
}

bool SiteStore::saveSite(const SessionData & site)
{
  QList<SessionData> sites = load();
  bool replaced = false;
  for (SessionData & s : sites)
    if (s.Name == site.Name)
    {
      s = site;
      replaced = true;
    }
  if (!replaced)
    sites.append(site);
  return save(sites);
}

bool SiteStore::removeSite(const QString & name)
{
  QList<SessionData> sites = load();
  sites.erase(std::remove_if(sites.begin(), sites.end(), [&](const SessionData & s) { return s.Name == name; }),
              sites.end());
  return save(sites);
}
