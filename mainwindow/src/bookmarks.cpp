// SPDX-License-Identifier: GPL-3.0-or-later
#include "bookmarks.h"
#include "config.h"

#include <QUrl>

namespace {

const QString Base = QStringLiteral("Configuration\\Bookmarks\\");
const char * const Kinds[] = {"Local", "Remote", "ShortCuts"};

// Nazwa wartości w INI (MungeIniName): "=" i znaki spoza ASCII jako %XX
QString mungeValueName(const QString & s)
{
  QString out;
  for (const QChar c : s)
  {
    if (c.unicode() < 0x80 && c != '=' && c != '%')
      out += c;
    else
      for (const char b : QString(c).toUtf8())
        out += QString("%%1").arg(uchar(b), 2, 16, QChar('0')).toUpper();
  }
  return out;
}

QString unmungeValueName(const QString & s)
{
  return s.contains('%') ? QUrl::fromPercentEncoding(s.toUtf8()) : s;
}

} // namespace

QString Bookmarks::sessionKey(const SessionData & d)
{
  QString key = d.UserName + '@' + d.HostName;
  const int def = d.Protocol == fsFTP && d.Ftps == 1 ? 990
                  : (d.Protocol == fsWebDAV || d.Protocol == fsS3) && d.Ftps ? 443 : SessionData::defaultPort(d.Protocol);
  if (d.PortNumber != def)
    key += ':' + QString::number(d.PortNumber);
  return key;
}

QList<Bookmark> Bookmarks::load(const QString & key)
{
  IniFile ini;
  ini.load(Configuration::iniPath());
  QList<Bookmark> out;
  auto find = [&](const QString & node, const QString & name) -> Bookmark * {
    for (Bookmark & b : out)
      if (b.Node == node && b.Name == name) return &b;
    return nullptr;
  };
  const QString sessionPart = SiteStore::encodeName(key);
  for (int kind = 0; kind < 3; ++kind)
  {
    const QString root = Base + Kinds[kind] + '\\' + sessionPart;
    for (const QString & section : ini.sections())
    {
      QString node;
      if (section == root)
        node.clear();
      else if (section.startsWith(root + '\\'))
        node = SiteStore::decodeName(section.mid(root.size() + 1));
      else
        continue;
      for (const auto & [rawName, value] : ini.keys(section))
      {
        QString name = unmungeValueName(rawName);
        bool numeric = false;
        name.toInt(&numeric);
        if (numeric && kind < 2)
          name = value;   // stary format: kolejne numery
        if (name.isEmpty())
          continue;
        Bookmark * b = find(node, name);
        if (!b)
        {
          out.append(Bookmark{name, node, QString(), QString(), 0});
          b = &out.last();
        }
        if (kind == 0) b->Local = value;
        else if (kind == 1) b->Remote = value;
        else b->ShortCut = value.toInt();
      }
    }
  }
  return out;
}

void Bookmarks::save(const QString & key, const QList<Bookmark> & list)
{
  IniFile ini;
  ini.load(Configuration::iniPath());
  const QString sessionPart = SiteStore::encodeName(key);
  for (int kind = 0; kind < 3; ++kind)
  {
    const QString root = Base + Kinds[kind] + '\\' + sessionPart;
    ini.removeSection(root);
    ini.removeSectionsWithPrefix(root + '\\');
    for (const Bookmark & b : list)
    {
      const QString section = b.Node.isEmpty() ? root : root + '\\' + SiteStore::encodeName(b.Node);
      // Jak TBookmarks::SaveLevel: puste strony nie są zapisywane
      if (kind == 0 && !b.Local.isEmpty()) ini.setValue(section, mungeValueName(b.Name), b.Local);
      else if (kind == 1 && !b.Remote.isEmpty()) ini.setValue(section, mungeValueName(b.Name), b.Remote);
      else if (b.ShortCut) ini.setValue(section, mungeValueName(b.Name), QString::number(b.ShortCut));
    }
  }
  ini.save(Configuration::iniPath());
}
