// SPDX-License-Identifier: GPL-3.0-or-later
#include "dirmodel.h"

#include <QCollator>
#include <QDir>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QLocale>
#include <QMimeDatabase>
#include <algorithm>
#include <cmath>

namespace {

QString rightsString(QFile::Permissions p, bool dir, bool link)
{
  QString s = link ? "l" : (dir ? "d" : "-");
  s += (p & QFile::ReadOwner) ? 'r' : '-';
  s += (p & QFile::WriteOwner) ? 'w' : '-';
  s += (p & QFile::ExeOwner) ? 'x' : '-';
  s += (p & QFile::ReadGroup) ? 'r' : '-';
  s += (p & QFile::WriteGroup) ? 'w' : '-';
  s += (p & QFile::ExeGroup) ? 'x' : '-';
  s += (p & QFile::ReadOther) ? 'r' : '-';
  s += (p & QFile::WriteOther) ? 'w' : '-';
  s += (p & QFile::ExeOther) ? 'x' : '-';
  return s.mid(1);  // WinSCP pokazuje "rwxr-xr-x" bez typu
}

QFileIconProvider & iconProvider()
{
  static QFileIconProvider p;
  return p;
}

} // namespace

DirModel::DirModel(Style style, QObject * parent) : QAbstractTableModel(parent), FStyle(style)
{
  // ScpCommander*DirViewParamsDefault: widoczne kolumny i ich kolejność
  if (style == LocalStyle)
    FColumns = {Name, Size, Type, Changed};
  else
    FColumns = {Name, Size, Changed, Rights, Owner};
}

int DirModel::defaultWidth(Style style, Column c)
{
  switch (c)
  {
    case Name: return 150;
    case Size: return 70;
    case Type: return 120;
    case Changed: return 150;
    case Rights: return 79;
    case Owner: return 62;
    case Group: return 55;
    default: return style == LocalStyle ? 55 : 125;
  }
}

QString DirModel::formatBytes(qint64 bytes)
{
  const QLocale l;
  if (bytes < 1024)
    return l.toString(bytes) + " B";
  double order;
  QString unit;
  if (bytes < 1000LL * 1024) { order = 1024; unit = "KB"; }
  else if (bytes < 1000LL * 1024 * 1024) { order = 1024.0 * 1024; unit = "MB"; }
  else { order = 1024.0 * 1024 * 1024; unit = "GB"; }
  double v = bytes / order;
  QString s;
  if (v >= 100) s = l.toString(std::floor(v), 'f', 0);
  else if (v >= 10) s = l.toString(std::floor(v * 10) / 10, 'f', 1);
  else s = l.toString(std::floor(v * 100) / 100, 'f', 2);
  return s + " " + unit;
}

QString DirModel::formatKilobytes(qint64 bytes)
{
  qint64 v = bytes / 1024 + ((bytes % 1024) > 0 ? 1 : 0);
  return QLocale().toString(v) + " KB";
}

bool DirModel::setPath(const QString & path)
{
  QDir dir(path);
  if (!dir.exists() || !dir.isReadable())
    return false;

  beginResetModel();
  FPath = QDir::cleanPath(dir.absolutePath());
  FEntries.clear();
  FHiddenCount = 0;

  static QMimeDatabase mime;
  if (!dir.isRoot())
  {
    DirEntry up;
    up.Name = "..";
    up.IsDir = up.IsParent = true;
    up.Icon = QIcon::fromTheme("go-up", iconProvider().icon(QFileIconProvider::Folder));
    up.Type = tr("Parent directory");
    QFileInfo pi(dir.absolutePath() + "/..");
    up.Modified = pi.lastModified();
    up.Rights = rightsString(pi.permissions(), true, false);
    up.Owner = pi.owner();
    up.Group = pi.group();
    FEntries.append(up);
  }

  const auto list = dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
  for (const QFileInfo & fi : list)
  {
    const bool hidden = fi.fileName().startsWith('.');
    if (hidden && !FShowHidden)
    {
      ++FHiddenCount;
      continue;
    }
    DirEntry e;
    e.Name = fi.fileName();
    e.IsDir = fi.isDir();
    e.IsHidden = hidden;
    e.Size = e.IsDir ? 0 : fi.size();
    e.Modified = fi.lastModified();
    e.Rights = rightsString(fi.permissions(), e.IsDir, fi.isSymLink());
    e.Owner = fi.owner();
    e.Group = fi.group();
    if (fi.isSymLink())
      e.LinkTarget = fi.symLinkTarget();
    e.Type = mime.mimeTypeForFile(fi, QMimeDatabase::MatchExtension).comment();
    e.Icon = iconProvider().icon(fi);
    FEntries.append(e);
  }
  endResetModel();
  sort(FSortColumn, FSortOrder);
  return true;
}

QVariant DirModel::data(const QModelIndex & index, int role) const
{
  if (!index.isValid())
    return {};
  const DirEntry & e = FEntries[index.row()];
  const Column col = FColumns[index.column()];

  if (role == Qt::DecorationRole && col == Name)
    return e.Icon;
  if (role == Qt::TextAlignmentRole)
    return col == Size ? QVariant(Qt::AlignRight | Qt::AlignVCenter) : QVariant(Qt::AlignLeft | Qt::AlignVCenter);
  if (role == Qt::ForegroundRole && e.IsHidden)
    return QColor(0x6d, 0x6d, 0x6d);  // ukryte pliki wyszarzone jak w WinSCP
  if (role != Qt::DisplayRole && role != Qt::ToolTipRole)
    return {};

  switch (col)
  {
    case Name: return e.Name;
    case Size: return e.IsDir ? QString() : formatKilobytes(e.Size);
    case Type: return e.Type;
    case Changed:
      return QLocale().toString(e.Modified.date(), QLocale::ShortFormat) + " " +
             e.Modified.time().toString("HH:mm:ss");
    case Rights: return e.Rights;
    case Owner: return e.Owner;
    case Group: return e.Group;
    case LinkTarget: return e.LinkTarget;
    case Ext: return e.IsDir ? QString() : QFileInfo(e.Name).suffix();
    case Attr: return QString();
  }
  return {};
}

QVariant DirModel::headerData(int section, Qt::Orientation o, int role) const
{
  if (o != Qt::Horizontal)
    return {};
  const Column c = FColumns.value(section);
  if (role == Qt::TextAlignmentRole)
    return c == Size ? QVariant(Qt::AlignRight | Qt::AlignVCenter) : QVariant(Qt::AlignLeft | Qt::AlignVCenter);
  if (role != Qt::DisplayRole)
    return {};
  switch (c)
  {
    case Name: return tr("Name");
    case Size: return tr("Size");
    case Type: return tr("Type");
    case Changed: return tr("Changed");
    case Attr: return tr("Attr");
    case Ext: return tr("Ext");
    case Rights: return tr("Rights");
    case Owner: return tr("Owner");
    case Group: return tr("Group");
    case LinkTarget: return tr("Link target");
  }
  return {};
}

void DirModel::sort(int column, Qt::SortOrder order)
{
  FSortColumn = column;
  FSortOrder = order;
  const Column c = FColumns.value(column);
  QCollator coll;
  coll.setNumericMode(true);
  coll.setCaseSensitivity(Qt::CaseInsensitive);

  emit layoutAboutToBeChanged();
  std::stable_sort(FEntries.begin(), FEntries.end(), [&](const DirEntry & a, const DirEntry & b) {
    // ".." zawsze na górze, katalogi przed plikami (jak TCustomDirView)
    if (a.IsParent != b.IsParent) return a.IsParent;
    if (a.IsDir != b.IsDir) return a.IsDir;
    int r = 0;
    switch (c)
    {
      case Size: r = (a.Size < b.Size) ? -1 : (a.Size > b.Size); break;
      case Changed: r = (a.Modified < b.Modified) ? -1 : (a.Modified > b.Modified); break;
      case Type: r = coll.compare(a.Type, b.Type); break;
      case Rights: r = a.Rights.compare(b.Rights); break;
      case Owner: r = coll.compare(a.Owner, b.Owner); break;
      case Group: r = coll.compare(a.Group, b.Group); break;
      default: break;
    }
    if (r == 0)
      r = coll.compare(a.Name, b.Name);
    return order == Qt::AscendingOrder ? r < 0 : r > 0;
  });
  emit layoutChanged();
}
