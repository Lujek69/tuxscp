// SPDX-License-Identifier: GPL-3.0-or-later
#include "filesystem.h"

#include <QDir>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QMimeDatabase>

QString FileSystem::parentOf(const QString & path)
{
  if (path == "/" || path.isEmpty())
    return "/";
  QString p = path;
  while (p.size() > 1 && p.endsWith('/'))
    p.chop(1);
  const int i = p.lastIndexOf('/');
  return i <= 0 ? QStringLiteral("/") : p.left(i);
}

QString FileSystem::join(const QString & dir, const QString & name)
{
  if (name == "..")
    return parentOf(dir);
  return dir.endsWith('/') ? dir + name : dir + '/' + name;
}

QString LocalFileSystem::homeDirectory() const
{
  return QDir::homePath();
}

void LocalFileSystem::list(const QString & path)
{
  QDir dir(path);
  if (!dir.exists() || !dir.isReadable())
  {
    emit failed(path, tr("Cannot open directory \"%1\".").arg(path));
    return;
  }
  static QFileIconProvider icons;
  static QMimeDatabase mime;
  QVector<DirEntry> out;
  const auto list = dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
  out.reserve(list.size());
  for (const QFileInfo & fi : list)
  {
    DirEntry e;
    e.Name = fi.fileName();
    e.IsDir = fi.isDir();
    e.IsHidden = e.Name.startsWith('.');
    e.IsLink = fi.isSymLink();
    e.Size = e.IsDir ? 0 : fi.size();
    e.Modified = fi.lastModified();
    e.Rights = DirModel::rightsFromQt(fi.permissions());
    e.Owner = fi.owner();
    e.Group = fi.group();
    if (fi.isSymLink())
      e.LinkTarget = fi.symLinkTarget();
    e.Type = mime.mimeTypeForFile(fi, QMimeDatabase::MatchExtension).comment();
    e.Icon = icons.icon(fi);
    out.append(e);
  }
  emit listed(QDir::cleanPath(dir.absolutePath()), out);
}
