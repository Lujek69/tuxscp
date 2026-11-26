// SPDX-License-Identifier: GPL-3.0-or-later
#include "sync.h"
#include "filesystem.h"
#include "filemasks.h"

#include <QCoreApplication>
#include <algorithm>
#include <QDir>
#include <QFileInfo>
#include <QHash>

QString SyncItem::localPath() const
{
  return QDir(LocalDir).filePath(Name);
}

QString SyncItem::remotePath() const
{
  return FileSystem::join(RemoteDir, Name);
}

qint64 SyncItem::transferSize() const
{
  if (isUpload()) return LocalSize;
  if (isDownload()) return RemoteSize;
  return 0;
}

QString SyncItem::actionText(Action a)
{
  switch (a)
  {
    case UploadNew: return QCoreApplication::translate("Sync", "Upload new local file");
    case DownloadNew: return QCoreApplication::translate("Sync", "Download new remote file");
    case UploadUpdate: return QCoreApplication::translate("Sync", "Upload updated local file");
    case DownloadUpdate: return QCoreApplication::translate("Sync", "Download updated remote file");
    case DeleteRemote: return QCoreApplication::translate("Sync", "Delete obsolete remote file");
    case DeleteLocal: return QCoreApplication::translate("Sync", "Delete obsolete local file");
    default: return {};
  }
}

// TSynchronizeChecklist::Reverse – odwrócenie kierunku pozycji
SyncItem::Action SyncItem::reversed(Action a, bool hasLocal, bool hasRemote)
{
  switch (a)
  {
    case UploadNew: return DeleteLocal;
    case DownloadNew: return DeleteRemote;
    case UploadUpdate: return DownloadUpdate;
    case DownloadUpdate: return UploadUpdate;
    case DeleteRemote: return hasRemote ? DownloadNew : DeleteRemote;
    case DeleteLocal: return hasLocal ? UploadNew : DeleteLocal;
    default: return a;
  }
}

bool listLocalDirectory(const QString & dir, QVector<SyncFileInfo> & out, QString & error)
{
  QDir d(dir);
  if (!d.exists() || !d.isReadable())
  {
    error = QCoreApplication::translate("Sync", "Error listing directory '%1'.").arg(dir);
    return false;
  }
  for (const QFileInfo & fi : d.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System))
  {
    if (fi.isSymLink() && !fi.exists())
      continue;   // zerwane dowiązanie
    SyncFileInfo f;
    f.Name = fi.fileName();
    f.IsDir = fi.isDir();
    f.Size = f.IsDir ? 0 : fi.size();
    f.MTime = fi.lastModified().toSecsSinceEpoch();
    out.append(f);
  }
  return true;
}

namespace {

struct Collector
{
  const SyncParams & P;
  const SyncLister & ListLocal;
  const SyncLister & ListRemote;
  const std::function<bool()> & Canceled;
  QVector<SyncItem> & Out;
  QString & Error;
  const SyncChecksum & SameChecksum;

  // (!IsDirectory || !spNoRecurse || spSubDirs) z warunków Checked w Terminal.cpp
  bool dirAllowed(const SyncItem & item) const { return !item.IsDir || !P.NoRecurse || P.SubDirs; }

  // SynchronizedFileNewOrModified: plik zdalny nowy albo zmieniony
  void rightNewOrModified(SyncItem item, bool isNew)
  {
    if (P.Mode == SyncParams::Both || P.Mode == SyncParams::Local)
    {
      if (!P.Timestamp || !isNew)
      {
        item.Act = isNew ? SyncItem::DownloadNew : SyncItem::DownloadUpdate;
        item.Checked = (!isNew || !P.ExistingOnly) && dirAllowed(item);
      }
    }
    else if (P.Mode == SyncParams::Remote && isNew && !P.Timestamp)
    {
      item.Act = SyncItem::DeleteRemote;
      item.Checked = P.Delete && dirAllowed(item);
    }
    if (item.Act != SyncItem::None)
      Out.append(item);
  }

  // Część dla plików lokalnych (pętla po LeftFileList w SynchronizeCollect)
  void leftNewOrModified(SyncItem item, bool modified, bool isNew)
  {
    const bool mod = modified && (P.Mode == SyncParams::Both || P.Mode == SyncParams::Remote);
    const bool add = isNew && (P.Mode == SyncParams::Local ||
                               ((P.Mode == SyncParams::Both || P.Mode == SyncParams::Remote) && !P.Timestamp));
    if (!mod && !add)
      return;
    if (P.Mode == SyncParams::Both || P.Mode == SyncParams::Remote)
    {
      item.Act = mod ? SyncItem::UploadUpdate : SyncItem::UploadNew;
      item.Checked = (mod || !P.ExistingOnly) && dirAllowed(item);
    }
    else if (P.Mode == SyncParams::Local && !P.Timestamp)
    {
      item.Act = SyncItem::DeleteLocal;
      item.Checked = P.Delete && dirAllowed(item);
    }
    if (item.Act != SyncItem::None)
      Out.append(item);
  }

  // SynchronizedFileCheckModified
  void checkModified(const SyncItem & base)
  {
    bool modified = false, leftModified = false;
    int timeCompare = 0;
    if (P.ByTime && (!P.Timestamp || !P.BySize || base.LocalSize == base.RemoteSize))
    {
      // ReduceDateTimePrecision: obie strony do mniejszej dokładności (np. minuty z LIST na FTP)
      auto reduce = [&](qint64 t) {
        switch (base.RemotePrecision)
        {
          case 1: return t - (t % 60);
          case 2: return t - (t % 86400);
          default: return t;
        }
      };
      const qint64 l = reduce(base.LocalTime), r = reduce(base.RemoteTime);
      timeCompare = (l < r) ? -1 : (l > r);
    }
    if (timeCompare < 0)
    {
      if ((!P.Timestamp && !P.Mirror) || P.Mode == SyncParams::Both || P.Mode == SyncParams::Local)
        modified = true;
      else
        leftModified = true;
    }
    else if (timeCompare > 0)
    {
      if ((!P.Timestamp && !P.Mirror) || P.Mode == SyncParams::Both || P.Mode == SyncParams::Remote)
        leftModified = true;
      else
        modified = true;
    }
    else if (P.BySize && base.LocalSize != base.RemoteSize && !P.Timestamp)
    {
      modified = true;
      leftModified = true;
    }
    else if (P.ByChecksum && !P.Timestamp && SameChecksum)
    {
      // SameFileChecksum; gdy sumy nie da się policzyć – pliki traktowane jako różne
      bool same = false;
      if (!SameChecksum(base.localPath(), base.remotePath(), same) || !same)
      {
        modified = true;
        leftModified = true;
      }
    }
    if (leftModified)
      leftNewOrModified(base, true, false);
    if (modified)
      rightNewOrModified(base, false);
  }

  bool collect(const QString & localDir, const QString & remoteDir, bool topLevel)
  {
    if (Canceled())
      return false;
    QVector<SyncFileInfo> left, right;
    if (!ListLocal(localDir, left, Error) || !ListRemote(remoteDir, right, Error))
      return false;
    if (!P.IncludeFileMask.trimmed().isEmpty())
    {
      const FileMasks masks(P.IncludeFileMask);
      auto filter = [&masks](QVector<SyncFileInfo> & v, const QString & dir) {
        const QString path = dir.endsWith('/') ? dir : dir + '/';
        v.erase(std::remove_if(v.begin(), v.end(), [&](const SyncFileInfo & f) {
          return !masks.matches(f.Name, f.IsDir, path, f.Size, f.MTime);
        }), v.end());
      };
      filter(left, localDir);
      filter(right, remoteDir);
    }
    auto key = [this](const QString & n) { return P.CaseSensitive ? n : n.toLower(); };
    auto selected = [&](const QString & n) {
      return !topLevel || P.Selected.isEmpty() || P.Selected.contains(n, P.CaseSensitive ? Qt::CaseSensitive
                                                                                          : Qt::CaseInsensitive);
    };
    QHash<QString, int> rightIndex;
    for (int i = 0; i < right.size(); ++i)
      rightIndex.insert(key(right[i].Name), i);
    QVector<bool> rightMatched(right.size(), false);

    for (const SyncFileInfo & l : std::as_const(left))
    {
      if (!selected(l.Name))
        continue;
      SyncItem item;
      item.Name = l.Name;
      item.IsDir = l.IsDir;
      item.LocalDir = localDir;
      item.RemoteDir = remoteDir;
      item.HasLocal = true;
      item.LocalSize = l.Size;
      item.LocalTime = l.MTime;
      const int ri = rightIndex.value(key(l.Name), -1);
      if (ri >= 0)
      {
        rightMatched[ri] = true;
        const SyncFileInfo & r = right[ri];
        if (r.IsDir != l.IsDir)
          continue;   // katalog po jednej stronie, plik po drugiej – pomijamy (jak DoFilesMatch)
        if (l.IsDir)
        {
          if (P.NoRecurse)
            continue;
          if (!collect(QDir(localDir).filePath(l.Name), FileSystem::join(remoteDir, r.Name), false))
            return false;
          continue;
        }
        item.HasRemote = true;
        item.RemoteSize = r.Size;
        item.RemoteTime = r.MTime;
        item.RemotePrecision = r.Precision;
        checkModified(item);
      }
      else
        leftNewOrModified(item, false, true);
    }
    for (int i = 0; i < right.size(); ++i)
    {
      if (rightMatched[i] || !selected(right[i].Name))
        continue;
      SyncItem item;
      item.Name = right[i].Name;
      item.IsDir = right[i].IsDir;
      item.LocalDir = localDir;
      item.RemoteDir = remoteDir;
      item.HasRemote = true;
      item.RemoteSize = right[i].Size;
      item.RemoteTime = right[i].MTime;
      item.RemotePrecision = right[i].Precision;
      rightNewOrModified(item, true);
    }
    return true;
  }
};

} // namespace

bool collectSynchronization(const SyncParams & params, const QString & localDir, const QString & remoteDir,
                            const SyncLister & listLocal, const SyncLister & listRemote,
                            const std::function<bool()> & canceled, QVector<SyncItem> & out, QString & error,
                            const SyncChecksum & sameChecksum)
{
  out.clear();
  Collector c{params, listLocal, listRemote, canceled, out, error, sameChecksum};
  return c.collect(localDir, remoteDir, true);
}
