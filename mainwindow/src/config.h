// SPDX-License-Identifier: GPL-3.0-or-later
// Konfiguracja programu (TConfiguration / TWinConfiguration / TGUIConfiguration)
// zapisywana w ~/.config/TuxSCP/WinSCP.ini w sekcjach i kluczach jak w WinSCP.
#pragma once

#include <QList>
#include <QObject>
#include "copyparam.h"
#include "customcommand.h"
#include "extensions.h"
#include <functional>
#include <QPair>
#include <QHash>
#include <QString>
#include <QStringList>
#include <atomic>

// Plik INI z zachowaniem kolejności sekcji i kluczy (żeby zapis stron nie kasował ustawień i odwrotnie)
class IniFile
{
public:
  bool load(const QString & path);
  bool save(const QString & path) const;

  QString value(const QString & section, const QString & key, const QString & def = QString()) const;
  void setValue(const QString & section, const QString & key, const QString & value);
  QStringList sections() const;
  void removeSection(const QString & section);
  void removeSectionsWithPrefix(const QString & prefix);
  QList<QPair<QString, QString>> keys(const QString & section) const;
  // Nazwy wartości jak MungeIniName w WinSCP: "=", "%" i znaki spoza ASCII jako %XX
  static QString mungeName(const QString & s);
  static QString unmungeName(const QString & s);

private:
  struct Section { QString Name; QList<QPair<QString, QString>> Keys; };
  Section * find(const QString & name);
  const Section * find(const QString & name) const;
  QList<Section> FSections;
};

// Kolor pliku z listy Preferencje > Kolory plików (TFileColorData): pierwsza pasująca maska wygrywa
struct FileColor
{
  int Color = 0;     // TColor (0x00BBGGRR)
  QString Mask;
};

// TStringList::CommaText Delphi: elementy rozdzielane "," lub białymi znakami, cudzysłowy z "" w środku
QStringList commaTextSplit(const QString & text);
QString commaTextJoin(const QStringList & items);

// Edytor z listy Preferencje > Edytory (TEditorData): pierwszy z pasującą maską jest używany przy F4
struct EditorPreference
{
  enum Kind { Internal = 0, External = 1, Open = 2 };   // TEditor: edInternal, edExternal, edOpen
  QString FileMask = QStringLiteral("*.*");
  int Editor = Internal;
  QString ExternalEditor;          // polecenie; "!.!" = plik, inaczej plik dopisany na końcu
  bool ExternalEditorText = false; // tryb tekstowy przy edycji plików zdalnych
  bool SDIExternalEditor = false;
  QString name() const;            // TEditorPreferences::GetName
};

class Configuration : public QObject
{
  Q_OBJECT
public:
  static Configuration & instance();
  static QString iniPath();            // własny plik INI albo domyślny
  static QString defaultIniPath();     // ~/.config/TuxSCP/WinSCP.ini
  static QString customIniPath();      // pusty = automatyczny plik INI
  static void setCustomIniPath(const QString & path);
  static QString customIniPointer();

  void load();
  // Program nazywał się wcześniej LinuxSCP: przy braku ~/.config/TuxSCP kopiuje ~/.config/LinuxSCP
  // (strony, ustawienia, rozszerzenia); stary katalog zostaje dla starszej wersji
  static void migrateFromLinuxScp();
  bool save();

  // [Configuration\Interface]
  bool ConfirmOverwriting = true;
  bool ConfirmDeleting = true;
  bool ConfirmRecycling = true;
  bool DeleteToRecycleBin = true;
  bool ShowHiddenFiles = false;
  int FormatSizeBytes = 1;          // fbNone = 0 (bajty), fbKilobytes = 1, fbShort = 2
  bool RenameWholeName = false;
  bool DefaultDirIsHome = true;
  // Preferencje dopięte w całości (klucze i wartości domyślne WinSCP, [Configuration\Interface…])
  bool SynchronizeSummary = true;          // podsumowanie po pełnej synchronizacji
  int DDTransferConfirmation = 2;          // TAutoSwitch: 0 tak, 1 nie, 2 jak "Potwierdzaj przesyłanie" ("DDTransferConfirmation2")
  bool ConfirmExitOnCompletion = true;     // pytanie przed wyjściem/rozłączeniem po zakończeniu kolejki
  bool ConfirmCommandSession = true;       // pytanie przed poleceniem w osobnej sesji powłoki
  bool BalloonNotifications = true;        // powiadomienia w zasobniku systemowym
  bool PreservePanelState = true;          // stan paneli (bieżący plik) przy przełączaniu kart
  int PanelSearch = 0;                     // TIncrementalSearch: -1 wył., 0 początek nazwy, 1 nazwa, 2 nazwa i rozszerzenie
  int NortonLikeMode = 1;                  // TNortonLikeMode: 0 nigdy, 1 klawiatura, 2 zawsze ("ExplorerStyleSelection")
  bool TreeOnLeft = false;                 // Commander: drzewo po lewej stronie listy
  bool ExplorerKeyboardShortcuts = false;  // Commander: skróty klawiszowe Explorera
  bool ShowFullAddress = true;             // Explorer: pełna ścieżka na pasku adresu
  bool EditorCheckNotModified = false;     // przed zapisem: czy plik na serwerze się nie zmienił
  bool EnableQueueByDefault = true;        // przetwarzanie kolejki włączone przy starcie
  bool MinimizeToTray = false;             // minimalizacja do zasobnika systemowego
  bool ExternalSessionInExistingInstance = true;   // sesje z zewnątrz w działającym oknie
  bool AutoSaveWorkspace = false;          // zapis przestrzeni roboczej przy wyjściu
  QString AutoWorkspace;
  bool AutoSaveWorkspacePasswords = false;
  bool SessionRememberPassword = true;     // "Zapamiętaj hasło dla tej sesji" domyślnie ("QueueRememberPassword")
  QString PuttyPath;                       // "Otwórz w PuTTY": polecenie terminala (puste = automatycznie)
  bool AutoOpenInPutty = false;            // nowa sesja od razu w terminalu
  bool PuttyPassword = false;              // hasło sesji przekazywane do PuTTY (-pw)
  bool TryFtpWhenSshFails = true;          // odrzucone SFTP: sprawdź port FTP
  bool ShowInaccesibleDirectories = true;  // katalogi bez dostępu widoczne na liście zdalnej
  bool NaturalOrderNumericalSorting = true;
  bool AlwaysSortDirectoriesByName = false;
  bool FullRowSelect = false;
  bool ShowLoginWhenNoSession = true;
  bool AutoReadDirectoryAfterOp = true;
  bool UseLocationProfiles = false;
  bool UseSharedBookmarks = false;
  QString SelectMask = QStringLiteral("*.*");   // maska wyszukiwania/zaznaczania
  bool SelectDirectories = false;               // "Zastosuj do katalogów" przy zaznaczaniu maską
  int LocaleSafe = 0;               // LCID języka; 0 = jak system (1045 polski, 1033 angielski)
  // [Configuration\Interface\Editor]
  QString EditorFontName;           // pusta = systemowa czcionka o stałej szerokości
  int EditorFontSize = 10;
  bool EditorWordWrap = false;
  int EditorTabSize = 8;
  bool EditorWarnLargeFile = true;  // WarnOrLargeFileSize
  int EditorLargeFileSize = 10 * 1024;   // KB
  int EditorEncoding = 65001;            // Encoding: 65001 = UTF-8 (CP_UTF8), 0 = domyślne systemu
  int EditorFontColor = 0;               // TColor (0x00BBGGRR); 0 = domyślny
  int EditorBackgroundColor = 0;
  QList<EditorPreference> EditorList;    // [Configuration\Interface\Editor\0..n]
  const EditorPreference & editorFor(const QString & fileName) const;
  // [Configuration\Interface\QueueView]
  int QueueViewShow = 1;            // qvShow = 0, qvHideWhenEmpty = 1, qvHide = 2
  bool QueueFileList = false;       // QueueView.FileList: lista plików zaznaczonej pozycji pod kolejką
  int QueueFileListHeight = 90;
  bool QueueViewToolBar = true;     // pasek narzędzi panelu kolejki
  // [Configuration\Interface\CopyParam]: ustawienia domyślne i presety (TGUIConfiguration)
  CopyParam DefaultCopyParam;
  QList<CopyParamPreset> CopyParamList;   // gdy CopyParamListDefaults – presety domyślne WinSCP
  bool CopyParamListDefaults = true;
  bool CopyParamAutoSelectNotice = true;
  // Preferencje > W tle (GUIConfiguration: QueueTransfersLimit, QueueKeepDoneItems[For]; CopyParam: Queue, QueueNoConfirmation)
  int QueueTransfersLimit = 2;
  // Preferencje > Wytrwałość ([Configuration\Interface], ms): SessionReopenAuto (0 = wył.),
  // SessionReopenTimeout (0 = bez limitu), SessionReopenAutoStall; SessionReopenAutoIdle[On], …Inactive
  // Preferencje > Środowisko, Panele, Commander, Okno ([Configuration\Interface], Commander)
  bool ConfirmClosingSession = true;
  bool ConfirmTransferring = true;
  bool ContinueOnError = false;
  bool ConfirmResume = true;
  bool BeepOnFinish = false;
  int BeepOnFinishAfter = 30;          // sekundy (w WinSCP.ini TDateTime binarnie)
  bool FlashTaskbar = true;
  int DoubleClickAction = 2;           // TDoubleClickAction: 0 otwórz, 1 kopiuj, 2 edytuj ("CopyOnDoubleClick")
  bool CopyOnDoubleClickConfirmation = false;
  QString PanelFontName;               // pusta = czcionka domyślna
  int PanelFontSize = 0;
  bool SwappedPanels = false;
  // Paski: Commander\StatusBar, SessionsTabs, Local/RemotePanel\StatusBar; [Interface] LockToolbars,
  // SelectiveToolbarText, LargerToolbar (0 normalne, 1 duże, 2 bardzo duże); widoczność pasków
  // (port: "Nazwa=0/1,…", WinSCP trzyma ją w złożonym ToolbarsLayout2)
  bool StatusBar = true, SessionsTabs = true, LocalStatusBar = true, RemoteStatusBar = true;
  bool LockToolbars = false, SelectiveToolbarText = true;
  int LargerToolbar = 0;
  QString ToolbarsVisibility;
  QString ExplorerToolbarsVisibility;   // to samo dla interfejsu Explorer (Interface\Explorer)
  // Układ kolumn paneli ([Commander\LocalPanel|RemotePanel] DirViewParams, format WinSCP:
  // "kolumna;rosnąco;0|szerokość,widoczna;…;@96|kolejność")
  static QString defaultDirViewParams(bool local)   // ScpCommander*PanelDirViewParamsDefault
  {
    return local ? QStringLiteral("0;1;0|150,1;70,1;120,1;150,1;55,0;55,0;@96|5;0;1;2;3;4")
                 : QStringLiteral("0;1;0|150,1;70,1;150,1;79,1;62,1;55,0;20,0;150,0;125,0;@96|6;7;8;0;1;2;3;4;5");
  }
  QString LocalPanelDirViewParams = defaultDirViewParams(true);
  QString RemotePanelDirViewParams = defaultDirViewParams(false);
  QString OtherLocalPanelDirViewParams = defaultDirViewParams(true);   // prawy panel karty lokalnej
  // Drzewo katalogów nad listą (Commander\LocalPanel|RemotePanel|OtherLocalPanel: DriveView, DriveViewHeight)
  struct PanelTree { bool DriveView = false; int DriveViewHeight = 100; int DriveViewWidth = 100; int ViewStyle = 3; };   // + ViewStyle (dvsReport)
  PanelTree LocalPanelTree, RemotePanelTree, OtherLocalPanelTree;
  // Interfejs (TInterface: 0 Commander, 1 Explorer) i drzewo Explorera po lewej (Interface\Explorer)
  int UiInterface = 0;
  bool ExplorerDriveView = true;
  int ExplorerDriveViewWidth = 180;
  int ExplorerViewStyle = 0;   // ScpExplorer.ViewStyle = dvsIcon
  // Historia pól (Configuration\History\<nazwa>: wartości 0..n), np. "Commands", "LocalCommands"
  QHash<QString, QStringList> History;
  void addToHistory(const QString & name, const QString & value, int max = 30);
  bool PreserveLocalDirectory = false;
  int PathInCaption = 0;               // TPathInCaption: 0 krótka, 1 pełna, 2 bez ścieżki
  bool KeepOpenWhenNoSession = true;
  bool SessionTabCaptionTruncation = true;
  bool DefaultToNewRemoteTab = true;
  int DarkTheme = 2;                   // Motyw: TAutoSwitch 0 ciemny (asOn), 1 jasny (asOff), 2 automatyczny
  bool SessionSilentDisconnect = false;
  bool RefreshRemotePanel = false;
  int RefreshRemotePanelInterval = 60; // sekundy
  // Preferencje > Przeciągnij i upuść, Kolory plików ([Configuration\Interface])
  // TConfiguration::ShowBanner/NeverShowBanner: skrót banera SSH, którego nie pokazywać ("Configuration\\Banners")
  QHash<QString, QString> Banners;
  bool showBanner(const QString & sessionKey, const QString & banner) const;
  void neverShowBanner(const QString & sessionKey, const QString & banner);
  bool DDWarnLackOfTempSpace = true;
  double DDWarnLackOfTempSpaceRatio = 1.1;
  QString DDTemporaryDirectory;        // pusty = katalog tymczasowy systemu (~/.cache/TuxSCP)
  // Preferencje > Miejsce zapisu: katalog tymczasowy (TWinConfiguration::TemporaryDir…)
  bool TemporaryDirectoryAppendSession = false;
  bool TemporaryDirectoryAppendPath = true;
  bool TemporaryDirectoryDeterministic = false;
  bool TemporaryDirectoryCleanup = true;
  bool ConfirmTemporaryDirectoryCleanup = true;
  static QString systemTemporaryDirectory();     // SystemTemporaryDirectory (tu: ~/.cache/TuxSCP)
  QString expandedTemporaryDirectory() const;    // DDTemporaryDirectory albo systemowy
  QString uniqueTemporaryDir() const;            // UniqTempDir(…, "scp"): nowy katalog "scpXXXXX" (utworzony)
  // TemporaryDirectoryForRemoteFiles: katalog kopii plików z remoteDir (edycja); root – do usunięcia po
  // zakończeniu (pusty w trybie deterministycznym); simple – bez sesji/ścieżki (polecenia, przeciąganie)
  QString temporaryDirectoryForRemoteFiles(const QString & remoteDir, const QString & sessionName, bool simple,
                                           QString * root = nullptr) const;
  QStringList findTemporaryFolders() const;      // pozostałe katalogi "scp*" (FindTemporaryFolders)
  QList<FileColor> FileColors;         // "FileColors": CommaText elementów "BBGGRR:maska"
  int FileColorsVersion = 0;           // zwiększany przy każdej zmianie listy (pamięć podręczna kolorów w panelach)
  void setFileColors(const QList<FileColor> & list) { FileColors = list; ++FileColorsVersion; }
  // Preferencje > Sieć: FTP w trybie aktywnym
  QString ExternalIpAddress;        // pusty = adres z systemu
  int LocalPortNumberMin = 0, LocalPortNumberMax = 0;
  int SessionReopenAuto = 5000;
  int SessionReopenTimeout = 0;
  int SessionReopenAutoStall = 60000;
  int SessionReopenAutoIdle = 9000;
  bool SessionReopenAutoIdleOn = true;
  bool SessionReopenAutoInactive = false;
  bool QueueKeepDoneItems = true;
  int QueueKeepDoneItemsFor = 15;   // sekundy, -1 = zawsze
  bool QueueByDefault = false;      // "Przesyłaj domyślnie w tle"
  bool QueueNoConfirmation = true;
  bool QueueParallel = true;          // "Użyj wielu połączeń dla jednego transferu" (DefaultCopyParam.QueueParallel)
  int ParallelTransferThreshold = -1; // KB; pojedynczy plik powyżej – w częściach (≤ 0 = wyłączone)   // okno przy automatycznym wyborze presetu
  // Polecenia własne ([...\Interface\CustomCommands]); domyślne nie są zapisywane
  QList<CustomCommandType> CustomCommandList;
  // Rozszerzenia (TWinConfiguration::ExtensionList): wczytywane z katalogów rozszerzeń przy load()
  QList<Extension> ExtensionList;
  QStringList ExtensionErrors;          // błędy wczytywania (Preferencje > Polecenia)
  QStringList ExtensionsDeleted;        // FExtensionsDeleted: usunięte rozszerzenia wspólne ("commonext\Nazwa")
  QHash<QString, QString> CustomCommandOptions;   // [CustomCommandOptions] "id\opcja" = wartość
  void reloadExtensions();
  bool CustomCommandsDefaults = true;
  QString CopyParamCurrent;               // [Configuration\Interface] – pusty = "Domyślne"
  CopyParam currentCopyParam() const;     // CopyParamPreset[CopyParamCurrent]

  // [Configuration\Interface] (TGUIConfiguration): ostatnie ustawienia okna Synchronize
  int SynchronizeParams = 0x02 | 0x40;   // spDefault = spNoConfirmation | spPreviewChanges
  int SynchronizeMode = 0;               // smRemote
  int SynchronizeOptions = 0x01 | 0x04;
  bool QueueAutoPopup = true;            // pytania transferów w tle od razu (inaczej – "Pokaż pytanie")
  bool WorkspaceConnectAll = false;      // przestrzeń robocza: łączenie wszystkich sesji (inaczej – pierwszej)  // soRecurse | soSynchronizeAsk (Synchronizuj na bieżąco)
  // [Configuration\Interface\Commander]: Compare Directories
  bool CompareByTime = true;
  bool CompareBySize = false;

  // [Configuration\Logging] (TConfiguration: Logging, LogFileName, …)
  bool Logging = false;
  QString LogFileName = QStringLiteral("%TEMP%/!S.log");
  bool LogFileAppend = true;
  bool LogSensitive = false;
  qint64 LogMaxSize = 0;
  int LogMaxCount = 0;
  int LogProtocol = 0;              // -1 ograniczony, 0 normalny, 1 debug 1, 2 debug 2
  bool LogActions = false;
  QString ActionsLogFileName = QStringLiteral("%TEMP%/!S.xml");

  // [Configuration\Security]
  bool UseMasterPassword = false;
  QString MasterPasswordVerifier;   // AES256CreateVerifier (hex)

  qint64 resumeThresholdBytes() const;   // próg .filepart z uwzględnieniem ResumeSupport

  // Hasło główne (tylko w pamięci, do końca działania programu). masterPassword(true) pyta przez
  // MasterPasswordPrompt, gdy jeszcze go nie znamy; pusty wynik = anulowano.
  QString masterPassword(bool ask);
  void setMasterPassword(const QString & password) { FMasterPassword = password; }
  std::function<QString()> MasterPasswordPrompt;
  // Ustawienie/zmiana/usunięcie hasła głównego z przeszyfrowaniem haseł wszystkich stron
  // (TWinConfiguration::ChangeMasterPassword / ClearMasterPassword); errors – strony z błędem
  bool changeMasterPassword(const QString & newPassword, QStringList & errors);

signals:
  void changed();

private:
  Configuration() = default;
  QString FMasterPassword;
};

inline Configuration & config() { return Configuration::instance(); }

// Próg plików tymczasowych .filepart czytany przez wątek SFTP (bez dostępu do całej konfiguracji)
inline std::atomic<qint64> g_ResumeThreshold{100 * 1024};
