// SPDX-License-Identifier: GPL-3.0-or-later
#include "xdgapps.h"

#include <QDir>
#include <QFile>
#include <QLocale>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTextStream>

namespace {

QStringList applicationDirs()
{
  QStringList dirs;
  dirs << QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/applications";
  for (const QString & d : qEnvironmentVariable("XDG_DATA_DIRS", "/usr/local/share:/usr/share").split(':', Qt::SkipEmptyParts))
    dirs << d + "/applications";
  dirs << "/var/lib/flatpak/exports/share/applications"
       << QDir::homePath() + "/.local/share/flatpak/exports/share/applications";
  dirs.removeDuplicates();
  return dirs;
}

QString findDesktopFile(const QString & id)
{
  for (const QString & d : applicationDirs())
  {
    const QString p = d + "/" + id;
    if (QFile::exists(p))
      return p;
  }
  return {};
}

bool readDesktopFile(const QString & id, DesktopApp & app)
{
  const QString path = findDesktopFile(id);
  QFile f(path);
  if (path.isEmpty() || !f.open(QIODevice::ReadOnly | QIODevice::Text))
    return false;
  QTextStream in(&f);
  const QString lang = QLocale().name();          // np. pl_PL
  const QString shortLang = lang.section('_', 0, 0);
  bool inEntry = false;
  QString name, localName, exec, icon;
  bool hidden = false;
  while (!in.atEnd())
  {
    const QString line = in.readLine().trimmed();
    if (line.startsWith('['))
    {
      inEntry = (line == "[Desktop Entry]");
      continue;
    }
    if (!inEntry)
      continue;
    const QString key = line.section('=', 0, 0).trimmed();
    const QString value = line.section('=', 1).trimmed();
    if (key == "Name") name = value;
    else if (key == QString("Name[%1]").arg(lang) || (localName.isEmpty() && key == QString("Name[%1]").arg(shortLang)))
      localName = value;
    else if (key == "Exec") exec = value;
    else if (key == "Icon") icon = value;
    else if (key == "Categories") app.Categories = value.split(';', Qt::SkipEmptyParts);
    else if ((key == "NoDisplay" || key == "Hidden") && value == "true") hidden = true;
  }
  if (hidden || exec.isEmpty() || name.isEmpty())
    return false;
  app.Id = id;
  app.Name = localName.isEmpty() ? name : localName;
  app.Exec = exec;
  app.Icon = icon.startsWith('/') ? QIcon(icon) : QIcon::fromTheme(icon);
  return true;
}

} // namespace

QList<DesktopApp> XdgApps::forMimeType(const QString & mime)
{
  QList<DesktopApp> out;
  QSet<QString> seen;
  for (const QString & d : applicationDirs())
  {
    QFile cache(d + "/mimeinfo.cache");
    if (!cache.open(QIODevice::ReadOnly | QIODevice::Text))
      continue;
    QTextStream in(&cache);
    while (!in.atEnd())
    {
      const QString line = in.readLine();
      if (!line.startsWith(mime + "="))
        continue;
      for (const QString & id : line.section('=', 1).split(';', Qt::SkipEmptyParts))
      {
        if (seen.contains(id))
          continue;
        seen.insert(id);
        DesktopApp app;
        if (readDesktopFile(id, app))
          out << app;
      }
    }
  }
  return out;
}

// Edytory tekstu: programy dla text/plain z kategorią TextEditor/IDE (bez np. edytorów biurowych,
// które też rejestrują się dla zwykłego tekstu); gdy takich brak – wszystkie dla text/plain
QList<DesktopApp> XdgApps::textEditors()
{
  QList<DesktopApp> all = forMimeType("text/plain");
  QSet<QString> ids;
  for (const DesktopApp & a : all)
    ids.insert(a.Id);
  for (const DesktopApp & a : forMimeType("text/x-csrc"))
    if (!ids.contains(a.Id))
      all << a;
  QList<DesktopApp> editors;
  for (const DesktopApp & a : all)
    if (a.Categories.contains("TextEditor") || a.Categories.contains("IDE"))
      editors << a;
  return editors.isEmpty() ? all : editors;
}

// Exec z kodami pól (%f %F %u %U %i %c %k) – jak specyfikacja Desktop Entry
bool XdgApps::launch(const DesktopApp & app, const QString & file)
{
  QStringList args = QProcess::splitCommand(app.Exec);
  if (args.isEmpty())
    return false;
  QStringList out;
  bool placed = false;
  for (const QString & a : std::as_const(args))
  {
    if (a == "%f" || a == "%F" || a == "%u" || a == "%U")
    {
      out << file;
      placed = true;
    }
    else if (a == "%i" || a == "%c" || a == "%k")
      continue;
    else
    {
      QString x = a;
      x.remove(QRegularExpression("%[dDnNvm]"));
      if (!x.isEmpty())
        out << x;
    }
  }
  if (!placed)
    out << file;
  const QString program = out.takeFirst();
  return QProcess::startDetached(program, out);
}
