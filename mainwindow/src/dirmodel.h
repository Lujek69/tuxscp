// SPDX-License-Identifier: GPL-3.0-or-later
// Model listy plików – odpowiednik TDirView (lokalny) i TUnixDirView (zdalny).
// Model tylko prezentuje listing; dane dostarcza FileSystem (lokalny lub SFTP).
#pragma once
#include <QImage>
#include <QPixmap>
#include <QHash>

#include <QAbstractTableModel>
#include <QColor>
#include <QDateTime>
#include <QFile>
#include <QIcon>
#include <QMetaType>
#include <QVector>
#include <functional>

class QMimeData;

struct DirEntry
{
  QString Name;
  bool IsDir = false;        // katalog albo dowiązanie do katalogu
  bool IsParent = false;
  bool IsHidden = false;
  bool IsLink = false;
  qint64 Size = 0;
  quint32 Mode = 0;          // bity uprawnień POSIX (07777)
  QDateTime Modified;
  int ModifiedPrecision = 0;  // 0 sekundy, 1 minuty, 2 dni – jak WinSCP pokazuje bez sekund/godziny
  QString Type;
  QString Rights;
  QString Owner;
  QString Group;
  QString LinkTarget;
  QIcon Icon;
  bool SizeCalculated = false;   // katalog z obliczonym rozmiarem (CalculateDirectorySizes)
  // Pamięć podręczna koloru z Preferencje > Kolory plików (ważna dla Configuration::FileColorsVersion)
  mutable int ColorVersion = -1;
  mutable QColor Color;
};
Q_DECLARE_METATYPE(DirEntry)

class DirModel : public QAbstractTableModel
{
  Q_OBJECT
public:
  // Kolejność jak TDirViewCol / TUnixDirViewCol w WinSCP
  enum Column { Name, Size, Type, Changed, Attr, Ext, Rights, Owner, Group, LinkTarget };
  enum Style { LocalStyle, RemoteStyle };

  DirModel(Style style, QObject * parent = nullptr);
  void setStyle(Style style);   // panel zdalny w karcie lokalnej: kolumny lokalne (OtherLocalDirView)
  Style style() const { return FStyle; }

  void setListing(const QString & path, const QVector<DirEntry> & entries);
  void clear();
  QString path() const { return FPath; }

  void setShowHidden(bool show);
  bool showHidden() const { return FShowHidden; }
  int hiddenCount() const { return FHiddenCount; }
  // Filtr panelu (TCustomDirView::Mask): pozycje niepasujące są ukryte, katalogi pasują niejawnie
  void setMask(const QString & mask);
  QString mask() const { return FMask; }
  int filteredCount() const { return FFilteredCount; }
  void setTextColor(const QColor & c) { FTextColor = c; }   // kolor tekstu przy kolorze strony
  void setEntrySize(const QString & name, qint64 size);      // "Oblicz rozmiary katalogów"

  const DirEntry & entry(int row) const { return FEntries[row]; }
  int rowOf(const QString & name) const;
  // Widok miniatur (dvsThumbnail): obraz zamiast ikony pliku; czyszczone przy nowym listingu
  void setThumbnailMode(bool on);
  bool thumbnailMode() const { return FThumbnailMode; }
  void setThumbnail(const QString & name, const QImage & image);
  QVector<Column> columns() const { return FColumns; }
  static int defaultWidth(Style style, Column c);

  int rowCount(const QModelIndex & = {}) const override { return FEntries.size(); }
  int columnCount(const QModelIndex & = {}) const override { return FColumns.size(); }
  QVariant data(const QModelIndex & index, int role) const override;
  QColor fileColor(const DirEntry & e) const;   // kolor z Preferencje > Kolory plików, nieprawidłowy = brak
  QVariant headerData(int section, Qt::Orientation o, int role) const override;
  Qt::ItemFlags flags(const QModelIndex & index) const override;
  QStringList mimeTypes() const override;
  QMimeData * mimeData(const QModelIndexList & indexes) const override;
  Qt::DropActions supportedDragActions() const override { return Qt::CopyAction | Qt::MoveAction; }
  // Dane przeciągania tworzy panel (zna system plików)
  void setMimeFactory(std::function<QMimeData *(const QStringList & names)> f) { FMimeFactory = std::move(f); }
  bool setData(const QModelIndex & index, const QVariant & value, int role) override;
  void sort(int column, Qt::SortOrder order) override;

signals:
  // Zmiana nazwy w miejscu (F2) – model nie zmienia nazwy sam, robi to FileSystem
  void renameRequested(const QString & oldName, const QString & newName);

public:
  static QString formatBytes(qint64 bytes);       // FormatBytes(fbShort)
  static QString formatKilobytes(qint64 bytes);   // FormatBytes(fbKilobytes)
  static QString rightsFromQt(QFile::Permissions p);
  static QString rightsFromMode(quint32 mode);
  static QIcon iconForName(const QString & name, bool dir, bool link);
  static QString typeForName(const QString & name, bool dir);

private:
  bool FThumbnailMode = false;
  QHash<QString, QPixmap> FThumbnails;
  void rebuild();

  Style FStyle;
  QString FPath;
  bool FShowHidden = false;
  int FHiddenCount = 0;
  int FFilteredCount = 0;
  QColor FTextColor;
  QString FMask;
  QVector<Column> FColumns;
  QVector<DirEntry> FAll;      // pełny listing z systemu plików
  QVector<DirEntry> FEntries;  // po odfiltrowaniu ukrytych, z ".."
  std::function<QMimeData *(const QStringList &)> FMimeFactory;
  int FSortColumn = 0;
  Qt::SortOrder FSortOrder = Qt::AscendingOrder;
};
