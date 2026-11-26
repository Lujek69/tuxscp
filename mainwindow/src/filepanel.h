// SPDX-License-Identifier: GPL-3.0-or-later
// Panel plików (LocalPanel / RemotePanel z ScpCommander.dfm):
// dok z paskami narzędzi, TPathLabel, lista plików, pasek stanu panelu.
#pragma once

#include "config.h"

#include <QElapsedTimer>
#include <QPointer>

#include "dirmodel.h"

#include <QMainWindow>
#include <QHash>
#include <QUrl>
#include <functional>
#include <QStringList>

class QComboBox;
class QMimeData;
class QLabel;
class QToolBar;
class QTreeView;
class FileSystem;
class UiDef;

class PathLabel : public QWidget
{
  Q_OBJECT
public:
  explicit PathLabel(QWidget * parent = nullptr);
  void setPath(const QString & path) { FPath = path; update(); }
  void setMask(const QString & mask) { FMask = mask; update(); }
  void setActive(bool active) { FActive = active; update(); }
  QSize sizeHint() const override { return {100, 21}; }
signals:
  void clicked();
  void maskClicked();                       // TPathLabel.OnMaskClick: filtr panelu
  void pathClicked(const QString & path);   // TPathLabel.OnPathClick: katalog pod kursorem
protected:
  void paintEvent(QPaintEvent *) override;
  void mousePressEvent(QMouseEvent * e) override;
  void mouseMoveEvent(QMouseEvent * e) override;
  void enterEvent(QEnterEvent *) override { FHover = true; update(); }
  void leaveEvent(QEvent *) override { FHover = false; FMouseX = -1; update(); }
private:
  // Wyświetlana ścieżka jako ciąg fragmentów ("/", "katalog/", ".../"), każdy z katalogiem,
  // do którego prowadzi kliknięcie (HotTrackPath, przy skróceniu FShortenedPath)
  struct Token { QString Text; QString Target; int X = 0, Width = 0; };
  QList<Token> layoutPath(const QString & path, int width) const;
  int hotToken() const;   // indeks fragmentu pod kursorem albo -1
  QString FPath, FMask;
  QList<Token> FTokens;
  QRect FMaskRect;
  bool FActive = false;
  bool FHover = false;
  int FMouseX = -1;
};

class DirTree;
class QAbstractItemView;
class QSplitter;

class FilePanel : public QMainWindow
{
  Q_OBJECT
public:
  enum Side { Local, Remote };

  FilePanel(Side side, UiDef * ui, QWidget * parent = nullptr);

  void setFileSystem(FileSystem * fs, const QString & startPath = QString(), const QString & focusName = QString());
  QString currentName() const;   // plik pod kursorem (PreservePanelState)
  void setHomeOverride(const QString & dir) { FHomeOverride = dir; }
  FileSystem * fileSystem() const { return FFs; }

  Side side() const { return FSide; }
  void setActive(bool active);
  // Kolor strony: tło listy plików (TCustomScpExplorerForm::PanelColor); nieprawidłowy = domyślne
  void setSessionColor(const QColor & color);
  bool isActive() const { return FActive; }
  QTreeView * view() const { return FView; }
  DirModel * model() const { return FModel; }
  void navigate(const QString & path, bool addToHistory = true, const QString & focusName = QString());
  void refresh();
  // Zaznaczone pliki, a bez zaznaczenia – plik pod kursorem (jak TCustomDirView); bez ".."
  QStringList selectedNames() const;
  QList<DirEntry> selectedEntries() const;
  QStringList explicitlySelectedNames() const;   // tylko zaznaczone (bez pliku pod kursorem)
  void selectNames(const QStringList & names);

  // Zaznaczanie (menu Zaznacz; TCustomDirView::SelectFiles, SelectAll, Save/RestoreSelectedNames)
  enum SelectMode { SelectAllItems, SelectNone, SelectInvert };   // TSelectMode: smAll, smNone, smInvert
  void selectAll(SelectMode mode);
  void selectFiles(const QString & masks, bool directories, bool select);
  void selectSameExt(bool select);
  void selectCurrentItem();             // Insert: przełącz zaznaczenie i przejdź do następnego (NortonLike)
  void saveSelectedNames();             // przed operacją na plikach
  void restoreSelectedNames();
  bool selectedNamesSaved() const { return !FSavedNames.isEmpty(); }
  void setFilterMask(const QString & mask);   // filtr panelu (Mask), "" = brak
  void calculateDirectorySizes();             // CalculateDirectorySizesAction: rozmiar w kolumnie Rozmiar
  void showPathMenu();                        // Local/RemoteChangePathAction (Alt+F1/F2): lista ścieżek
  QStringList selectedPaths() const;          // pełne ścieżki zaznaczonych (lista do schowka)
  // Sortowanie (Sort*Action): ta sama kolumna – zmiana kierunku; toggleSort – tylko kierunek
  void sortBy(int column);
  void toggleSortOrder();
  void setSortOrder(Qt::SortOrder order);
  void resetColumnLayout();
  void autoSizeColumns();
  void setStatusBarVisible(bool visible);
  // Drzewo katalogów (Local/RemoteTreeAction, GoToTreeAction); explorer – drzewo po lewej (ScpExplorer)
  void setTreeVisible(bool visible);
  bool isTreeVisible() const;
  void focusTree();
  void setExplorerLayout(bool explorer);
  DirTree * tree() const { return FTree; }
  // Widok listy (TDirViewStyle): 0 Ikony, 1 Małe ikony, 2 Lista, 3 Szczegóły, 4 Miniatury
  enum ViewStyle { IconStyle, SmallIconStyle, ListStyle, ReportStyle, ThumbnailStyle };
  static constexpr int ThumbnailSize = 128;
  void setViewStyle(int style);
  int viewStyle() const { return FViewStyle; }
  QAbstractItemView * activeView() const;
  // Pole ścieżki (Local/RemotePathComboBox; w Explorerze UnixPathComboBox na pasku adresu)
  QWidget * makeCombo(const QJsonObject & item, QWidget * parent);
  QMenu * createPopupMenu() override;   // menu pasków panelu (CommanderLocalPanel/RemotePanel)
  QString filterMask() const;

  // Operacje na plikach (Current*/Local*/Remote* akcje z WinSCP)
  void deleteSelected();
  void renameCurrent();
  void createDirectory();
  // Dowiązanie (TCustomScpExplorerForm::AddEditLink, Symlink.dfm): add – zawsze nowe,
  // inaczej na dowiązaniu edycja jego celu; allowHardLink – serwer obsługuje dowiązania twarde
  void addEditLink(bool add, bool allowHardLink);
  void showProperties();
  void applyConfiguration();

  // Przeciąganie z panelu zdalnego do innych programów: pobranie do katalogu tymczasowego
  void setDragDownloader(std::function<QList<QUrl>(const QStringList & paths)> f) { FDragDownloader = std::move(f); }
  static const char * MimeType;

signals:
  void activated(FilePanel * panel);
  // Prawy przycisk w liście plików (RemoteFilePopup/LocalFilePopup albo *DirViewPopup, gdy pod kursorem
  // nie ma pliku); plik pod kursorem staje się bieżący, jeśli nie był zaznaczony
  void contextMenuRequested(FilePanel * panel, const QPoint & globalPos, bool onFile);
  // Upuszczenie na panel. sourceSide: 0 = panel lokalny, 1 = panel zdalny, 2 = inny program (pliki lokalne)
  void filesDropped(FilePanel * target, int sourceSide, const QStringList & sourcePaths, const QString & targetDir,
                    bool move);
  void pathChanged(FilePanel * panel);
  void fileOpenRequested(FilePanel * panel, const QString & name);   // Enter / podwójne kliknięcie na pliku
  void filterRequested(FilePanel * panel);   // kliknięcie maski w ścieżce albo "N odfiltrowanych"

protected:
  bool eventFilter(QObject * o, QEvent * e) override;
  void resizeEvent(QResizeEvent * e) override;

private:
  void connectActions();
  void openCurrent();
  void onListed(const QString & path, const QVector<DirEntry> & entries);
  void onFailed(const QString & path, const QString & message);
  void updatePathCombo();
  void runOperation(int id, const QString & focusName);
  void onOperationFinished(int id, const QString & error);
  QMimeData * createMimeData(const QStringList & names);
  bool handleDrag(QEvent * e);
  QString dropTargetDir(const QPoint & pos) const;
  void updateStatus();
  void applyColumnWidths();
  // Układ kolumn (TDirViewColProperties.ParamsStr): szerokości, widoczność, kolejność, sortowanie
  void loadColumnLayout(const QString & params);
  void saveColumnLayout();
  void updateColumnActions();
  void columnMenu(const QPoint & pos);
  bool FLoadingLayout = false;
  bool FLayoutLoaded = false;
  int FModelChanging = 0;       // trwa zmiana układu/reset modelu (layoutChanged, modelReset)   // układ kolumn wczytany dla bieżącego stylu – dopiero wtedy wolno go zapisywać
  void setColumnVisible(int index, bool visible);   // TCustomListViewColProperties::SetVisibleInternal
  bool FLocalBrowser = false;   // panel zdalny z lokalnym systemem plików (karta lokalna)
  DirModel::Style modelStyle() const { return FModel->style(); }
  QString & layoutParams() const;   // DirViewParams: LocalPanel / RemotePanel / OtherLocalPanel
  QHash<int, int> FColumnWidths;   // ostatnia szerokość kolumn (także ukrytych)
  QString prefix() const { return FSide == Local ? "Local" : "Remote"; }

  struct Pending { QString Path; QString FocusName; bool AddToHistory = false; bool Active = false; };

  Side FSide;
  UiDef * FUi;
  FileSystem * FFs = nullptr;
  Pending FPending;
  QHash<int, QString> FOperations;
  std::function<QList<QUrl>(const QStringList &)> FDragDownloader;   // id operacji -> nazwa do zaznaczenia po odświeżeniu
  bool FActive = false;
  DirModel * FModel;
  QTreeView * FView;
  PathLabel * FPathLabel;
  QComboBox * FPathCombo = nullptr;          // pole na pasku panelu
  QList<QPointer<QComboBox>> FPathCombos;   // wszystkie pola ścieżki panelu
  QToolBar * FStretchBar = nullptr;
  QList<QToolBar *> FFirstRow;
  QStringList FSavedNames;
  QWidget * FStatusBar = nullptr;
  QLabel * FStatusSelection;
  QLabel * FStatusHidden;
  QLabel * FStatusFilter;
  QStringList FBack, FForward;
  DirTree * FTree = nullptr;
  QSplitter * FTreeSplitter = nullptr;
  bool FTreeVisible = false;
  bool FExplorer = false;
  QString FHomeOverride;
  class QListView * FIconView = nullptr;
  class QStackedWidget * FViewStack = nullptr;
  int FViewStyle = ReportStyle;
  int & viewStyleSetting() const;
  void applyViewStyle();
  bool incrementalSearch(class QKeyEvent * k);
  QString FSearchText;
  QElapsedTimer FSearchClock;
  void requestThumbnails();
  Configuration::PanelTree & treeConfig() const;
  void applyTreeLayout();
  void saveTreeSize();
};
