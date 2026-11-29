// SPDX-License-Identifier: GPL-3.0-or-later
// Okno główne w układzie Commander (ScpCommander.dfm + CustomScpExplorer.dfm).
#pragma once

#include "copyparam.h"
#include "sessiondata.h"

#include <QDateTime>
#include <QHash>
#include <QUrl>
#include "customcommand.h"
#include <QMainWindow>
#include <functional>
#include "syncdialogs.h"
#include <QPointer>
#include <QSet>

class FilePanel;
class LocalFileSystem;
class RemoteFileSystem;
class TransferQueue;
class QTimer;
class QMenu;
class QLabel;
class QSplitter;
class QTabBar;
class QTreeWidget;
class UiDef;

inline const char * AppName = "TuxSCP";  // nazwa robocza – nie "WinSCP" (znak towarowy)

class MainWindow : public QMainWindow
{
  Q_OBJECT
public:
  explicit MainWindow(UiDef * ui, QWidget * parent = nullptr);

  void setQueueVisible(bool visible);
  void fillDemoQueue();
  void showLogin();
  void openSession(const SessionData & data);
  void openDirectory(FilePanel * panel, bool addBookmark);
  void findFiles();
  // Polecenia własne i konsola
  void cleanupTemporaryFolders();   // przy starcie (TemporaryDirectoryCleanup)
  // Akcja startowa (logowanie, sesja z wiersza poleceń…) dopiero po pytaniu o stare foldery tymczasowe –
  // inaczej jej okno otwiera się wewnątrz pytania i oba blokują się nawzajem
  void whenStartupReady(const std::function<void()> & action);
  void openConsole(const QString & log = QString(), const QString & command = QString());
  void runCustomCommand(const CustomCommandType & command);
  int customCommandState(const CustomCommandType & command, int listType) const;   // -1 ukryte, 0 wyłączone, 1
  void fillCustomCommandsMenu(QMenu * menu, bool fileCommands);
  void adHocCustomCommand();
  void updateCustomCommandShortcuts();
  void updateBookmarkShortcuts();   // skróty zakładek wspólnych (FindByShortCut w KeyDown)
  void transferPresetAutoSelect();
  void openFile(FilePanel * panel, const QString & name);
protected:
  void selectByMask(FilePanel * panel, bool select);
  void filterPanel(FilePanel * panel);
  void closeEvent(QCloseEvent * e) override;
  bool eventFilter(QObject * o, QEvent * e) override;
  void changeEvent(QEvent * e) override;
public:
  static CopyParam editCopyParam(bool text = false);
  void closeSession();
  void showPreferences(const QString & sheet = QString());
  void synchronize();          // Polecenia > Synchronizuj (TCustomScpExplorerForm::FullSynchronizeDirectories)
  void synchronizeLocalLocal();
  SynchronizeChecklistDialog::Handlers checklistHandlers(bool localLocal);
  bool waitFileOperation(class FileSystem * fs, int id, QString * error = nullptr);
  void compareDirectories();   // Polecenia > Porównaj katalogi
  void keepUpToDate();         // Polecenia > Utrzymuj aktualny katalog zdalny (Ctrl+U)
  void applyConfiguration();
  void debugMark(const QString & spec);   // testy menu Zaznacz: "select:*.txt;invert;filter:*.sh;..."
  void debugCopy(const QString & remoteName);   // dla zrzutów ekranu / testów

signals:
  void sessionOpened();

private:
  void buildMenu();
  void buildToolbars();
  QWidget * buildQueue(QWidget * parent);
  void buildStatusBar();
  void connectActions();
  void setActivePanel(FilePanel * panel);
  void updateTitle();
  // queueMode: -1 jak "Przesyłaj domyślnie w tle", 0 – na pierwszym planie (*NonQueueAction), 1 – w tle (*QueueAction)
  void copyFiles(FilePanel * source, bool move = false, int queueMode = -1);
  void transfer(bool upload, const QStringList & sources, const QString & targetDir, bool move, bool dragDrop = false,
                int queueMode = -1);
  static bool confirmTransfer(bool dragDrop);   // ConfirmTransferring albo DDTransferConfirmation
  QList<QUrl> downloadForDrag(const QStringList & remotePaths);
  // Edycja (F4): lokalnie od razu, zdalnie przez kopię w ~/.cache/TuxSCP/edit i odsyłanie po zapisie
  // editor: "" = edytor wbudowany, "open" = aplikacja skojarzona, inaczej identyfikator pliku .desktop
  // editor: "auto" = według listy Preferencje > Edytory (F4), "" = wewnętrzny, "open" = skojarzony,
  // "cmd:polecenie" = edytor zewnętrzny, inaczej identyfikator pliku .desktop
  void editFiles(FilePanel * panel, const QString & editor = QStringLiteral("auto"));
  void newFile(FilePanel * panel);
  void editRemote(const QString & remotePath, const QString & editor, bool isNew, bool text = false);
  bool launchExternal(const QString & editor, const QString & file);
  void fillEditMenu(QMenu * menu, FilePanel * panel);
  void panelContextMenu(FilePanel * panel, const QPoint & globalPos, bool onFile);   // *FilePopup / *DirViewPopup   // podmenu "Edytuj" jak w WinSCP; panel = nullptr – aktywny
  void editWith(FilePanel * panel);
  void uploadEdited(const QString & localFile, const QString & remoteDir, class EditorWindow * editor);
  bool runModal(int queueItemId);   // okno postępu do końca elementu kolejki; true = sukces
  void rebuildQueueView();
  void updateQueueRow(int id);
  // Panel kolejki (TQueueController, QueuePopup, akcje Queue* z NonVisual)
  enum OnceEmpty { OnceIdle, OnceDisconnect, OnceSuspend, OnceShutDown };   // TOnceDoneOperation
  int FOnceEmpty = OnceIdle;
  bool FForceClose = false;          // zamknięcie programu bez pytania (po opróżnieniu kolejki)
  int queueSelected() const;          // id elementu pod kursorem w liście kolejki, 0 = brak
  void connectQueueActions();
  void connectMiscActions();
  void localLocalCopy(const QStringList & sources, const QString & targetDir, bool move, bool dragDrop = false);   // LocalLocalCopy
  // Tryb karty lokalnej (IsLocalBrowserMode): przyciski kopiowania jak LocalLocal*/LocalOther*, bez kolejki
  void applyLocalBrowserMode(bool on);
  struct ActionLook { QString Text, ToolTip, StatusTip; QIcon Icon; };
  QHash<QString, ActionLook> FRemoteModeLook;
  // RemoteTransferFiles: duplikowanie (Shift+F5) albo przenoszenie (Shift+F6) plików zdalnych
  void remoteTransferFiles(const QStringList & sources, bool move);
  bool waitQueueItem(TransferQueue * queue, int id);   // okno postępu do końca elementu; true = sukces         // polecenia menu: schowek, karty, pomoc, ścieżki
  void connectToolbarActions();      // Widok > Paski narzędzi, pasek stanu, karty, rozmiar ikon
  void applyToolbarLook();           // blokada, rozmiar ikon, etykiety tekstowe
  void saveToolbarsVisibility();
  QToolBar * toolbarByName(const QString & name) const;
  void connectRuntimeMenus();
  void connectBands();
  void applyInterface(bool explorer);
  void applyInterfaceShortcuts();
  void applyInterfaceLayout();
  void applyShortcutScheme();
  void notify(const QString & title, const QString & message);
  class QSystemTrayIcon * FTray = nullptr;
  class QShortcut * FTabShortcut = nullptr;
  void buildCommandLine();
  QStringList FTemporaryRoots;   // katalogi tymczasowe tego uruchomienia (usuwane przy zamknięciu)
  void updateQueueFileList();
  class QListWidget * FQueueFileList = nullptr;
  void updateCustomCommandsToolbar();
  void runExtension(const struct Extension & e);
  void showCommandOutput(const QString & title, const QString & output);
  void updateCustomCommandsToolbarState();
  QToolBar * FCustomCommandsBar = nullptr;
  void updateCommandLine();
  bool commandLineLocal() const;
  void goToCommandLine();
  bool executeCommandLine();
  void fileListToCommandLine();
  QToolBar * FCommandLineBar = nullptr;
  bool FExplorer = false;            // interfejs Explorer (config().UiInterface == 1)
  QWidget * FAddressHolder = nullptr; // pasek Address: miejsce na pole ścieżki panelu zdalnego
  class QLabel * FCommandLinePrompt = nullptr;
  class QComboBox * FCommandLineCombo = nullptr;
  QMenu * createPopupMenu() override;
  void pasteFromClipboard();         // PasteAction3: pliki ze schowka do aktywnego panelu
  void fillOpenedTabsMenu(QMenu * menu);
  void updateSessionActions();       // UPD: polecenia zależne od połączenia
  void openInTerminal();             // PuttyAction: sesja ssh w emulatorze terminala
  void saveWorkspace(const QString & presetName = QString(), bool savePasswords = false);   // SaveWorkspaceAction; nazwa podana – bez okna
  void openWorkspace(const QString & name);
  static QStringList workspaceNames();
  void syncBrowse(FilePanel * from); // SynchronizeBrowsingAction2
  bool FSyncBrowsing = false, FSyncing = false;
  QString FLastPath[2];              // poprzednia ścieżka paneli (lokalny, zdalny) dla synchronizacji przeglądania
  void updateQueueActions();
  void queueContextMenu(const QPoint & pos);
  void setOnceEmpty(int op);
  void setQueueShow(int show);       // QueueView.Show: qvShow / qvHideWhenEmpty / qvHide

  UiDef * FUi;
  FilePanel * FLocal = nullptr;
  FilePanel * FRemote = nullptr;
  FilePanel * FActive = nullptr;
  QSplitter * FSplitter = nullptr;
  QTabBar * FTabs = nullptr;
  QWidget * FQueuePanel = nullptr;
  QTreeWidget * FQueueView = nullptr;
  LocalFileSystem * FLocalFs = nullptr;
  LocalFileSystem * FOtherLocalFs = nullptr;
  // Sesje w kartach (TTerminalManager): stan każdej karty; FSftp/FQueue/FProtocol = bieżąca
  struct SessionTab
  {
    RemoteFileSystem * Fs = nullptr;
    TransferQueue * Queue = nullptr;
    SessionData Data;
    SessionData Session;   // z odszyfrowanymi hasłami – do ponownego połączenia
    int Protocol = 0;
    QDateTime Start;
    QString LocalPath, RemotePath;   // karta lokalna: RemotePath = katalog prawego panelu (OtherLocalDirectory)
    bool Local = false;              // karta z dwoma panelami lokalnymi (LocalBrowser)
    bool CommandSessionConfirmed = false;   // ConfirmCommandSession: zgoda na osobną sesję powłoki
    QString PanelFocusLocal, PanelFocusRemote;   // PreservePanelState: bieżące pliki paneli
    bool Pending = false;      // karta przestrzeni roboczej jeszcze bez połączenia (WorkspaceConnectAll wyłączone)
    bool Connecting = false;   // trwa łączenie karty Pending
  };
  void openSession(const SessionData & data, SessionTab * placeholder);
  bool ensureCommandSession();   // EnsureCommandSessionFallback: pytanie przed poleceniem w sesji SFTP
  QList<SessionTab *> FSessions;
  SessionTab * FCurrent = nullptr;
  bool FCleanupRunning = false;
  QList<std::function<void()>> FPendingStartup;
  void switchToSession(SessionTab * s);
  void closeSessionTab(SessionTab * s);
  void onConnectionLost(SessionTab * s, const QString & message);
  void reconnectTab(SessionTab * s);
  void newLocalTab(const QString & leftPath = QString(), const QString & rightPath = QString());
  QString tabCaption(SessionTab * t) const;
  void onQueueEmpty(SessionTab * tab);   // akcja "Po opróżnieniu kolejki"
  void rebuildTabs();
  void applySessionLook();   // karta, kolory, pasek stanu dla bieżącej sesji (albo trybu lokalnego)
  QHash<QString, QPointer<TransferQueue>> FEditQueues;
  // EditorCheckNotModified: czas modyfikacji pliku na serwerze przy otwarciu (SourceTimestamp) i sesja
  QHash<QString, QDateTime> FEditSourceTime;
  QHash<QString, QPointer<class RemoteFileSystem>> FEditFs;
  QDateTime remoteModification(class RemoteFileSystem * fs, const QString & dir, const QString & name);
  QSet<QString> FEditTextMode;   // pliki edytowane w trybie tekstowym (ExternalEditorText)   // edytowany plik -> kolejka jego sesji
  RemoteFileSystem * FSftp = nullptr;
  class FileFindDialog * FFindDialog = nullptr;
  QString FCopyParamAutoSelected, FCopyParamDefault;   // TCustomScpExplorerForm: ostatni wybrany automatycznie / "domyślny"
  CustomCommandType FLastCustomCommand;          // ostatnie polecenie ad hoc
  QList<QAction *> FCustomCommandShortcuts;
  QList<QAction *> FBookmarkShortcuts;
  bool runRemoteCommand(const RemoteCommandJob & job, QString & output);
  bool runLocalCommand(const QString & command, const QString & dir, bool wait, QString * output);
  TransferQueue * FQueue = nullptr;
  QLabel * FProtocolLabel = nullptr;
  int FProtocol = fsSFTP;
  QList<class QComboBox *> FTransferCombos;
  void updateTransferCombos();
  QLabel * FLockLabel = nullptr;
  QLabel * FTimeLabel = nullptr;
  QTimer * FSessionTimer = nullptr;
  QTimer * FRefreshTimer = nullptr;
  QDateTime FSessionStart;
  int FEditCounter = 0;
  class QFileSystemWatcher * FEditWatcher = nullptr;
  QHash<QString, QString> FWatchedEdits;     // plik lokalny -> katalog zdalny (edytor zewnętrzny)
  QHash<QString, QDateTime> FUploadedStamp;  // ostatnio odesłana wersja
};
