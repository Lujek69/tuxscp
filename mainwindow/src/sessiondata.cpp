// SPDX-License-Identifier: GPL-3.0-or-later
#include "sessiondata.h"
#include "passwords.h"

#include <QCoreApplication>
#include "config.h"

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
  else if (scheme == "ftps") { out.Protocol = fsFTP; out.Ftps = 1; }    // niejawne TLS, port 990
  else if (scheme == "ftpes") { out.Protocol = fsFTP; out.Ftps = 3; }   // jawne TLS (jak w WinSCP)
  else if (scheme == "dav" || scheme == "http") out.Protocol = fsWebDAV;
  else if (scheme == "davs" || scheme == "https") { out.Protocol = fsWebDAV; out.Ftps = 1; }   // HTTPS, port 443
  else if (scheme == "s3") { out.Protocol = fsS3; out.Ftps = 1; }                             // S3 domyślnie przez HTTPS
  else if (scheme == "s3plain") out.Protocol = fsS3;                                           // S3 przez HTTP (jak WinSCP)
  else return false;
  if (u.host().isEmpty())
    return false;
  out.HostName = u.host();
  out.PortNumber = u.port(out.Ftps == 1 ? (out.Protocol == fsFTP ? 990 : 443) : out.Protocol == fsS3 ? 80 : defaultPort(out.Protocol));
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

QString SessionData::option(const QString & key, const QString & def) const
{
  const auto it = Options.constFind(key);
  return it == Options.cend() ? def : SiteStore::decodeName(it.value());
}

int SessionData::optionInt(const QString & key, int def) const
{
  bool ok = false;
  const int v = Options.value(key).toInt(&ok);
  return ok ? v : def;
}

void SessionData::setOption(const QString & key, const QString & value, const QString & def)
{
  if (value == def)
    Options.remove(key);
  else
    Options.insert(key, SiteStore::encodeName(value));
}

namespace {
struct StoredPassword
{
  QString SessionData::* Field;
  const char * Key;        // zaszyfrowane
  const char * PlainKey;   // jawne (PasswordPlain – WinSCP z /nostrongencryption itp.)
  bool AlwaysSaved;
};
const StoredPassword StoredPasswords[] = {
  {&SessionData::Password, "Password", "PasswordPlain", false},
  {&SessionData::ProxyPassword, "ProxyPasswordEnc", "ProxyPassword", true},
  {&SessionData::TunnelPassword, "TunnelPassword", "TunnelPasswordPlain", false},
};
// Klucz zaciemnienia jak w TSessionData (GetSessionPasswordEncryptionKey itd.)
QString passwordKey(const SessionData & d, const char * key)
{
  const QString k = QString::fromLatin1(key);
  if (k == "ProxyPasswordEnc") return d.option("ProxyUsername") + d.option("ProxyHost");
  if (k == "TunnelPassword") return d.option("TunnelUserName") + d.option("TunnelHostName");
  return d.UserName + d.HostName;
}
} // namespace

bool SessionData::needsMasterPassword() const
{
  for (const auto & p : StoredPasswords)
    if (Passwords::isStrong(Options.value(p.Key).toLatin1()))
      return true;
  return false;
}

bool SessionData::loadPasswords(const QString & master, QString & error)
{
  bool ok = true;
  for (const auto & p : StoredPasswords)
  {
    QString & field = this->*p.Field;
    if (!field.isEmpty())
      continue;
    if (Options.contains(p.PlainKey))
    {
      field = option(p.PlainKey);
      continue;
    }
    const QByteArray stored = Options.value(p.Key).toLatin1();
    if (stored.isEmpty())
      continue;
    if (Passwords::isStrong(stored))
    {
      if (master.isEmpty() || !Passwords::strongDecrypt(stored, master, field))
      {
        error = QCoreApplication::translate("RemoteWorker", "The password cannot be decrypted.");
        ok = false;
      }
    }
    else
      field = Passwords::decrypt(stored, passwordKey(*this, p.Key));
  }
  return ok;
}

void SessionData::storePasswords(bool save, const QString & master)
{
  for (const auto & p : StoredPasswords)
  {
    const QString & field = this->*p.Field;
    if (!save && !p.AlwaysSaved)
    {
      Options.remove(p.Key);
      Options.remove(p.PlainKey);
    }
    else if (!field.isEmpty())
    {
      Options.remove(p.PlainKey);
      Options.insert(p.Key, QString::fromLatin1(master.isEmpty() ? Passwords::encrypt(field, passwordKey(*this, p.Key))
                                                                 : Passwords::strongEncrypt(field, master)));
    }
  }
}

QString SiteStore::path()
{
  return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/LinuxSCP/WinSCP.ini";
}

QList<SessionData> SiteStore::loadFrom(const QString & iniPath)
{
  QList<SessionData> out;
  IniFile ini;
  ini.load(iniPath);
  for (const QString & section : ini.sections())
  {
    if (!section.startsWith("Sessions\\"))
      continue;
    SessionData d;
    d.Name = decodeName(section.mid(9));
    for (const auto & [key, value] : ini.keys(section))
    {
      if (key == "HostName") d.HostName = value;
      else if (key == "PortNumber") d.PortNumber = value.toInt();
      else if (key == "UserName") d.UserName = value;
      else if (key == "FSProtocol") d.Protocol = value.toInt();
      else if (key == "Ftps") d.Ftps = value.toInt();
      else if (key == "PublicKeyFile") d.PublicKeyFile = decodeName(value);
      else if (key == "RemoteDirectory") d.RemoteDirectory = decodeName(value);
      else if (key == "LocalDirectory") d.LocalDirectory = decodeName(value);
      else if (key == "Note") d.Note = decodeName(value);
      else d.Options.insert(key, value);
    }
    if (!ini.keys(section).isEmpty() && d.PortNumber == 22 && ini.value(section, "PortNumber").isEmpty())
      d.PortNumber = SessionData::defaultPort(d.Protocol);   // WinSCP nie zapisuje wartości domyślnych
    out.append(d);
  }
  return out;
}

// Zapisuje tylko sekcje [Sessions\…]; pozostałe (konfiguracja) zostają nietknięte
bool SiteStore::save(const QList<SessionData> & sites)
{
  IniFile ini;
  ini.load(path());
  ini.removeSectionsWithPrefix("Sessions\\");
  for (const SessionData & s : sites)
  {
    const QString sec = "Sessions\\" + encodeName(s.Name);
    ini.setValue(sec, "HostName", s.HostName);
    if (s.PortNumber != SessionData::defaultPort(s.Protocol))
      ini.setValue(sec, "PortNumber", QString::number(s.PortNumber));
    ini.setValue(sec, "UserName", s.UserName);
    if (s.Protocol != fsSFTP)
      ini.setValue(sec, "FSProtocol", QString::number(s.Protocol));
    if (s.Ftps)
      ini.setValue(sec, "Ftps", QString::number(s.Ftps));
    if (!s.PublicKeyFile.isEmpty())
      ini.setValue(sec, "PublicKeyFile", encodeName(s.PublicKeyFile));
    if (!s.RemoteDirectory.isEmpty())
      ini.setValue(sec, "RemoteDirectory", encodeName(s.RemoteDirectory));
    if (!s.LocalDirectory.isEmpty())
      ini.setValue(sec, "LocalDirectory", encodeName(s.LocalDirectory));
    if (!s.Note.isEmpty())
      ini.setValue(sec, "Note", encodeName(s.Note));
    for (auto it = s.Options.cbegin(); it != s.Options.cend(); ++it)
      ini.setValue(sec, it.key(), it.value());
  }
  return ini.save(path());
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
