// SPDX-License-Identifier: GPL-3.0-or-later
// Model listy plików – odpowiednik TDirView (lokalny) i TUnixDirView (zdalny).
// Na razie oba czytają lokalny system plików; zdalny dostanie backend SFTP z rdzenia.
#pragma once

#include <QAbstractTableModel>
#include <QDateTime>
#include <QIcon>
#include <QVector>

struct DirEntry
{
  QString Name;
  bool IsDir = false;
  bool IsParent = false;
  bool IsHidden = false;
  qint64 Size = 0;
  QDateTime Modified;
  QString Type;
  QString Rights;
  QString Owner;
  QString Group;
  QString LinkTarget;
  QIcon Icon;
};

class DirModel : public QAbstractTableModel
{
  Q_OBJECT
public:
  // Kolejność jak TDirViewCol / TUnixDirViewCol w WinSCP
  enum Column { Name, Size, Type, Changed, Attr, Ext, Rights, Owner, Group, LinkTarget };
  enum Style { LocalStyle, RemoteStyle };

  DirModel(Style style, QObject * parent = nullptr);

  bool setPath(const QString & path);
  QString path() const { return FPath; }
  void refresh() { setPath(FPath); }

  void setShowHidden(bool show) { FShowHidden = show; refresh(); }
  bool showHidden() const { return FShowHidden; }
  int hiddenCount() const { return FHiddenCount; }

  const DirEntry & entry(int row) const { return FEntries[row]; }
  QVector<Column> columns() const { return FColumns; }
  static int defaultWidth(Style style, Column c);

  int rowCount(const QModelIndex & = {}) const override { return FEntries.size(); }
  int columnCount(const QModelIndex & = {}) const override { return FColumns.size(); }
  QVariant data(const QModelIndex & index, int role) const override;
  QVariant headerData(int section, Qt::Orientation o, int role) const override;
  void sort(int column, Qt::SortOrder order) override;

  static QString formatBytes(qint64 bytes);       // FormatBytes(fbShort)
  static QString formatKilobytes(qint64 bytes);   // FormatBytes(fbKilobytes)

private:
  Style FStyle;
  QString FPath;
  bool FShowHidden = false;
  int FHiddenCount = 0;
  QVector<Column> FColumns;
  QVector<DirEntry> FEntries;
  int FSortColumn = 0;
  Qt::SortOrder FSortOrder = Qt::AscendingOrder;
};
