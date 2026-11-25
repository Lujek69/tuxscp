// SPDX-License-Identifier: GPL-3.0-or-later
#include "dirmodel.h"
#include "filemasks.h"
#include "config.h"
#include "winlook.h"

#include <QCollator>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QLocale>
#include <QMimeDatabase>
#include <algorithm>
#include <cmath>

DirModel::DirModel(Style style, QObject * parent) : QAbstractTableModel(parent), FStyle(style)
{
  // Wszystkie kolumny w kolejności TDirViewCol / TUnixDirViewCol; widoczność i kolejność
  // ustawia panel (DirViewParams)
  if (style == LocalStyle)
    FColumns = {Name, Size, Type, Changed, Attr, Ext};
  else
    FColumns = {Name, Size, Changed, Rights, Owner, Group, Ext, LinkTarget, Type};
}

void DirModel::setStyle(Style style)
{
  if (style == FStyle)
    return;
  beginResetModel();
  FStyle = style;
  if (style == LocalStyle)
    FColumns = {Name, Size, Type, Changed, Attr, Ext};
  else
    FColumns = {Name, Size, Changed, Rights, Owner, Group, Ext, LinkTarget, Type};
  endResetModel();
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
    case Ext: return style == LocalStyle ? 55 : 20;
    case LinkTarget: return 150;
    case Attr: return 55;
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

QString DirModel::rightsFromQt(QFile::Permissions p)
{
  QString s;
  s += (p & QFile::ReadOwner) ? 'r' : '-';
  s += (p & QFile::WriteOwner) ? 'w' : '-';
  s += (p & QFile::ExeOwner) ? 'x' : '-';
  s += (p & QFile::ReadGroup) ? 'r' : '-';
  s += (p & QFile::WriteGroup) ? 'w' : '-';
  s += (p & QFile::ExeGroup) ? 'x' : '-';
  s += (p & QFile::ReadOther) ? 'r' : '-';
  s += (p & QFile::WriteOther) ? 'w' : '-';
  s += (p & QFile::ExeOther) ? 'x' : '-';
  return s;
}

// Jak TRights::GetText w WinSCP: rwxr-xr-x z setuid/setgid/sticky (s/S, t/T)
QString DirModel::rightsFromMode(quint32 m)
{
  QString s(9, '-');
  const char rwx[] = "rwxrwxrwx";
  for (int i = 0; i < 9; ++i)
    if (m & (0400u >> i))
      s[i] = rwx[i];
  if (m & 04000) s[2] = (m & 0100) ? 's' : 'S';
  if (m & 02000) s[5] = (m & 010) ? 's' : 'S';
  if (m & 01000) s[8] = (m & 01) ? 't' : 'T';
  return s;
}

QIcon DirModel::iconForName(const QString & name, bool dir, bool link)
{
  static QMimeDatabase mime;
  static QFileIconProvider provider;
  if (dir)
    return QIcon::fromTheme(link ? "folder-remote" : "folder", provider.icon(QFileIconProvider::Folder));
  const QMimeType t = mime.mimeTypeForFile(name, QMimeDatabase::MatchExtension);
  QIcon i = QIcon::fromTheme(t.iconName());
  if (i.isNull())
    i = QIcon::fromTheme(t.genericIconName(), provider.icon(QFileIconProvider::File));
  return i;
}

QString DirModel::typeForName(const QString & name, bool dir)
{
  static QMimeDatabase mime;
  if (dir)
    return mime.mimeTypeForName("inode/directory").comment();
  return mime.mimeTypeForFile(name, QMimeDatabase::MatchExtension).comment();
}

void DirModel::setThumbnailMode(bool on)
{
  if (on == FThumbnailMode)
    return;
  FThumbnailMode = on;
  if (!FEntries.isEmpty())
    emit dataChanged(index(0, 0), index(int(FEntries.size()) - 1, 0), {Qt::DecorationRole});
}

void DirModel::setThumbnail(const QString & name, const QImage & image)
{
  if (image.isNull())
    return;
  FThumbnails.insert(name, QPixmap::fromImage(image));
  const int row = rowOf(name);
  if (row >= 0)
    emit dataChanged(index(row, 0), index(row, 0), {Qt::DecorationRole});
}

void DirModel::setListing(const QString & path, const QVector<DirEntry> & entries)
{
  if (path != FPath)
    FThumbnails.clear();
  FPath = path;
  FAll = entries;
  rebuild();
}

void DirModel::setEntrySize(const QString & name, qint64 size)
{
  for (DirEntry & e : FAll)
    if (e.Name == name)
    {
      e.Size = size;
      e.SizeCalculated = true;
    }
  const int r = rowOf(name);
  if (r >= 0)
  {
    FEntries[r].Size = size;
    FEntries[r].SizeCalculated = true;
    emit dataChanged(index(r, 0), index(r, columnCount() - 1));
  }
}

void DirModel::clear()
{
  FPath.clear();
  FAll.clear();
  rebuild();
}

void DirModel::setShowHidden(bool show)
{
  FShowHidden = show;
  rebuild();
}

void DirModel::setMask(const QString & mask)
{
  if (FMask == mask)
    return;
  FMask = mask;
  rebuild();
}

void DirModel::rebuild()
{
  beginResetModel();
  FEntries.clear();
  FHiddenCount = 0;
  FFilteredCount = 0;
  const FileMasks filter(FMask);
  if (!FPath.isEmpty() && FPath != "/")
  {
    // AddParentDir = True
    DirEntry up;
    up.Name = "..";
    up.IsDir = up.IsParent = true;
    up.Icon = QIcon::fromTheme("go-up");
    up.Type = tr("Parent directory");
    FEntries.append(up);
  }
  for (const DirEntry & e : std::as_const(FAll))
  {
    if (e.IsHidden && !FShowHidden)
    {
      ++FHiddenCount;
      continue;
    }
    bool implicit = false;
    if (!FMask.isEmpty() &&
        !filter.matchesName(e.Name, e.IsDir, e.IsDir ? 0 : e.Size, e.Modified.isValid() ? e.Modified.toSecsSinceEpoch() : 0, implicit))
    {
      ++FFilteredCount;
      continue;
    }
    FEntries.append(e);
  }
  endResetModel();
  sort(FSortColumn, FSortOrder);
}

int DirModel::rowOf(const QString & name) const
{
  for (int r = 0; r < FEntries.size(); ++r)
    if (FEntries[r].Name == name)
      return r;
  return -1;
}

// TCustomScpExplorerForm::DirViewGetItemColor: pierwsza pasująca maska z listy kolorów
QColor DirModel::fileColor(const DirEntry & e) const
{
  const Configuration & cfg = config();
  if (cfg.FileColors.isEmpty() || e.IsParent)
    return {};
  if (e.ColorVersion != cfg.FileColorsVersion)
  {
    static int compiledVersion = -1;
    static QList<QPair<FileMasks, int>> compiled;
    if (compiledVersion != cfg.FileColorsVersion)
    {
      compiled.clear();
      for (const FileColor & fc : cfg.FileColors)
        compiled.append({FileMasks(fc.Mask), fc.Color});
      compiledVersion = cfg.FileColorsVersion;
    }
    QString dir = FPath;
    while (dir.size() > 1 && dir.endsWith('/'))
      dir.chop(1);
    const qint64 mtime = e.Modified.isValid() ? e.Modified.toSecsSinceEpoch() : 0;
    e.Color = QColor();
    for (const auto & [masks, color] : std::as_const(compiled))
      if (masks.matchesColor(e.Name, e.IsDir, dir, e.IsDir ? 0 : e.Size, mtime))
      {
        if (color != 0)
          e.Color = QColor(color & 0xFF, (color >> 8) & 0xFF, (color >> 16) & 0xFF);
        break;
      }
    e.ColorVersion = cfg.FileColorsVersion;
  }
  return e.Color;
}

QVariant DirModel::data(const QModelIndex & index, int role) const
{
  if (!index.isValid())
    return {};
  const DirEntry & e = FEntries[index.row()];
  const Column col = FColumns[index.column()];

  if (role == Qt::DecorationRole && col == Name)
  {
    if (FThumbnailMode)
      if (auto it = FThumbnails.constFind(e.Name); it != FThumbnails.constEnd())
        return it.value();
    return e.Icon;
  }
  if (role == Qt::TextAlignmentRole)
    return col == Size ? QVariant(Qt::AlignRight | Qt::AlignVCenter) : QVariant(Qt::AlignLeft | Qt::AlignVCenter);
  if (role == Qt::ForegroundRole)
  {
    if (const QColor c = fileColor(e); c.isValid())
      return c;
    if (e.IsHidden)
      return WinLook::colors().GrayText;  // ukryte pliki wyszarzone jak w WinSCP
    return FTextColor.isValid() ? QVariant(FTextColor) : QVariant();
  }
  if (role == Qt::ToolTipRole && col == Name && e.IsLink)
    return QString("%1 → %2").arg(e.Name, e.LinkTarget);
  if (role == Qt::EditRole && col == Name)
    return e.Name;
  if (role != Qt::DisplayRole)
    return {};

  switch (col)
  {
    case Name: return e.Name;
    case Size:
      if (e.IsDir && !e.SizeCalculated) return QString();
      switch (config().FormatSizeBytes)   // TFormatBytesStyle: fbNone, fbKilobytes, fbShort
      {
        case 0: return QLocale().toString(e.Size);
        case 2: return formatBytes(e.Size);
        default: return formatKilobytes(e.Size);
      }
    case Type: return e.Type;
    case Changed:
      if (!e.Modified.isValid())
        return QString();
      if (e.ModifiedPrecision >= 2)
        return QLocale().toString(e.Modified.date(), QLocale::ShortFormat);
      return QLocale().toString(e.Modified.date(), QLocale::ShortFormat) + " " +
             e.Modified.time().toString(e.ModifiedPrecision == 1 ? "HH:mm" : "HH:mm:ss");
    case Rights: return e.IsParent ? QString() : e.Rights;
    case Owner: return e.Owner;
    case Group: return e.Group;
    case LinkTarget: return e.LinkTarget;
    case Ext: return e.IsDir ? QString() : QFileInfo(e.Name).suffix();
    case Attr: return e.IsParent ? QString() : e.Rights;   // w Linuksie zamiast atrybutów Windows – prawa
  }
  return {};
}

Qt::ItemFlags DirModel::flags(const QModelIndex & index) const
{
  Qt::ItemFlags f = QAbstractTableModel::flags(index);
  if (index.isValid() && !FEntries[index.row()].IsParent)
  {
    f |= Qt::ItemIsDragEnabled;
    if (FColumns[index.column()] == Name)
      f |= Qt::ItemIsEditable;
  }
  return f;
}

QStringList DirModel::mimeTypes() const
{
  return {"application/x-linuxscp-files", "text/uri-list"};
}

QMimeData * DirModel::mimeData(const QModelIndexList & indexes) const
{
  QStringList names;
  for (const QModelIndex & i : indexes)
    if (i.isValid() && !FEntries[i.row()].IsParent && !names.contains(FEntries[i.row()].Name))
      names << FEntries[i.row()].Name;
  return (FMimeFactory && !names.isEmpty()) ? FMimeFactory(names) : nullptr;
}

bool DirModel::setData(const QModelIndex & index, const QVariant & value, int role)
{
  if (role != Qt::EditRole || !index.isValid() || FColumns[index.column()] != Name)
    return false;
  const QString newName = value.toString().trimmed();
  const QString oldName = FEntries[index.row()].Name;
  if (!newName.isEmpty() && newName != oldName && !newName.contains('/'))
    emit renameRequested(oldName, newName);
  return false;   // lista odświeży się po udanej zmianie nazwy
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
    case Changed: return tr("Date modified");   // SDirViewChangedCol2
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
  coll.setNumericMode(config().NaturalOrderNumericalSorting);
  const bool dirsByName = config().AlwaysSortDirectoriesByName;
  coll.setCaseSensitivity(Qt::CaseInsensitive);

  emit layoutAboutToBeChanged();
  std::stable_sort(FEntries.begin(), FEntries.end(), [&](const DirEntry & a, const DirEntry & b) {
    // ".." zawsze na górze, katalogi przed plikami (jak TCustomDirView)
    if (a.IsParent != b.IsParent) return a.IsParent;
    if (a.IsDir != b.IsDir) return a.IsDir;
    int r = 0;
    switch ((dirsByName && a.IsDir) ? Name : c)
    {
      case Size: r = (a.Size < b.Size) ? -1 : (a.Size > b.Size); break;
      case Changed: r = (a.Modified < b.Modified) ? -1 : (a.Modified > b.Modified); break;
      case Type: r = coll.compare(a.Type, b.Type); break;
      case Rights: r = a.Rights.compare(b.Rights); break;
      case Owner: r = coll.compare(a.Owner, b.Owner); break;
      case Group: r = coll.compare(a.Group, b.Group); break;
      case Attr: r = a.Rights.compare(b.Rights); break;
      case LinkTarget: r = coll.compare(a.LinkTarget, b.LinkTarget); break;
      case Ext:
      {
        const int da = int(a.Name.lastIndexOf('.')), db = int(b.Name.lastIndexOf('.'));
        r = coll.compare(da > 0 ? a.Name.mid(da + 1) : QString(), db > 0 ? b.Name.mid(db + 1) : QString());
        break;
      }
      default: break;
    }
    if (r == 0)
      r = coll.compare(a.Name, b.Name);
    if (r == 0)
      r = a.Name.compare(b.Name);  // "WIELKIE.TXT" vs "wielkie.txt" – stabilnie
    return order == Qt::AscendingOrder ? r < 0 : r > 0;
  });
  emit layoutChanged();
}
