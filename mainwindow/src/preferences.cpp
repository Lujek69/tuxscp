// SPDX-License-Identifier: GPL-3.0-or-later
#include "preferences.h"
#include <QTreeWidgetItemIterator>
#include <QFile>
#include "integration.h"
#include <QSystemTrayIcon>
#include <limits>
#include "sessiondata.h"
#include <QFileInfo>
#include <QDir>
#include <QFileDialog>
#include "extensiondialog.h"
#include "msgdlg.h"
#include "passworddialogs.h"
#include "copyparamsframe.h"
#include "config.h"
#include "anchors.h"
#include "dfmform.h"
#include "translator.h"
#include "customcommanddialogs.h"
#include "editorprefsdialog.h"
#include "selectmask.h"
#include "sessioncolor.h"
#include "winlook.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QStringConverter>
#include <QApplication>
#include <QMenu>
#include <QColorDialog>
#include <QFontDatabase>
#include <QFontDialog>
#include <QFontInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QTabWidget>
#include <QTreeWidget>

template<class T>
T * PreferencesDialog::c(const char * name) const
{
  T * w = findChild<T *>(QString::fromLatin1(name));
  Q_ASSERT_X(w, "PreferencesDialog", name);
  return w;
}

// SizeToStr / TryStrToSize (WinSCP): rozmiary jak "100M", "1G"; przyjmowane także "10 MB", "512K", "1024"
static QString sizeToStr(qint64 size)
{
  static const char units[] = {'K', 'M', 'G', 'T'};
  QString unit;
  for (char u : units)
  {
    if (size == 0 || size % 1024 != 0)
      break;
    size /= 1024;
    unit = QString(QChar(u));
  }
  return QString::number(size) + unit;
}

static bool strToSize(QString text, qint64 & size)
{
  text = text.trimmed().toUpper();
  if (text.endsWith('B'))
    text.chop(1);
  text = text.trimmed();
  qint64 mul = 1;
  if (!text.isEmpty())
  {
    const int k = int(QString("KMGT").indexOf(text.back()));
    if (k >= 0)
    {
      for (int n = 0; n <= k; ++n)
        mul *= 1024;
      text.chop(1);
    }
  }
  bool ok = false;
  const double v = text.trimmed().replace(',', '.').toDouble(&ok);
  if (!ok || v < 0)
    return false;
  size = qint64(v * double(mul));
  return true;
}

PreferencesDialog::PreferencesDialog(QWidget * parent, const QString & startSheet) : QDialog(parent)
{
  DfmForm::build(this, ":/forms/Preferences.json");
  if (auto * components = findChild<QWidget *>("ComponentsPanel"))
    components->hide();   // informacja o komponentach (PuTTY, .NET) – nie dotyczy Linuksa
  // HideComponentsPanel: okno niższe o wysokość panelu, a kontrolki zakotwiczone do dołu
  // (przyciski) i panel główny zostają na swoich miejscach – rozmiar projektowy maleje o 50 px
  for (QObject * o : children())
    if (auto * host = dynamic_cast<AnchorHost *>(o))
      host->setDesignSize(host->designSize() - QSize(0, 50));
  resize(width(), height() - 50);

  FSupported = {
    // Opcje dopięte: Środowisko, Panele, Commander, Explorer, Edytor, Kolejka, Okno, Bezpieczeństwo,
    // Aplikacje, Sieć, Zdalny, Transfer
    "SynchronizeSummaryCheck", "DDTransferConfirmationCheck2", "ConfirmExitOnCompletionCheck",
    "ConfirmCommandSessionCheck", "BalloonNotificationsCheck", "DefaultDirIsHomeCheck", "PreservePanelStateCheck",
    "PanelSearchCombo", "NortonLikeModeCombo", "TreeOnLeftCheck", "ExplorerKeyboardShortcutsCombo",
    "ShowFullAddressCheck", "EditorCheckNotModifiedCheck", "EnableQueueByDefaultCheck", "CopyParamAutoSelectNoticeCheck",
    "MinimizeToTrayCheck", "ExternalSessionInExistingInstanceCheck", "AutoSaveWorkspaceCheck", "AutoWorkspaceCombo",
    "AutoSaveWorkspacePasswordsCheck", "SessionRememberPasswordCheck", "PuttyPathEdit", "PuttyPathBrowseButton",
    "AutoOpenInPuttyCheck", "TryFtpWhenSshFailsCheck", "ShowInaccesibleDirectoriesCheck", "PuttyPasswordCheck2",
    "QueueAutoPopupCheck", "WorkspaceConnectAllCheck",
    "DesktopIconButton", "RegisterAsUrlHandlersButton", "AddSearchPathButton",
    "CustomIniFileStorageButton", "CustomIniFileStorageEdit",
    "CommanderInterfaceButton2", "ExplorerInterfaceButton2",
    "ConfirmOverwritingCheck", "ConfirmDeletingCheck", "ConfirmRecyclingCheck",
    "ShowHiddenFilesCheck", "RenameWholeNameCheck", "FullRowSelectCheck", "FormatSizeBytesCombo",
    "NaturalOrderNumericalSortingCheck", "AlwaysSortDirectoriesByNameCheck",
    "DeleteToRecycleBinCheck", "AutoReadDirectoryAfterOpCheck",
    "EditorWordWrapCheck", "EditorTabSizeEdit", "EditorFontButton", "EditorWarnLargeFileCheck",
    "EditorLargeFileSizeEdit", "EditorEncodingCombo", "EditorFontColorButton", "EditorBackgroundColorButton",
    "QueueViewShowButton", "QueueViewHideWhenEmptyButton", "QueueViewHideButton",
    "ResumeOnButton", "ResumeSmartButton", "ResumeOffButton", "ResumeThresholdEdit",
    "OKButton", "CloseButton", "LanguagesView",
    "UseMasterPasswordCheck", "SetMasterPasswordButton",
    "EnableLoggingCheck", "LogProtocolCombo2", "LogFileNameEdit3", "LogFileAppendButton", "LogFileOverwriteButton",
    "LogSensitiveCheck", "LogMaxSizeCheck", "LogMaxSizeCombo", "LogMaxSizeCountCheck", "LogMaxSizeCountEdit",
    "EnableActionsLoggingCheck", "ActionsLogFileNameEdit",
    "CopyParamListView", "AddCopyParamButton", "RemoveCopyParamButton", "UpCopyParamButton", "DownCopyParamButton",
    "EditCopyParamButton", "DuplicateCopyParamButton",
    "CustomCommandsView", "AddCommandButton", "RemoveCommandButton", "UpCommandButton", "DownCommandButton",
    "EditCommandButton", "ConfigureCommandButton",
    "SessionReopenAutoCheck", "SessionReopenAutoEdit", "SessionReopenTimeoutEdit", "SessionReopenAutoIdleCheck",
    "SessionReopenAutoIdleEdit", "SessionReopenAutoInactiveCheck", "SessionReopenAutoStallCheck",
    "SessionReopenAutoStallEdit",
    "RetrieveExternalIpAddressButton", "CustomExternalIpAddressButton", "CustomExternalIpAddressEdit",
    "LocalPortNumberCheck", "LocalPortNumberMinEdit", "LocalPortNumberMaxEdit",
    "ConfirmClosingSessionCheck2", "ConfirmTransferringCheck", "ContinueOnErrorCheck", "ConfirmResumeCheck",
    "BeepOnFinishCheck", "BeepOnFinishAfterEdit", "FlashTaskbarCheck",
    "DoubleClickActionCombo", "CopyOnDoubleClickConfirmationCheck", "PanelFontCheck", "PanelFontButton",
    "SwappedPanelsCheck", "UseLocationProfilesCheck", "CompareByTimeCheck", "CompareBySizeCheck",
    "PathInCaptionFullButton", "PathInCaptionShortButton", "PathInCaptionNoneButton", "KeepOpenWhenNoSessionCheck",
    "ShowLoginWhenNoSessionCheck", "SessionTabCaptionTruncationCheck", "SessionSilentDisconnectCheck",
    "RefreshRemotePanelCheck", "RefreshRemotePanelIntervalEdit", "PreserveLocalDirectoryCheck",
    "QueueTransferLimitEdit", "QueueKeepDoneItemsForCombo", "QueueCheck", "QueueNoConfirmationCheck",
    "QueueParallelCheck", "ParallelTransferCheck", "ParallelTransferThresholdCombo",
    "EditorListView3", "AddEditorButton", "EditEditorButton", "UpEditorButton", "DownEditorButton", "RemoveEditorButton",
    "DDFakeFileDisabledButton", "DDWarnLackOfTempSpaceCheck", "ThemeCombo",
    // Miejsce zapisu: katalog tymczasowy
    "AutomaticIniFileStorageButton", "DDSystemTemporaryDirectoryButton", "DDCustomTemporaryDirectoryButton",
    "DDTemporaryDirectoryEdit", "TemporaryDirectoryCleanupCheck", "ConfirmTemporaryDirectoryCleanupCheck",
    "TemporaryDirectoryAppendSessionCheck", "TemporaryDirectoryAppendPathCheck", "TemporaryDirectoryDeterministicCheck",
    "FileColorsView", "AddFileColorButton", "EditFileColorButton", "RemoveFileColorButton", "UpFileColorButton",
    "DownFileColorButton",
  };

  buildNavigation();
  loadConfiguration();
  // Hasło główne działa od razu (jak w WinSCP – poza OK/Anuluj okna Preferencji)
  connect(c<QCheckBox>("UseMasterPasswordCheck"), &QCheckBox::clicked, this, [this](bool on) {
    PasswordDialogs::useMasterPassword(this, on);
    c<QCheckBox>("UseMasterPasswordCheck")->setChecked(config().UseMasterPassword);
    updateControls();
  });
  connect(c<QPushButton>("SetMasterPasswordButton"), &QPushButton::clicked, this, [this] {
    PasswordDialogs::setMasterPassword(this);
  });
  for (const char * name : {"EnableLoggingCheck", "LogMaxSizeCheck", "LogMaxSizeCountCheck", "EnableActionsLoggingCheck",
                            "QueueParallelCheck", "ParallelTransferCheck"})
    connect(c<QCheckBox>(name), &QCheckBox::toggled, this, &PreferencesDialog::updateControls);
  connect(c<QComboBox>("LogProtocolCombo2"), &QComboBox::currentIndexChanged, this, &PreferencesDialog::updateControls);
  // Strona Transfer (presety ustawień transferu)
  auto * cpList = c<QTreeWidget>("CopyParamListView");
  connect(cpList, &QTreeWidget::currentItemChanged, this, &PreferencesDialog::updateControls);
  connect(cpList, &QTreeWidget::itemDoubleClicked, this, [this] { addEditCopyParam(CopyParamPresetDialog::Edit); });
  connect(c<QPushButton>("AddCopyParamButton"), &QPushButton::clicked, this, [this] { addEditCopyParam(CopyParamPresetDialog::Add); });
  connect(c<QPushButton>("EditCopyParamButton"), &QPushButton::clicked, this, [this] { addEditCopyParam(CopyParamPresetDialog::Edit); });
  connect(c<QPushButton>("DuplicateCopyParamButton"), &QPushButton::clicked, this, [this] { addEditCopyParam(CopyParamPresetDialog::Duplicate); });
  connect(c<QPushButton>("RemoveCopyParamButton"), &QPushButton::clicked, this, [this, cpList] {
    const int i = cpList->indexOfTopLevelItem(cpList->currentItem());
    if (i < 1) return;
    FCopyParamList.removeAt(i - 1);
    FCopyParamListDefaults = false;
    updateCopyParamList(i);
    updateControls();
  });
  for (const char * name : {"UpCopyParamButton", "DownCopyParamButton"})
    connect(c<QPushButton>(name), &QPushButton::clicked, this, [this, cpList, up = qstrcmp(name, "UpCopyParamButton") == 0] {
      const int i = cpList->indexOfTopLevelItem(cpList->currentItem());
      const int j = up ? i - 1 : i + 1;
      if (i < 1 || j < 1 || j > FCopyParamList.size()) return;
      FCopyParamList.swapItemsAt(i - 1, j - 1);
      FCopyParamListDefaults = false;
      updateCopyParamList(j);
      updateControls();
    });
  // Strona Edytory (TPreferencesDialog: AddEditEditor, UpdateEditorListView)
  auto * edView = c<QTreeWidget>("EditorListView3");
  connect(edView, &QTreeWidget::currentItemChanged, this, &PreferencesDialog::updateControls);
  connect(edView, &QTreeWidget::itemDoubleClicked, this, [this] { addEditEditor(false); });
  connect(c<QPushButton>("AddEditorButton"), &QPushButton::clicked, this, [this] { addEditEditor(true); });
  connect(c<QPushButton>("EditEditorButton"), &QPushButton::clicked, this, [this] { addEditEditor(false); });
  connect(c<QPushButton>("RemoveEditorButton"), &QPushButton::clicked, this, [this, edView] {
    const int i = edView->indexOfTopLevelItem(edView->currentItem());
    if (i < 0) return;
    FEditorList.removeAt(i);
    updateEditorList(i);
    updateControls();
  });
  for (const char * name : {"UpEditorButton", "DownEditorButton"})
    connect(c<QPushButton>(name), &QPushButton::clicked, this, [this, edView, up = qstrcmp(name, "UpEditorButton") == 0] {
      const int i = edView->indexOfTopLevelItem(edView->currentItem());
      const int j = up ? i - 1 : i + 1;
      if (i < 0 || j < 0 || j >= FEditorList.size()) return;
      FEditorList.swapItemsAt(i, j);
      updateEditorList(j);
      updateControls();
    });
  // Strona Kolory plików (TPreferencesDialog: AddEditFileColor, FileColorMove)
  auto * fcView = c<QTreeWidget>("FileColorsView");
  connect(fcView, &QTreeWidget::currentItemChanged, this, &PreferencesDialog::updateControls);
  connect(fcView, &QTreeWidget::itemDoubleClicked, this, [this] { addEditFileColor(false); });
  connect(c<QPushButton>("AddFileColorButton"), &QPushButton::clicked, this, [this] { addEditFileColor(true); });
  connect(c<QPushButton>("EditFileColorButton"), &QPushButton::clicked, this, [this] { addEditFileColor(false); });
  connect(c<QPushButton>("RemoveFileColorButton"), &QPushButton::clicked, this, [this, fcView] {
    const int i = fcView->indexOfTopLevelItem(fcView->currentItem());
    if (i < 0) return;
    FFileColors.removeAt(i);
    updateFileColorsView(i);
    updateControls();
  });
  for (const char * name : {"UpFileColorButton", "DownFileColorButton"})
    connect(c<QPushButton>(name), &QPushButton::clicked, this, [this, fcView, up = qstrcmp(name, "UpFileColorButton") == 0] {
      const int i = fcView->indexOfTopLevelItem(fcView->currentItem());
      const int j = up ? i - 1 : i + 1;
      if (i < 0 || j < 0 || j >= FFileColors.size()) return;
      FFileColors.swapItemsAt(i, j);
      updateFileColorsView(j);
      updateControls();
    });
  // Strona Przeciągnij i upuść: rozszerzenia powłoki (fałszywy plik) w Linuksie nie ma –
  // zawsze pobieranie przez katalog tymczasowy (TPreferencesDialog::UpdateControls przy DragExtStatus)
  {
    auto * status = c<QLabel>("DragExtStatusLabel");
    status->setText(tr("Shell extension is not installed."));
    status->setFixedWidth(status->parentWidget()->width() - status->x() - 8);   // AutoSize
    c<QPlainTextEdit>("DDDrivesMemo")->clear();
    for (const char * n : {"DragExtStatusLabel", "DDFakeFileEnabledLabel", "DDDrivesLabel", "DDDrivesMemo"})
      c<QWidget>(n)->setEnabled(false);
  }
  // Strona Polecenia (TPreferencesDialog: AddCommandButtonClick, RemoveCommandButtonClick, ...)
  auto * ccView = c<QTreeWidget>("CustomCommandsView");
  // Rozszerzenia (pozycje za poleceniami własnymi): Konfiguruj (opcje -config), Dodaj > Dodaj rozszerzenie
  connect(c<QPushButton>("ConfigureCommandButton"), &QPushButton::clicked, this, [this, ccView] {
    const int i = ccView->indexOfTopLevelItem(ccView->currentItem()) - int(FCustomCommands.size());
    if (i >= 0 && i < config().ExtensionList.size())
      ExtensionDialog::execute(this, config().ExtensionList[i], ExtensionOption::Config, QString());
  });
  {
    auto * addMenu = new QMenu(this);   // AddCommandMenu
    connect(addMenu->addAction(tr("Add &Custom Command...")), &QAction::triggered, this, [this] { addEditCommand(true); });
    connect(addMenu->addAction(tr("Add &Extension...")), &QAction::triggered, this, [this] { addExtension(); });
    c<QPushButton>("AddCommandButton")->setMenu(addMenu);
  }
  connect(ccView, &QTreeWidget::currentItemChanged, this, &PreferencesDialog::updateControls);
  connect(ccView, &QTreeWidget::itemDoubleClicked, this, [this] { addEditCommand(false); });
  connect(c<QPushButton>("EditCommandButton"), &QPushButton::clicked, this, [this] { addEditCommand(false); });
  connect(c<QPushButton>("RemoveCommandButton"), &QPushButton::clicked, this, [this, ccView] {
    const int i = ccView->indexOfTopLevelItem(ccView->currentItem());
    if (i < 0) return;
    if (i >= FCustomCommands.size())
    {
      removeExtension(i - int(FCustomCommands.size()));
      return;
    }
    FCustomCommands.removeAt(i);
    FCustomCommandsDefaults = false;
    updateCustomCommandsView(i);
    updateControls();
  });
  for (const char * name : {"UpCommandButton", "DownCommandButton"})
    connect(c<QPushButton>(name), &QPushButton::clicked, this, [this, ccView, up = qstrcmp(name, "UpCommandButton") == 0] {
      const int i = ccView->indexOfTopLevelItem(ccView->currentItem());
      const int j = up ? i - 1 : i + 1;
      if (i < 0 || j < 0 || j >= FCustomCommands.size()) return;
      FCustomCommands.swapItemsAt(i, j);
      FCustomCommandsDefaults = false;
      updateCustomCommandsView(j);
      updateControls();
    });
  disableUnsupported();
  updateControls();

  for (const char * r : {"ResumeOnButton", "ResumeSmartButton", "ResumeOffButton"})
    connect(c<QRadioButton>(r), &QRadioButton::toggled, this, &PreferencesDialog::updateControls);
  connect(c<QCheckBox>("EditorWarnLargeFileCheck"), &QCheckBox::toggled, this, &PreferencesDialog::updateControls);
  // Kolor tekstu i tła edytora: menu "Domyślny", paleta, "Więcej kolorów..." (CreateColorPopupMenu)
  for (const char * name : {"EditorFontColorButton", "EditorBackgroundColorButton"})
    connect(c<QPushButton>(name), &QPushButton::clicked, this, [this, font = qstrcmp(name, "EditorFontColorButton") == 0, name] {
      int & color = font ? FEditorFontColor : FEditorBackgroundColor;
      auto * b = c<QPushButton>(name);
      QMenu * menu = SessionColor::createMenu(this, color, [this, &color](int value) {
        color = value;
        updateEditorFontLabel();
      }, false);
      menu->exec(b->mapToGlobal(QPoint(0, b->height())));
      menu->deleteLater();
    });
  // Czcionka paneli (PanelFontButton): okno wyboru czcionki, próbka obok
  connect(c<QPushButton>("PanelFontButton"), &QPushButton::clicked, this, [this] {
    bool ok = false;
    QFont f = FPanelFont.isEmpty() ? QApplication::font() : QFont(FPanelFont, FPanelFontSize);
    f = QFontDialog::getFont(&ok, f, this, tr("Font"));
    if (ok)
    {
      FPanelFont = f.family();
      FPanelFontSize = f.pointSize();
      updatePanelFontLabel();
    }
  });
  connect(c<QPushButton>("EditorFontButton"), &QPushButton::clicked, this, [this] {
    bool ok = false;
    QFont f(FEditorFont.isEmpty() ? QFontDatabase::systemFont(QFontDatabase::FixedFont).family() : FEditorFont,
            FEditorFontSize);
    f = QFontDialog::getFont(&ok, f, this, tr("Font"), QFontDialog::MonospacedFonts);
    if (ok)
    {
      FEditorFont = f.family();
      FEditorFontSize = f.pointSize();
      updateEditorFontLabel();
    }
  });

  // Strona startowa (np. "EditorInternalSheet" z menu edytora)
  auto * pages = c<QTabWidget>("PageControl");
  auto * tree = c<QTreeWidget>("NavigationTree");
  const QString sheet = startSheet.isEmpty() ? QStringLiteral("PreferencesSheet") : startSheet;
  for (QTreeWidgetItemIterator it(tree); *it; ++it)
    if ((*it)->data(0, Qt::UserRole).value<QWidget *>() == findChild<QWidget *>(sheet))
      tree->setCurrentItem(*it);
  Q_UNUSED(pages);
}

// NavigationTree: węzły z Items.NodeData; SelectedIndex węzła = Tag strony; tekst = podpis strony
void PreferencesDialog::buildNavigation()
{
  auto * tree = c<QTreeWidget>("NavigationTree");
  auto * pages = c<QTabWidget>("PageControl");
  QHash<int, QWidget *> byTag;
  for (int i = 0; i < pages->count(); ++i)
    byTag.insert(pages->widget(i)->property("dfmTag").toInt(), pages->widget(i));

  std::function<void(const QJsonArray &, QTreeWidgetItem *)> add = [&](const QJsonArray & nodes, QTreeWidgetItem * parent) {
    for (const auto & v : nodes)
    {
      const QJsonObject n = v.toObject();
      QWidget * page = byTag.value(n["tag"].toInt());
      const int index = pages->indexOf(page);
      auto * item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree);
      // "D&rag && drop" -> "Drag & drop"
      QString text = index >= 0 ? pages->tabText(index) : DfmForm::caption(n["text"].toString());
      text.replace("&&", QChar(0xE000)).replace(QRegularExpression("&(?=\\S)"), QString()).replace(QChar(0xE000), "&");
      item->setText(0, text);
      item->setData(0, Qt::UserRole, QVariant::fromValue(page));
      add(n["children"].toArray(), item);
    }
  };
  add(DfmForm::treeNodes(this, "NavigationTree"), nullptr);
  // Aktualizacje: TuxSCP nie ma serwera aktualizacji (paczki z dystrybucji / AppImage) – strona ukryta,
  // jak w wydaniach WinSCP bez automatycznych aktualizacji
  for (QTreeWidgetItemIterator it(tree); *it; ++it)
    if (auto * page = (*it)->data(0, Qt::UserRole).value<QWidget *>(); page && page->objectName() == "UpdatesSheet")
    {
      delete *it;
      break;
    }
  tree->expandAll();
  connect(tree, &QTreeWidget::currentItemChanged, this, [pages](QTreeWidgetItem * item) {
    if (item)
      if (auto * page = item->data(0, Qt::UserRole).value<QWidget *>())
        pages->setCurrentWidget(page);
  });
}

void PreferencesDialog::loadConfiguration()
{
  const Configuration & cfg = config();
  c<QCheckBox>("ConfirmOverwritingCheck")->setChecked(cfg.ConfirmOverwriting);
  c<QCheckBox>("ConfirmDeletingCheck")->setChecked(cfg.ConfirmDeleting);
  c<QCheckBox>("ConfirmRecyclingCheck")->setChecked(cfg.ConfirmRecycling);
  c<QCheckBox>("ShowHiddenFilesCheck")->setChecked(cfg.ShowHiddenFiles);
  c<QCheckBox>("RenameWholeNameCheck")->setChecked(cfg.RenameWholeName);
  c<QCheckBox>("FullRowSelectCheck")->setChecked(cfg.FullRowSelect);
  c<QComboBox>("FormatSizeBytesCombo")->setCurrentIndex(cfg.FormatSizeBytes);
  c<QCheckBox>("NaturalOrderNumericalSortingCheck")->setChecked(cfg.NaturalOrderNumericalSorting);
  c<QCheckBox>("AlwaysSortDirectoriesByNameCheck")->setChecked(cfg.AlwaysSortDirectoriesByName);
  c<QCheckBox>("DeleteToRecycleBinCheck")->setChecked(cfg.DeleteToRecycleBin);
  c<QCheckBox>("AutoReadDirectoryAfterOpCheck")->setChecked(cfg.AutoReadDirectoryAfterOp);
  c<QCheckBox>("EditorWordWrapCheck")->setChecked(cfg.EditorWordWrap);
  c<QSpinBox>("EditorTabSizeEdit")->setValue(cfg.EditorTabSize);
  c<QCheckBox>("EditorWarnLargeFileCheck")->setChecked(cfg.EditorWarnLargeFile);
  c<QSpinBox>("EditorLargeFileSizeEdit")->setValue(cfg.EditorLargeFileSize);
  FEditorFont = cfg.EditorFontName;
  FEditorFontSize = cfg.EditorFontSize;
  FEditorFontColor = cfg.EditorFontColor;
  FEditorBackgroundColor = cfg.EditorBackgroundColor;
  {
    // EditorEncodingCombo: DefaultEncodingName() i UTF-8
    auto * enc = c<QComboBox>("EditorEncodingCombo");
    enc->clear();
    enc->addItem(tr("Default (%1)").arg(QString(QStringConverter::nameForEncoding(QStringConverter::System))));
    enc->addItem(tr("UTF-8"));
    enc->setCurrentIndex(cfg.EditorEncoding == 65001 ? 1 : 0);
  }
  updateEditorFontLabel();
  // W tle: liczba transferów, czas pokazywania zakończonych (Nigdy, 15 s, 1 min, 15 min, 1 h, Zawsze)
  c<QSpinBox>("QueueTransferLimitEdit")->setRange(1, 9);
  c<QSpinBox>("QueueTransferLimitEdit")->setValue(cfg.QueueTransfersLimit);
  {
    static const int keep[] = {0, 15, 60, 900, 3600, -1};
    const int value = cfg.QueueKeepDoneItems ? cfg.QueueKeepDoneItemsFor : 0;
    int index = 0;
    for (int k = 0; k < 6; ++k)
      if (keep[k] == value) index = k;
    c<QComboBox>("QueueKeepDoneItemsForCombo")->setCurrentIndex(index);
  }
  c<QCheckBox>("QueueCheck")->setChecked(cfg.QueueByDefault);
  // Środowisko: potwierdzenia i powiadomienia
  c<QCheckBox>("ConfirmClosingSessionCheck2")->setChecked(cfg.ConfirmClosingSession);
  c<QCheckBox>("ConfirmTransferringCheck")->setChecked(cfg.ConfirmTransferring);
  c<QCheckBox>("ContinueOnErrorCheck")->setChecked(cfg.ContinueOnError);
  c<QCheckBox>("ConfirmResumeCheck")->setChecked(cfg.ConfirmResume);
  c<QCheckBox>("BeepOnFinishCheck")->setChecked(cfg.BeepOnFinish);
  c<QSpinBox>("BeepOnFinishAfterEdit")->setValue(cfg.BeepOnFinishAfter);
  c<QCheckBox>("FlashTaskbarCheck")->setChecked(cfg.FlashTaskbar);
  // Panele: podwójne kliknięcie, czcionka
  c<QComboBox>("DoubleClickActionCombo")->setCurrentIndex(qBound(0, cfg.DoubleClickAction, 2));
  c<QCheckBox>("CopyOnDoubleClickConfirmationCheck")->setChecked(cfg.CopyOnDoubleClickConfirmation);
  FPanelFont = cfg.PanelFontName;
  FPanelFontSize = cfg.PanelFontSize > 0 ? cfg.PanelFontSize : QApplication::font().pointSize();
  c<QCheckBox>("PanelFontCheck")->setChecked(!cfg.PanelFontName.isEmpty());
  // Commander
  c<QCheckBox>("SwappedPanelsCheck")->setChecked(cfg.SwappedPanels);
  c<QCheckBox>("UseLocationProfilesCheck")->setChecked(cfg.UseLocationProfiles);
  c<QCheckBox>("CompareByTimeCheck")->setChecked(cfg.CompareByTime);
  c<QCheckBox>("CompareBySizeCheck")->setChecked(cfg.CompareBySize);
  // Okno
  (cfg.PathInCaption == 1 ? c<QRadioButton>("PathInCaptionFullButton")
   : cfg.PathInCaption == 2 ? c<QRadioButton>("PathInCaptionNoneButton") : c<QRadioButton>("PathInCaptionShortButton"))->setChecked(true);
  c<QCheckBox>("KeepOpenWhenNoSessionCheck")->setChecked(cfg.KeepOpenWhenNoSession);
  c<QCheckBox>("ShowLoginWhenNoSessionCheck")->setChecked(cfg.ShowLoginWhenNoSession);
  c<QCheckBox>("SessionTabCaptionTruncationCheck")->setChecked(cfg.SessionTabCaptionTruncation);
  c<QCheckBox>("SessionSilentDisconnectCheck")->setChecked(cfg.SessionSilentDisconnect);
  // Panel zdalny i lokalny
  c<QCheckBox>("RefreshRemotePanelCheck")->setChecked(cfg.RefreshRemotePanel);
  c<QSpinBox>("RefreshRemotePanelIntervalEdit")->setValue(cfg.RefreshRemotePanelInterval);
  c<QCheckBox>("PreserveLocalDirectoryCheck")->setChecked(cfg.PreserveLocalDirectory);
  for (const char * n : {"BeepOnFinishCheck", "PanelFontCheck", "RefreshRemotePanelCheck"})
    connect(c<QAbstractButton>(n), &QAbstractButton::toggled, this, &PreferencesDialog::updateControls, Qt::UniqueConnection);
  connect(c<QComboBox>("DoubleClickActionCombo"), &QComboBox::currentIndexChanged, this, &PreferencesDialog::updateControls,
          Qt::UniqueConnection);
  updatePanelFontLabel();
  // Sieć: FTP aktywny
  (cfg.ExternalIpAddress.isEmpty() ? c<QRadioButton>("RetrieveExternalIpAddressButton")
                                   : c<QRadioButton>("CustomExternalIpAddressButton"))->setChecked(true);
  c<QLineEdit>("CustomExternalIpAddressEdit")->setText(cfg.ExternalIpAddress);
  c<QCheckBox>("LocalPortNumberCheck")->setChecked(cfg.LocalPortNumberMin > 0);
  for (const char * n : {"LocalPortNumberMinEdit", "LocalPortNumberMaxEdit"})
    c<QSpinBox>(n)->setRange(1024, 65535);
  c<QSpinBox>("LocalPortNumberMinEdit")->setValue(cfg.LocalPortNumberMin > 0 ? cfg.LocalPortNumberMin : 1024);
  c<QSpinBox>("LocalPortNumberMaxEdit")->setValue(cfg.LocalPortNumberMax > 0 ? cfg.LocalPortNumberMax : 65535);
  for (const char * n : {"CustomExternalIpAddressButton", "LocalPortNumberCheck"})
    connect(c<QAbstractButton>(n), &QAbstractButton::toggled, this, &PreferencesDialog::updateControls, Qt::UniqueConnection);
  // Wytrwałość (TPreferencesDialog::LoadConfiguration: wartości w sekundach)
  c<QCheckBox>("SessionReopenAutoCheck")->setChecked(cfg.SessionReopenAuto > 0);
  c<QSpinBox>("SessionReopenAutoEdit")->setValue(cfg.SessionReopenAuto > 0 ? cfg.SessionReopenAuto / 1000 : 5);
  c<QCheckBox>("SessionReopenAutoIdleCheck")->setChecked(cfg.SessionReopenAutoIdleOn && cfg.SessionReopenAutoIdle > 0);
  c<QCheckBox>("SessionReopenAutoInactiveCheck")->setChecked(cfg.SessionReopenAutoInactive);
  c<QSpinBox>("SessionReopenAutoIdleEdit")->setValue((cfg.SessionReopenAutoIdle > 0 ? cfg.SessionReopenAutoIdle : 9000) / 1000);
  c<QSpinBox>("SessionReopenAutoStallEdit")->setValue(cfg.SessionReopenAutoStall > 0 ? cfg.SessionReopenAutoStall / 1000 : 60);
  c<QCheckBox>("SessionReopenAutoStallCheck")->setChecked(cfg.SessionReopenAutoStall > 0);
  c<QSpinBox>("SessionReopenTimeoutEdit")->setSpecialValueText(tr("Unlimited"));   // PREFERENCES_RECONNECT_TIMEOUT_UNLIMITED
  c<QSpinBox>("SessionReopenTimeoutEdit")->setValue(cfg.SessionReopenTimeout / 1000);
  for (const char * n : {"SessionReopenAutoCheck", "SessionReopenAutoIdleCheck", "SessionReopenAutoInactiveCheck",
                         "SessionReopenAutoStallCheck"})
    connect(c<QCheckBox>(n), &QCheckBox::toggled, this, &PreferencesDialog::updateControls, Qt::UniqueConnection);
  c<QCheckBox>("QueueNoConfirmationCheck")->setChecked(cfg.QueueNoConfirmation);
  // Wiele połączeń: dla jednego transferu (QueueParallel) i dla plików powyżej progu (ParallelTransferThreshold, KB)
  c<QCheckBox>("QueueParallelCheck")->setChecked(cfg.QueueParallel);
  c<QCheckBox>("ParallelTransferCheck")->setChecked(cfg.ParallelTransferThreshold > 0);
  c<QComboBox>("ParallelTransferThresholdCombo")->setEditText(
    sizeToStr(cfg.ParallelTransferThreshold > 0 ? qint64(cfg.ParallelTransferThreshold) * 1024 : 100 * 1024 * 1024));
  c<QRadioButton>("QueueViewShowButton")->setChecked(cfg.QueueViewShow == 0);
  c<QRadioButton>("QueueViewHideWhenEmptyButton")->setChecked(cfg.QueueViewShow == 1);
  c<QRadioButton>("QueueViewHideButton")->setChecked(cfg.QueueViewShow == 2);
  c<QRadioButton>("ResumeOnButton")->setChecked(cfg.DefaultCopyParam.ResumeSupport == 0);
  c<QRadioButton>("ResumeSmartButton")->setChecked(cfg.DefaultCopyParam.ResumeSupport == 1);
  c<QRadioButton>("ResumeOffButton")->setChecked(cfg.DefaultCopyParam.ResumeSupport == 2);
  c<QSpinBox>("ResumeThresholdEdit")->setValue(int(cfg.DefaultCopyParam.ResumeThreshold / 1024));
  c<QCheckBox>("UseMasterPasswordCheck")->setChecked(cfg.UseMasterPassword);
  // Dziennik (TPreferencesDialog::LoadConfiguration, BelowNormalLogLevels = 1)
  c<QCheckBox>("EnableLoggingCheck")->setChecked(cfg.Logging);
  c<QComboBox>("LogProtocolCombo2")->setCurrentIndex(qBound(0, cfg.LogProtocol + 1, 3));
  c<BrowseEdit>("LogFileNameEdit3")->setText(cfg.LogFileName.isEmpty() ? QStringLiteral("%TEMP%/!S.log") : cfg.LogFileName);
  (cfg.LogFileAppend ? c<QRadioButton>("LogFileAppendButton") : c<QRadioButton>("LogFileOverwriteButton"))->setChecked(true);
  c<QCheckBox>("LogMaxSizeCheck")->setChecked(cfg.LogMaxSize > 0);
  {
    const qint64 size = cfg.LogMaxSize > 0 ? cfg.LogMaxSize : 1024 * 1024;   // SizeToStr
    c<QComboBox>("LogMaxSizeCombo")->setEditText(size % (1LL << 30) == 0 ? QString("%1G").arg(size >> 30)
                                                 : size % (1 << 20) == 0 ? QString("%1M").arg(size >> 20)
                                                 : size % 1024 == 0 ? QString("%1K").arg(size >> 10) : QString::number(size));
  }
  c<QCheckBox>("LogMaxSizeCountCheck")->setChecked(cfg.LogMaxCount > 0);
  c<QSpinBox>("LogMaxSizeCountEdit")->setValue(cfg.LogMaxCount > 0 ? cfg.LogMaxCount : 5);
  c<QCheckBox>("LogSensitiveCheck")->setChecked(cfg.LogSensitive);
  c<QCheckBox>("EnableActionsLoggingCheck")->setChecked(cfg.LogActions);
  c<BrowseEdit>("ActionsLogFileNameEdit")->setText(cfg.ActionsLogFileName);
  FCopyParams = cfg.DefaultCopyParam;
  FCopyParamList = cfg.CopyParamList;
  FCopyParamListDefaults = cfg.CopyParamListDefaults;
  updateCopyParamList(0);
  FEditorList = cfg.EditorList;
  updateEditorList(0);
  FCustomCommands = cfg.CustomCommandList;
  FCustomCommandsDefaults = cfg.CustomCommandsDefaults;
  updateCustomCommandsView(0);
  FFileColors = cfg.FileColors;
  updateFileColorsView(0);
  c<QRadioButton>("DDFakeFileDisabledButton")->setChecked(true);
  c<QCheckBox>("DDWarnLackOfTempSpaceCheck")->setChecked(cfg.DDWarnLackOfTempSpace);
  // --- Opcje dopięte (TPreferencesDialog::LoadConfiguration) ---
  for (const auto & [name, value] : std::initializer_list<std::pair<const char *, bool>>{
         {"SynchronizeSummaryCheck", cfg.SynchronizeSummary}, {"ConfirmExitOnCompletionCheck", cfg.ConfirmExitOnCompletion},
         {"ConfirmCommandSessionCheck", cfg.ConfirmCommandSession}, {"BalloonNotificationsCheck", cfg.BalloonNotifications},
         {"DefaultDirIsHomeCheck", cfg.DefaultDirIsHome}, {"PreservePanelStateCheck", cfg.PreservePanelState},
         {"TreeOnLeftCheck", cfg.TreeOnLeft}, {"ShowFullAddressCheck", cfg.ShowFullAddress},
         {"EditorCheckNotModifiedCheck", cfg.EditorCheckNotModified}, {"EnableQueueByDefaultCheck", cfg.EnableQueueByDefault},
         {"CopyParamAutoSelectNoticeCheck", cfg.CopyParamAutoSelectNotice}, {"MinimizeToTrayCheck", cfg.MinimizeToTray},
         {"ExternalSessionInExistingInstanceCheck", cfg.ExternalSessionInExistingInstance},
         {"AutoSaveWorkspaceCheck", cfg.AutoSaveWorkspace}, {"AutoSaveWorkspacePasswordsCheck", cfg.AutoSaveWorkspacePasswords},
         {"SessionRememberPasswordCheck", cfg.SessionRememberPassword}, {"AutoOpenInPuttyCheck", cfg.AutoOpenInPutty},
         {"PuttyPasswordCheck2", cfg.PuttyPassword}, {"QueueAutoPopupCheck", cfg.QueueAutoPopup},
         {"WorkspaceConnectAllCheck", cfg.WorkspaceConnectAll},
         {"TryFtpWhenSshFailsCheck", cfg.TryFtpWhenSshFails}, {"ShowInaccesibleDirectoriesCheck", cfg.ShowInaccesibleDirectories}})
    c<QCheckBox>(name)->setChecked(value);
  {
    // DDTransferConfirmation: TAutoSwitch na polu wyboru – "auto" jako stan pośredni (CheckBoxAutoSwitchLoad)
    auto * dd = c<QCheckBox>("DDTransferConfirmationCheck2");
    dd->setTristate(cfg.DDTransferConfirmation == 2);
    dd->setCheckState(cfg.DDTransferConfirmation == 0 ? Qt::Checked : cfg.DDTransferConfirmation == 1 ? Qt::Unchecked
                                                                                                          : Qt::PartiallyChecked);
  }
  c<QComboBox>("PanelSearchCombo")->setCurrentIndex(cfg.PanelSearch);   // -1 = wyłączone
  c<QComboBox>("NortonLikeModeCombo")->setCurrentIndex(2 - cfg.NortonLikeMode);
  c<QComboBox>("ExplorerKeyboardShortcutsCombo")->setCurrentIndex(cfg.ExplorerKeyboardShortcuts ? 1 : 0);
  {
    auto * ws = c<QComboBox>("AutoWorkspaceCombo");
    ws->setEditable(true);
    ws->clear();
    for (const SessionData & site : SiteStore::load())
      if (site.optionBool("IsWorkspace", false) && site.Name.contains('/') && ws->findText(site.Name.section('/', 0, -2)) < 0)
        ws->addItem(site.Name.section('/', 0, -2));
    ws->setEditText(cfg.AutoWorkspace.isEmpty() ? tr("My Workspace") : cfg.AutoWorkspace);
  }
  {
    // PuttyPath: polecenie terminala dla "Otwórz w PuTTY" (wzorce jak w poleceniach własnych: !@ !U !# !/)
    auto * putty = c<QComboBox>("PuttyPathEdit");
    putty->setEditable(true);
    putty->setEditText(cfg.PuttyPath);
    putty->lineEdit()->setPlaceholderText(tr("Automatic (PuTTY if installed, otherwise terminal emulator with ssh)"));
    connect(c<QPushButton>("PuttyPathBrowseButton"), &QPushButton::clicked, this, [this, putty] {
      const QString file = QFileDialog::getOpenFileName(this, QString(), "/usr/bin");
      if (!file.isEmpty())
        putty->setEditText("\"" + file + "\" -e ssh -p !# !U@!@");
    });
  }
  // Zasobnik systemowy: GNOME go domyślnie nie ma – minimalizacja do zasobnika niedostępna
  if (!QSystemTrayIcon::isSystemTrayAvailable())
  {
    c<QWidget>("MinimizeToTrayCheck")->setEnabled(false);
    c<QWidget>("MinimizeToTrayCheck")->setToolTip(tr("The desktop environment has no system tray."));
  }
  // Integracja: odpowiedniki linuksowe (pulpit, xdg-mime, ~/.local/bin)
  {
    auto run = [this](bool (*fn)(QString &)) {
      QString message;
      if (fn(message))
        MessageDlg::information(this, message);
      else
        MessageDlg::operationError(this, message);
    };
    connect(c<QPushButton>("DesktopIconButton"), &QPushButton::clicked, this, [run] { run(&Integration::createDesktopIcon); });
    connect(c<QPushButton>("RegisterAsUrlHandlersButton"), &QPushButton::clicked, this,
            [run] { run(&Integration::registerUrlHandlers); });
    connect(c<QPushButton>("AddSearchPathButton"), &QPushButton::clicked, this, [run] { run(&Integration::addToSearchPath); });
  }
  c<QPushButton>("AddSearchPathButton")->setText(c<QPushButton>("AddSearchPathButton")->text().replace("WinSCP", "TuxSCP"));
  // Miejsce zapisu: automatyczny albo własny plik INI
  {
    const QString custom = Configuration::customIniPath();
    c<QRadioButton>(custom.isEmpty() ? "AutomaticIniFileStorageButton" : "CustomIniFileStorageButton")->setChecked(true);
    c<BrowseEdit>("CustomIniFileStorageEdit")->setText(custom);
    connect(c<QRadioButton>("CustomIniFileStorageButton"), &QRadioButton::toggled, this, &PreferencesDialog::updateControls);
  }
  // Opcje bez odpowiednika na Linuksie: wyłączone jak w WinSCP bez danej funkcji, z wyjaśnieniem
  for (const auto & [name, why] : std::initializer_list<std::pair<const char *, const char *>>{
         {"RegistryStorageButton", QT_TRANSLATE_NOOP("PreferencesDialog", "Linux has no registry; configuration is stored in an INI file.")},
         {"SendToHookButton", QT_TRANSLATE_NOOP("PreferencesDialog", "The \"Send to\" menu is a feature of Windows Explorer.")},
         {"SystemContextMenuCheck", QT_TRANSLATE_NOOP("PreferencesDialog", "Linux file managers do not provide a system file context menu to other programs.")},
         {"TelnetForFtpInPuttyCheck", QT_TRANSLATE_NOOP("PreferencesDialog", "Telnet sessions are a PuTTY feature.")},
         {"PuttyRegistryStorageKeyEdit", QT_TRANSLATE_NOOP("PreferencesDialog", "PuTTY registry storage is a Windows feature.")},
         {"AuthAgentCombo", QT_TRANSLATE_NOOP("PreferencesDialog", "The SSH agent from the SSH_AUTH_SOCK environment variable is always used.")},
         {"ShowTipsCheck", QT_TRANSLATE_NOOP("PreferencesDialog", "Tips are not available.")},
         {"LanguagesGetMoreButton", QT_TRANSLATE_NOOP("PreferencesDialog", "Additional translations are not available.")},
         {"EditorDisableSmoothScrollCheck", QT_TRANSLATE_NOOP("PreferencesDialog", "The internal editor does not use smooth scrolling.")},
         {"SshHostCAsView", QT_TRANSLATE_NOOP("PreferencesDialog", "The SSH library (libssh) does not support host key certificates; host keys are verified using ~/.ssh/known_hosts.")},
         {"AddSshHostCAButton", QT_TRANSLATE_NOOP("PreferencesDialog", "The SSH library (libssh) does not support host key certificates; host keys are verified using ~/.ssh/known_hosts.")},
         {"RemoveSshHostCAButton", QT_TRANSLATE_NOOP("PreferencesDialog", "The SSH library (libssh) does not support host key certificates; host keys are verified using ~/.ssh/known_hosts.")},
         {"EditSshHostCAButton", QT_TRANSLATE_NOOP("PreferencesDialog", "The SSH library (libssh) does not support host key certificates; host keys are verified using ~/.ssh/known_hosts.")},
         {"SshHostCAsFromPuTTYCheck", QT_TRANSLATE_NOOP("PreferencesDialog", "The SSH library (libssh) does not support host key certificates; host keys are verified using ~/.ssh/known_hosts.")},
         {"ConfigureSshHostCAsButton", QT_TRANSLATE_NOOP("PreferencesDialog", "The SSH library (libssh) does not support host key certificates; host keys are verified using ~/.ssh/known_hosts.")},
         {"DDFakeFileEnabledButton", QT_TRANSLATE_NOOP("PreferencesDialog", "Downloads by drag and drop always go through the temporary directory.")}})
  {
    c<QWidget>(name)->setEnabled(false);
    c<QWidget>(name)->setToolTip(tr(why));
  }
  // UpdateControls: "Edytuj w PuTTY" tylko przy urzędach z PuTTY, inaczej Dodaj/Edytuj/Usuń
  c<QWidget>("ConfigureSshHostCAsButton")->setVisible(c<QCheckBox>("SshHostCAsFromPuTTYCheck")->isChecked());
  for (const char * n : {"AutoSaveWorkspaceCheck", "DDTransferConfirmationCheck2", "ConfirmTransferringCheck"})
    connect(c<QAbstractButton>(n), &QAbstractButton::toggled, this, &PreferencesDialog::updateControls);

  // Stan, który w tym porcie jest stały – pokazany jak w WinSCP, ale wyłączony
  c<QRadioButton>(cfg.UiInterface == 1 ? "ExplorerInterfaceButton2" : "CommanderInterfaceButton2")->setChecked(true);
  c<QRadioButton>("AutomaticIniFileStorageButton")->setChecked(true);
  // Miejsce zapisu: konfiguracja zawsze w pliku INI (rejestru nie ma), ścieżka pod przyciskiem
  {
    // TPathLabel: ścieżka za podpisem przycisku, skrócona w środku do szerokości grupy
    auto * radio = c<QRadioButton>("AutomaticIniFileStorageButton");
    auto * label = c<QLabel>("AutomaticIniFileStorageLabel");
    const int x = radio->x() + radio->sizeHint().width() + 12;
    const int width = qMax(60, label->parentWidget()->width() - x - 10);
    label->setGeometry(x, radio->y() + (radio->height() - label->sizeHint().height()) / 2, width, label->sizeHint().height());
    label->setText(label->fontMetrics().elidedText(Configuration::iniPath(), Qt::ElideMiddle, width));
    label->setToolTip(Configuration::iniPath());
  }
  // Plik ziarna losowego – w WinSCP tylko w trybie eksperta (a libssh go nie używa): cała grupa ukryta
  c<QWidget>("OtherStorageGroup")->hide();
  if (cfg.DDTemporaryDirectory.isEmpty())
  {
    c<QRadioButton>("DDSystemTemporaryDirectoryButton")->setChecked(true);
    c<BrowseEdit>("DDTemporaryDirectoryEdit")->setText(Configuration::systemTemporaryDirectory());
  }
  else
  {
    c<QRadioButton>("DDCustomTemporaryDirectoryButton")->setChecked(true);
    c<BrowseEdit>("DDTemporaryDirectoryEdit")->setText(cfg.DDTemporaryDirectory);
  }
  c<QCheckBox>("TemporaryDirectoryCleanupCheck")->setChecked(cfg.TemporaryDirectoryCleanup);
  c<QCheckBox>("ConfirmTemporaryDirectoryCleanupCheck")->setChecked(cfg.ConfirmTemporaryDirectoryCleanup);
  c<QCheckBox>("TemporaryDirectoryAppendSessionCheck")->setChecked(cfg.TemporaryDirectoryAppendSession);
  c<QCheckBox>("TemporaryDirectoryAppendPathCheck")->setChecked(cfg.TemporaryDirectoryAppendPath);
  c<QCheckBox>("TemporaryDirectoryDeterministicCheck")->setChecked(cfg.TemporaryDirectoryDeterministic);
  for (const char * n : {"DDSystemTemporaryDirectoryButton", "DDCustomTemporaryDirectoryButton", "TemporaryDirectoryCleanupCheck"})
    connect(c<QAbstractButton>(n), &QAbstractButton::toggled, this, &PreferencesDialog::updateControls);
  // Języki: angielski (wbudowany) i tłumaczenia z upstream/translations
  auto * languages = c<QTreeWidget>("LanguagesView");
  const int current = cfg.LocaleSafe ? cfg.LocaleSafe : DictTranslator::systemLcid();
  QList<DictTranslator::Language> all = DictTranslator::languages();
  std::sort(all.begin(), all.end(), [](const auto & a, const auto & b) { return a.Name.localeAwareCompare(b.Name) < 0; });
  all.prepend({1033, "EN", "English"});
  const QString currentDict = DictTranslator::dictionaryFor(current);
  for (const DictTranslator::Language & l : std::as_const(all))
  {
    auto * item = new QTreeWidgetItem(languages, {l.Name});
    item->setData(0, Qt::UserRole, l.Lcid);
    if (l.Lcid == current || (!currentDict.isEmpty() && DictTranslator::dictionaryFor(l.Lcid) == currentDict))
      languages->setCurrentItem(item);
  }
  // Motyw (ComboAutoSwitchLoad: indeks = 2 - DarkTheme)
  auto * theme = c<QComboBox>("ThemeCombo");
  theme->clear();
  theme->addItems({tr("Automatic"), tr("Light"), tr("Dark")});
  theme->setCurrentIndex(2 - cfg.DarkTheme);
}

void PreferencesDialog::saveConfiguration()
{
  {
    Configuration & cfg = config();
    cfg.ConfirmClosingSession = c<QCheckBox>("ConfirmClosingSessionCheck2")->isChecked();
    cfg.ConfirmTransferring = c<QCheckBox>("ConfirmTransferringCheck")->isChecked();
    cfg.ContinueOnError = c<QCheckBox>("ContinueOnErrorCheck")->isChecked();
    cfg.ConfirmResume = c<QCheckBox>("ConfirmResumeCheck")->isChecked();
    cfg.BeepOnFinish = c<QCheckBox>("BeepOnFinishCheck")->isChecked();
    cfg.BeepOnFinishAfter = c<QSpinBox>("BeepOnFinishAfterEdit")->value();
    cfg.FlashTaskbar = c<QCheckBox>("FlashTaskbarCheck")->isChecked();
    cfg.DoubleClickAction = c<QComboBox>("DoubleClickActionCombo")->currentIndex();
    cfg.CopyOnDoubleClickConfirmation = c<QCheckBox>("CopyOnDoubleClickConfirmationCheck")->isChecked();
    const bool customFont = c<QCheckBox>("PanelFontCheck")->isChecked();
    cfg.PanelFontName = customFont ? FPanelFont : QString();
    cfg.PanelFontSize = customFont ? FPanelFontSize : 0;
    cfg.SwappedPanels = c<QCheckBox>("SwappedPanelsCheck")->isChecked();
    cfg.UseLocationProfiles = c<QCheckBox>("UseLocationProfilesCheck")->isChecked();
    cfg.CompareByTime = c<QCheckBox>("CompareByTimeCheck")->isChecked();
    cfg.CompareBySize = c<QCheckBox>("CompareBySizeCheck")->isChecked();
    cfg.PathInCaption = c<QRadioButton>("PathInCaptionFullButton")->isChecked() ? 1
                        : c<QRadioButton>("PathInCaptionNoneButton")->isChecked() ? 2 : 0;
    cfg.KeepOpenWhenNoSession = c<QCheckBox>("KeepOpenWhenNoSessionCheck")->isChecked();
    cfg.ShowLoginWhenNoSession = c<QCheckBox>("ShowLoginWhenNoSessionCheck")->isChecked();
    cfg.SessionTabCaptionTruncation = c<QCheckBox>("SessionTabCaptionTruncationCheck")->isChecked();
    cfg.SessionSilentDisconnect = c<QCheckBox>("SessionSilentDisconnectCheck")->isChecked();
    cfg.RefreshRemotePanel = c<QCheckBox>("RefreshRemotePanelCheck")->isChecked();
    cfg.RefreshRemotePanelInterval = c<QSpinBox>("RefreshRemotePanelIntervalEdit")->value();
    cfg.PreserveLocalDirectory = c<QCheckBox>("PreserveLocalDirectoryCheck")->isChecked();
  }
  config().ExternalIpAddress = c<QRadioButton>("CustomExternalIpAddressButton")->isChecked()
                                 ? c<QLineEdit>("CustomExternalIpAddressEdit")->text().trimmed() : QString();
  const bool ports = c<QCheckBox>("LocalPortNumberCheck")->isChecked();
  config().LocalPortNumberMin = ports ? c<QSpinBox>("LocalPortNumberMinEdit")->value() : 0;
  config().LocalPortNumberMax = ports ? c<QSpinBox>("LocalPortNumberMaxEdit")->value() : 0;
  config().SessionReopenAuto = c<QCheckBox>("SessionReopenAutoCheck")->isChecked() ? c<QSpinBox>("SessionReopenAutoEdit")->value() * 1000 : 0;
  config().SessionReopenAutoIdleOn = c<QCheckBox>("SessionReopenAutoIdleCheck")->isChecked();
  config().SessionReopenAutoInactive = c<QCheckBox>("SessionReopenAutoInactiveCheck")->isChecked();
  config().SessionReopenAutoIdle = c<QSpinBox>("SessionReopenAutoIdleEdit")->value() * 1000;
  config().SessionReopenTimeout = c<QSpinBox>("SessionReopenTimeoutEdit")->value() * 1000;
  config().SessionReopenAutoStall = c<QCheckBox>("SessionReopenAutoStallCheck")->isChecked()
                                      ? c<QSpinBox>("SessionReopenAutoStallEdit")->value() * 1000 : 0;
  {
    static const int keep[] = {0, 15, 60, 900, 3600, -1};
    const int k = keep[qBound(0, c<QComboBox>("QueueKeepDoneItemsForCombo")->currentIndex(), 5)];
    config().QueueKeepDoneItems = k != 0;
    if (k != 0)
      config().QueueKeepDoneItemsFor = k;
    config().QueueTransfersLimit = c<QSpinBox>("QueueTransferLimitEdit")->value();
    config().QueueByDefault = c<QCheckBox>("QueueCheck")->isChecked();
    config().QueueNoConfirmation = c<QCheckBox>("QueueNoConfirmationCheck")->isChecked();
    config().QueueParallel = c<QCheckBox>("QueueParallelCheck")->isChecked();
    qint64 threshold = 0;
    if (c<QCheckBox>("ParallelTransferCheck")->isChecked() &&
        strToSize(c<QComboBox>("ParallelTransferThresholdCombo")->currentText(), threshold) && threshold > 0)
      config().ParallelTransferThreshold = int(qMin<qint64>(qMax<qint64>(threshold / 1024, 1), std::numeric_limits<int>::max()));
    else
      config().ParallelTransferThreshold = -1;
  }
  config().EditorEncoding = c<QComboBox>("EditorEncodingCombo")->currentIndex() == 1 ? 65001 : 0;
  config().EditorFontColor = FEditorFontColor;
  config().EditorBackgroundColor = FEditorBackgroundColor;
  Configuration & cfg = config();
  cfg.ConfirmOverwriting = c<QCheckBox>("ConfirmOverwritingCheck")->isChecked();
  cfg.ConfirmDeleting = c<QCheckBox>("ConfirmDeletingCheck")->isChecked();
  cfg.ConfirmRecycling = c<QCheckBox>("ConfirmRecyclingCheck")->isChecked();
  cfg.ShowHiddenFiles = c<QCheckBox>("ShowHiddenFilesCheck")->isChecked();
  cfg.RenameWholeName = c<QCheckBox>("RenameWholeNameCheck")->isChecked();
  cfg.FullRowSelect = c<QCheckBox>("FullRowSelectCheck")->isChecked();
  cfg.FormatSizeBytes = c<QComboBox>("FormatSizeBytesCombo")->currentIndex();
  cfg.NaturalOrderNumericalSorting = c<QCheckBox>("NaturalOrderNumericalSortingCheck")->isChecked();
  cfg.AlwaysSortDirectoriesByName = c<QCheckBox>("AlwaysSortDirectoriesByNameCheck")->isChecked();
  cfg.DeleteToRecycleBin = c<QCheckBox>("DeleteToRecycleBinCheck")->isChecked();
  cfg.AutoReadDirectoryAfterOp = c<QCheckBox>("AutoReadDirectoryAfterOpCheck")->isChecked();
  cfg.EditorWordWrap = c<QCheckBox>("EditorWordWrapCheck")->isChecked();
  cfg.EditorTabSize = c<QSpinBox>("EditorTabSizeEdit")->value();
  cfg.EditorWarnLargeFile = c<QCheckBox>("EditorWarnLargeFileCheck")->isChecked();
  cfg.EditorLargeFileSize = c<QSpinBox>("EditorLargeFileSizeEdit")->value();
  cfg.EditorFontName = FEditorFont;
  cfg.EditorFontSize = FEditorFontSize;
  cfg.QueueViewShow = c<QRadioButton>("QueueViewShowButton")->isChecked() ? 0
                    : c<QRadioButton>("QueueViewHideButton")->isChecked() ? 2 : 1;
  cfg.DefaultCopyParam.ResumeSupport = c<QRadioButton>("ResumeOnButton")->isChecked() ? 0
                    : c<QRadioButton>("ResumeOffButton")->isChecked() ? 2 : 1;
  cfg.DefaultCopyParam.ResumeThreshold = qint64(c<QSpinBox>("ResumeThresholdEdit")->value()) * 1024;
  // Strona Transfer: wznawianie ze strony Wytrzymałość zostaje w ustawieniach domyślnych
  {
    CopyParam p = FCopyParams;
    p.ResumeSupport = cfg.DefaultCopyParam.ResumeSupport;
    p.ResumeThreshold = cfg.DefaultCopyParam.ResumeThreshold;
    cfg.DefaultCopyParam = p;
  }
  cfg.Logging = c<QCheckBox>("EnableLoggingCheck")->isChecked() && !c<BrowseEdit>("LogFileNameEdit3")->text().trimmed().isEmpty();
  cfg.LogProtocol = c<QComboBox>("LogProtocolCombo2")->currentIndex() - 1;
  cfg.LogFileName = c<BrowseEdit>("LogFileNameEdit3")->text().trimmed();
  cfg.LogFileAppend = c<QRadioButton>("LogFileAppendButton")->isChecked();
  {
    // TryStrToSize: liczba z K/M/G
    static const QRegularExpression re(R"(^(\d+)\s*([KMGkmg]?)$)");
    const auto m = re.match(c<QComboBox>("LogMaxSizeCombo")->currentText().trimmed());
    qint64 size = 0;
    if (c<QCheckBox>("LogMaxSizeCheck")->isChecked() && m.hasMatch())
    {
      size = m.captured(1).toLongLong();
      const QString u = m.captured(2).toUpper();
      size <<= (u == "G" ? 30 : u == "M" ? 20 : u == "K" ? 10 : 0);
    }
    cfg.LogMaxSize = size;
  }
  cfg.LogMaxCount = c<QCheckBox>("LogMaxSizeCountCheck")->isChecked() ? c<QSpinBox>("LogMaxSizeCountEdit")->value() : 0;
  cfg.LogSensitive = c<QCheckBox>("LogSensitiveCheck")->isChecked();
  cfg.LogActions = c<QCheckBox>("EnableActionsLoggingCheck")->isChecked();
  cfg.ActionsLogFileName = c<BrowseEdit>("ActionsLogFileNameEdit")->text().trimmed();
  cfg.CopyParamList = FCopyParamList;
  cfg.CopyParamListDefaults = FCopyParamListDefaults;
  cfg.EditorList = FEditorList;
  cfg.CustomCommandList = FCustomCommands;
  cfg.CustomCommandsDefaults = FCustomCommandsDefaults;
  {
    bool same = FFileColors.size() == cfg.FileColors.size();
    for (int i = 0; same && i < FFileColors.size(); ++i)
      same = FFileColors[i].Color == cfg.FileColors[i].Color && FFileColors[i].Mask == cfg.FileColors[i].Mask;
    if (!same)
      cfg.setFileColors(FFileColors);
  }
  cfg.DDWarnLackOfTempSpace = c<QCheckBox>("DDWarnLackOfTempSpaceCheck")->isChecked();
  // --- Opcje dopięte (SaveConfiguration) ---
  cfg.SynchronizeSummary = c<QCheckBox>("SynchronizeSummaryCheck")->isChecked();
  cfg.ConfirmExitOnCompletion = c<QCheckBox>("ConfirmExitOnCompletionCheck")->isChecked();
  cfg.ConfirmCommandSession = c<QCheckBox>("ConfirmCommandSessionCheck")->isChecked();
  cfg.BalloonNotifications = c<QCheckBox>("BalloonNotificationsCheck")->isChecked();
  cfg.DefaultDirIsHome = c<QCheckBox>("DefaultDirIsHomeCheck")->isChecked();
  cfg.PreservePanelState = c<QCheckBox>("PreservePanelStateCheck")->isChecked();
  cfg.TreeOnLeft = c<QCheckBox>("TreeOnLeftCheck")->isChecked();
  cfg.ShowFullAddress = c<QCheckBox>("ShowFullAddressCheck")->isChecked();
  cfg.EditorCheckNotModified = c<QCheckBox>("EditorCheckNotModifiedCheck")->isChecked();
  cfg.EnableQueueByDefault = c<QCheckBox>("EnableQueueByDefaultCheck")->isChecked();
  cfg.CopyParamAutoSelectNotice = c<QCheckBox>("CopyParamAutoSelectNoticeCheck")->isChecked();
  cfg.MinimizeToTray = c<QCheckBox>("MinimizeToTrayCheck")->isChecked();
  cfg.ExternalSessionInExistingInstance = c<QCheckBox>("ExternalSessionInExistingInstanceCheck")->isChecked();
  cfg.AutoSaveWorkspace = c<QCheckBox>("AutoSaveWorkspaceCheck")->isChecked();
  cfg.AutoSaveWorkspacePasswords = c<QCheckBox>("AutoSaveWorkspacePasswordsCheck")->isChecked();
  if (cfg.AutoSaveWorkspace)
    cfg.AutoWorkspace = c<QComboBox>("AutoWorkspaceCombo")->currentText().trimmed();
  cfg.SessionRememberPassword = c<QCheckBox>("SessionRememberPasswordCheck")->isChecked();
  cfg.AutoOpenInPutty = c<QCheckBox>("AutoOpenInPuttyCheck")->isChecked();
  cfg.QueueAutoPopup = c<QCheckBox>("QueueAutoPopupCheck")->isChecked();
  cfg.WorkspaceConnectAll = c<QCheckBox>("WorkspaceConnectAllCheck")->isChecked();
  cfg.PuttyPassword = c<QCheckBox>("PuttyPasswordCheck2")->isChecked();
  cfg.TryFtpWhenSshFails = c<QCheckBox>("TryFtpWhenSshFailsCheck")->isChecked();
  cfg.ShowInaccesibleDirectories = c<QCheckBox>("ShowInaccesibleDirectoriesCheck")->isChecked();
  cfg.PuttyPath = c<QComboBox>("PuttyPathEdit")->currentText().trimmed();
  {
    const Qt::CheckState dd = c<QCheckBox>("DDTransferConfirmationCheck2")->checkState();   // CheckBoxAutoSwitchSave
    cfg.DDTransferConfirmation = dd == Qt::Checked ? 0 : dd == Qt::Unchecked ? 1 : 2;
  }
  cfg.PanelSearch = c<QComboBox>("PanelSearchCombo")->currentIndex();
  cfg.NortonLikeMode = 2 - qMax(0, c<QComboBox>("NortonLikeModeCombo")->currentIndex());
  cfg.ExplorerKeyboardShortcuts = c<QComboBox>("ExplorerKeyboardShortcutsCombo")->currentIndex() == 1;
  // Miejsce zapisu: zmiana pliku INI – jak WinSCP (CustomIniFileStorageChanged) z ponownym uruchomieniem
  {
    const QString wanted = c<QRadioButton>("CustomIniFileStorageButton")->isChecked()
                             ? c<BrowseEdit>("CustomIniFileStorageEdit")->text().trimmed() : QString();
    if (QFileInfo(wanted).absoluteFilePath() != QFileInfo(Configuration::customIniPath()).absoluteFilePath() ||
        wanted.isEmpty() != Configuration::customIniPath().isEmpty())
    {
      bool useExisting = false;
      if (!wanted.isEmpty() && QFile::exists(wanted))
      {
        // "Nadpisz" – bieżąca konfiguracja do wybranego pliku, "Użyj" – konfiguracja z pliku
        const QString text = tr("Do you want to overwrite an existing INI file '%1'?\n\nChoose 'Overwrite' to overwrite the "
                                "selected INI file with the current configuration.\n\nChoose 'Use' to restart WinSCP with a "
                                "configuration loaded from the selected INI file. Your current configuration will be "
                                "preserved and you can revert to it, if needed.|&Overwrite|&Use").arg(wanted);
        const QStringList parts = QString(text).replace("WinSCP", "TuxSCP").split('|');
        MessageDlg::Params p;
        p.Aliases = {{MessageDlg::Yes, parts.value(1)}, {MessageDlg::No, parts.value(2)}};
        const unsigned a = MessageDlg::show(this, MessageDlg::mainInstruction(parts.value(0).section("\n\n", 0, 0)) + "\n\n" +
                                                    parts.value(0).section("\n\n", 1),
                                            MessageDlg::Confirmation, MessageDlg::Yes | MessageDlg::No | MessageDlg::Cancel, p);
        if (a == MessageDlg::Cancel)
          return;
        useExisting = a == MessageDlg::No;
      }
      Configuration::setCustomIniPath(wanted);
      if (useExisting)
        cfg.load();   // zapis przy zamknięciu nie nadpisze wybranego pliku
      FRestartRequired = true;
    }
  }
  cfg.DDTemporaryDirectory = c<QRadioButton>("DDSystemTemporaryDirectoryButton")->isChecked()
                               ? QString() : c<BrowseEdit>("DDTemporaryDirectoryEdit")->text().trimmed();
  cfg.TemporaryDirectoryCleanup = c<QCheckBox>("TemporaryDirectoryCleanupCheck")->isChecked();
  cfg.ConfirmTemporaryDirectoryCleanup = c<QCheckBox>("ConfirmTemporaryDirectoryCleanupCheck")->isChecked();
  cfg.TemporaryDirectoryAppendSession = c<QCheckBox>("TemporaryDirectoryAppendSessionCheck")->isChecked();
  cfg.TemporaryDirectoryAppendPath = c<QCheckBox>("TemporaryDirectoryAppendPathCheck")->isChecked();
  cfg.TemporaryDirectoryDeterministic = c<QCheckBox>("TemporaryDirectoryDeterministicCheck")->isChecked();
  // GetInterface: Commander/Explorer – okno główne przebudowuje się od razu (Configuration::changed)
  cfg.UiInterface = c<QRadioButton>("ExplorerInterfaceButton2")->isChecked() ? 1 : 0;
  const int darkTheme = 2 - qMax(0, c<QComboBox>("ThemeCombo")->currentIndex());
  if (darkTheme != cfg.DarkTheme)
  {
    cfg.DarkTheme = darkTheme;
    WinLook::setMode(darkTheme);   // SetDarkTheme → ConfigureInterface: od razu
  }
  bool currentExists = cfg.CopyParamCurrent.isEmpty();
  for (const CopyParamPreset & p : std::as_const(FCopyParamList))
    currentExists = currentExists || p.Name == cfg.CopyParamCurrent;
  if (!currentExists)
    cfg.CopyParamCurrent.clear();
  if (auto * lang = c<QTreeWidget>("LanguagesView")->currentItem())
    cfg.LocaleSafe = lang->data(0, Qt::UserRole).toInt();   // "Changes will apply on the next start."
  cfg.save();
}

void PreferencesDialog::accept()
{
  saveConfiguration();
  QDialog::accept();
}

// Kontrolki opcji, których port jeszcze nie obsługuje, są wyszarzone (widoczne jak w WinSCP)
void PreferencesDialog::disableUnsupported()
{
  const auto all = findChildren<QWidget *>();
  for (QWidget * w : all)
  {
    const bool input = qobject_cast<QAbstractButton *>(w) || qobject_cast<QComboBox *>(w) ||
                       qobject_cast<QSpinBox *>(w) || qobject_cast<QLineEdit *>(w) || qobject_cast<BrowseEdit *>(w) ||
                       (qobject_cast<QTreeWidget *>(w) && w->objectName() != "NavigationTree");
    if (!input || w->objectName().isEmpty() || FSupported.contains(w->objectName()))
      continue;
    if (qobject_cast<QLineEdit *>(w) && qobject_cast<QAbstractSpinBox *>(w->parentWidget()))
      continue;   // pole wewnątrz QSpinBox
    if (qobject_cast<QLineEdit *>(w) && qobject_cast<QComboBox *>(w->parentWidget()))
      continue;
    w->setEnabled(false);
    if (w->toolTip().isEmpty())
      w->setToolTip(tr("Not supported yet"));
  }
}

void PreferencesDialog::updateControls()
{
  c<QWidget>("ParallelTransferCheck")->setEnabled(c<QCheckBox>("QueueParallelCheck")->isChecked());
  c<QWidget>("ParallelTransferThresholdCombo")->setEnabled(c<QCheckBox>("QueueParallelCheck")->isChecked() &&
                                                         c<QCheckBox>("ParallelTransferCheck")->isChecked());
  if (QWidget * unit = findChild<QWidget *>("ParallelTransferThresholdUnitLabel"))
    unit->setEnabled(c<QWidget>("ParallelTransferThresholdCombo")->isEnabled());
  c<QWidget>("CustomIniFileStorageEdit")->setEnabled(c<QRadioButton>("CustomIniFileStorageButton")->isChecked());
  // AutoSaveWorkspace: nazwa i hasła tylko przy zapisie przestrzeni (UpdateControls)
  c<QWidget>("AutoWorkspaceCombo")->setEnabled(c<QCheckBox>("AutoSaveWorkspaceCheck")->isChecked());
  c<QWidget>("AutoSaveWorkspacePasswordsCheck")->setEnabled(c<QCheckBox>("AutoSaveWorkspaceCheck")->isChecked());
  c<QWidget>("DDTransferConfirmationCheck2")->setEnabled(c<QCheckBox>("ConfirmTransferringCheck")->isChecked());
  // Miejsce zapisu (UpdateControls): pole katalogu przy własnym katalogu, pytanie przy czyszczeniu
  c<QWidget>("DDTemporaryDirectoryEdit")->setEnabled(c<QRadioButton>("DDCustomTemporaryDirectoryButton")->isChecked());
  c<QWidget>("ConfirmTemporaryDirectoryCleanupCheck")->setEnabled(c<QCheckBox>("TemporaryDirectoryCleanupCheck")->isChecked());
  c<QWidget>("BeepOnFinishAfterEdit")->setEnabled(c<QCheckBox>("BeepOnFinishCheck")->isChecked());
  c<QWidget>("CopyOnDoubleClickConfirmationCheck")->setEnabled(c<QComboBox>("DoubleClickActionCombo")->currentIndex() == 1);
  c<QWidget>("PanelFontButton")->setEnabled(c<QCheckBox>("PanelFontCheck")->isChecked());
  updatePanelFontLabel();
  c<QWidget>("RefreshRemotePanelIntervalEdit")->setEnabled(c<QCheckBox>("RefreshRemotePanelCheck")->isChecked());
  c<QWidget>("CustomExternalIpAddressEdit")->setEnabled(c<QRadioButton>("CustomExternalIpAddressButton")->isChecked());
  for (const char * n : {"LocalPortNumberMinEdit", "LocalPortNumberMaxEdit", "LocalPortNumberRangeLabel"})
    c<QWidget>(n)->setEnabled(c<QCheckBox>("LocalPortNumberCheck")->isChecked());
  {
    // Wytrwałość (TPreferencesDialog::UpdateControls)
    const bool reopen = c<QCheckBox>("SessionReopenAutoCheck")->isChecked();
    for (const char * n : {"SessionReopenAutoEdit", "SessionReopenAutoLabel", "SessionReopenAutoSecLabel"})
      c<QWidget>(n)->setEnabled(reopen);
    const bool idle = c<QCheckBox>("SessionReopenAutoIdleCheck")->isChecked() || c<QCheckBox>("SessionReopenAutoInactiveCheck")->isChecked();
    for (const char * n : {"SessionReopenAutoIdleEdit", "SessionReopenAutoIdleLabel", "SessionReopenAutoIdleSecLabel"})
      c<QWidget>(n)->setEnabled(idle);
    const bool stall = c<QCheckBox>("SessionReopenAutoStallCheck")->isChecked();
    for (const char * n : {"SessionReopenAutoStallEdit", "SessionReopenAutoStallLabel", "SessionReopenAutoStallSecLabel"})
      if (QWidget * w = findChild<QWidget *>(n))
        w->setEnabled(stall);
  }
  {
    // Strona Edytory
    auto * view = c<QTreeWidget>("EditorListView3");
    const int i = view->indexOfTopLevelItem(view->currentItem());
    c<QWidget>("EditEditorButton")->setEnabled(i >= 0);
    c<QWidget>("RemoveEditorButton")->setEnabled(i >= 0);
    c<QWidget>("UpEditorButton")->setEnabled(i > 0);
    c<QWidget>("DownEditorButton")->setEnabled(i >= 0 && i < view->topLevelItemCount() - 1);
  }
  {
    // Strona Kolory plików
    auto * view = c<QTreeWidget>("FileColorsView");
    const int i = view->indexOfTopLevelItem(view->currentItem());
    c<QWidget>("EditFileColorButton")->setEnabled(i >= 0);
    c<QWidget>("RemoveFileColorButton")->setEnabled(i >= 0);
    c<QWidget>("UpFileColorButton")->setEnabled(i > 0);
    c<QWidget>("DownFileColorButton")->setEnabled(i >= 0 && i < view->topLevelItemCount() - 1);
  }
  {
    // Strona Polecenia
    auto * view = c<QTreeWidget>("CustomCommandsView");
    const int i = view->indexOfTopLevelItem(view->currentItem());
    const int commands = int(FCustomCommands.size());
    const int ext = i - commands;   // >= 0: rozszerzenie
    // Edytuj i Konfiguruj w tym samym miejscu: polecenie własne – Edytuj, rozszerzenie – Konfiguruj
    c<QWidget>("EditCommandButton")->setVisible(ext < 0);
    c<QWidget>("ConfigureCommandButton")->setVisible(ext >= 0);
    c<QWidget>("EditCommandButton")->setEnabled(i >= 0 && ext < 0);
    c<QWidget>("RemoveCommandButton")->setEnabled(i >= 0);
    c<QWidget>("UpCommandButton")->setEnabled(i > 0 && ext < 0);
    c<QWidget>("DownCommandButton")->setEnabled(i >= 0 && i < commands - 1);
    c<QWidget>("ConfigureCommandButton")->setEnabled(ext >= 0 && ext < config().ExtensionList.size() &&
                                                     config().ExtensionList[ext].hasOptions(ExtensionOption::Config));
  }
  {
    // Strona Dziennik (TPreferencesDialog::UpdateControls)
    const bool on = c<QCheckBox>("EnableLoggingCheck")->isChecked();
    for (const char * w : {"LogProtocolCombo2", "LogFileNameEdit3", "LogFileAppendButton", "LogFileOverwriteButton",
                           "LogMaxSizeCheck", "LogSensitiveCheck"})
      c<QWidget>(w)->setEnabled(on);
    const bool size = on && c<QCheckBox>("LogMaxSizeCheck")->isChecked();
    c<QWidget>("LogMaxSizeCombo")->setEnabled(size);
    c<QWidget>("LogMaxSizeCountCheck")->setEnabled(size);
    c<QWidget>("LogMaxSizeCountEdit")->setEnabled(size && c<QCheckBox>("LogMaxSizeCountCheck")->isChecked());
    c<QWidget>("LogMaxSizeCountFilesLabel")->setEnabled(c<QWidget>("LogMaxSizeCountEdit")->isEnabled());
    c<QWidget>("ActionsLogFileNameEdit")->setEnabled(c<QCheckBox>("EnableActionsLoggingCheck")->isChecked());
    // Ostrzeżenie o wydajności tylko przy "Debug 2"
    c<QWidget>("LogProtocolHintLabel")->setVisible(c<QComboBox>("LogProtocolCombo2")->currentIndex() - 1 >= 2);
  }
  {
    auto * cpList = c<QTreeWidget>("CopyParamListView");
    const int i = cpList->indexOfTopLevelItem(cpList->currentItem());
    const int n = int(FCopyParamList.size());
    c<QPushButton>("EditCopyParamButton")->setEnabled(i >= 0);
    c<QPushButton>("DuplicateCopyParamButton")->setEnabled(i >= 0);
    c<QPushButton>("RemoveCopyParamButton")->setEnabled(i >= 1);
    c<QPushButton>("UpCopyParamButton")->setEnabled(i > 1);
    c<QPushButton>("DownCopyParamButton")->setEnabled(i >= 1 && i < n);
    const CopyParam & p = i <= 0 ? FCopyParams : FCopyParamList[i - 1].Params;
    c<QLabel>("CopyParamLabel")->setText(i < 0 ? QString() : p.infoStr("; "));
    c<QLabel>("CopyParamLabel")->setWordWrap(true);
  }
  c<QPushButton>("SetMasterPasswordButton")->setEnabled(config().UseMasterPassword);
  c<QSpinBox>("ResumeThresholdEdit")->setEnabled(c<QRadioButton>("ResumeSmartButton")->isChecked());
  c<QSpinBox>("EditorLargeFileSizeEdit")->setEnabled(c<QCheckBox>("EditorWarnLargeFileCheck")->isChecked());
}

// EDITOR_FONT_FMT "%s, %d pt\nThe Quick Brown Fox Jumps Over The Lazy Dog"
void PreferencesDialog::updateEditorFontLabel()
{
  auto * label = c<QLabel>("EditorFontLabel");
  QFont f = FEditorFont.isEmpty() ? QFontDatabase::systemFont(QFontDatabase::FixedFont) : QFont(FEditorFont);
  f.setPointSize(FEditorFontSize);
  label->setFont(f);
  // Podgląd z kolorami tekstu i tła edytora
  auto tcolor = [](int v) { return QColor(v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF); };
  label->setAutoFillBackground(true);
  QPalette p = QApplication::palette(label);
  if (FEditorFontColor) p.setColor(QPalette::WindowText, tcolor(FEditorFontColor));
  p.setColor(QPalette::Window, FEditorBackgroundColor ? tcolor(FEditorBackgroundColor) : p.color(QPalette::Base));
  label->setPalette(p);
  label->setWordWrap(true);
  label->setText(QString("%1, %2 pt\nThe Quick Brown Fox Jumps Over The Lazy Dog").arg(f.family()).arg(FEditorFontSize));
}

// CopyParamListView: pozycja 0 = ustawienia domyślne (pogrubione), dalej presety z kolumną "Auto"
void PreferencesDialog::updateCopyParamList(int select)
{
  auto * list = c<QTreeWidget>("CopyParamListView");
  list->clear();
  auto * def = new QTreeWidgetItem(list, {tr("Default"), QString()});
  QFont bold = def->font(0);
  bold.setBold(true);
  def->setFont(0, bold);
  for (const CopyParamPreset & p : std::as_const(FCopyParamList))
    new QTreeWidgetItem(list, {QString(p.Name).remove('&'), p.HasRule ? tr("Yes") : tr("No")});
  list->setCurrentItem(list->topLevelItem(qBound(0, select, list->topLevelItemCount() - 1)));
}

void PreferencesDialog::addEditCopyParam(int mode)
{
  auto * list = c<QTreeWidget>("CopyParamListView");
  const int index = list->indexOfTopLevelItem(list->currentItem());
  if (mode == CopyParamPresetDialog::Edit && index == 0)
  {
    // Ustawienia domyślne: okno ustawień transferu bez presetu
    CopyParamCustomDialog d(this, FCopyParams, 0);
    if (d.exec() == QDialog::Accepted)
      FCopyParams = d.params();
  }
  else
  {
    CopyParamPresetDialog d(this, FCopyParamList, index - 1, CopyParamPresetDialog::Mode(mode),
                            mode == CopyParamPresetDialog::Duplicate ? FCopyParams : CopyParam());
    if (d.exec() != QDialog::Accepted)
      return;
    FCopyParamListDefaults = false;
    updateCopyParamList(d.resultIndex() + 1);
  }
  updateControls();
}

// CustomCommandsView: opis, polecenie, L/R (CUSTOM_COMMAND_LOCAL / CUSTOM_COMMAND_REMOTE)
void PreferencesDialog::updateCustomCommandsView(int select)
{
  auto * view = c<QTreeWidget>("CustomCommandsView");
  view->clear();
  for (const CustomCommandType & cmd : std::as_const(FCustomCommands))
  {
    auto * item = new QTreeWidgetItem(view, {QString(cmd.Name).remove('&'), cmd.Command,
                                            cmd.Params & ccLocal ? tr("L") : tr("R")});
    item->setToolTip(1, cmd.Command);
  }
  // Rozszerzenia: pochylone, opis w podpowiedzi
  for (const Extension & e : std::as_const(config().ExtensionList))
  {
    auto * item = new QTreeWidgetItem(view, {QString(e.Command.Name).remove('&'), e.Command.Command,
                                            e.Command.Params & ccLocal ? tr("L") : tr("R")});
    QFont f = item->font(0);
    f.setItalic(true);
    for (int col = 0; col < 3; ++col)
      item->setFont(col, f);
    item->setToolTip(0, e.Description.isEmpty() ? e.FileName : e.Description + "\n" + e.FileName);
    item->setToolTip(1, e.Command.Command);
  }
  if (view->topLevelItemCount() > 0)
    view->setCurrentItem(view->topLevelItem(qBound(0, select, view->topLevelItemCount() - 1)));
}

// AddExtension: plik rozszerzenia sprawdzony i skopiowany do katalogu rozszerzeń użytkownika
void PreferencesDialog::addExtension()
{
  const QString file = QFileDialog::getOpenFileName(this, tr("Add Extension"), QDir::homePath(),
                                                    tr("WinSCP extensions (*.WinSCPextension*)") + ";;" +
                                                      tr("All Files (*.*)").replace("(*.*)", "(*)"));
  if (file.isEmpty())
    return;
  Extension e;
  QString error;
  if (Extensions::baseName(QFileInfo(file).fileName()).isEmpty())
    error = tr("No extension found in the document.");
  else if (!Extensions::loadFile(file, e, error))
    error = tr("Error loading an extension from \"%1\".").arg(file) + "\n\n" + error;
  if (!error.isEmpty())
  {
    MessageDlg::operationError(this, error);
    return;
  }
  for (const Extension & x : std::as_const(config().ExtensionList))
    if (QString(x.Command.Name).remove('&').compare(QString(e.Command.Name).remove('&'), Qt::CaseInsensitive) == 0)
    {
      MessageDlg::error(this, QFileInfo(x.FileName) == QFileInfo(file)
                                ? tr("The extension is installed already.")
                                : tr("There is already an extension with the name \"%1\".").arg(QString(e.Command.Name).remove('&')));
      return;
    }
  const QString dir = Extensions::userDirectory();
  QDir().mkpath(dir);
  const QString target = dir + "/" + QFileInfo(file).fileName();
  if (QFile::exists(target))
    QFile::remove(target);
  if (!QFile::copy(file, target))
  {
    MessageDlg::operationError(this, tr("Cannot write to file '%1'.").arg(target));
    return;
  }
  QFile(target).setPermissions(QFile(file).permissions() | QFileDevice::ReadOwner | QFileDevice::WriteOwner);
  const QString id = "userext\\" + Extensions::baseName(QFileInfo(target).fileName());
  config().ExtensionsDeleted.removeAll(id);
  config().reloadExtensions();
  config().save();
  int row = int(FCustomCommands.size());
  for (int i = 0; i < config().ExtensionList.size(); ++i)
    if (config().ExtensionList[i].FileName == target)
      row += i;
  updateCustomCommandsView(row);
  updateControls();
}

// Usunięcie rozszerzenia: z katalogu użytkownika – plik, dołączone do programu – na listę usuniętych
void PreferencesDialog::removeExtension(int index)
{
  if (index < 0 || index >= config().ExtensionList.size())
    return;
  const Extension e = config().ExtensionList[index];
  if (e.Id.startsWith("userext\\"))
    QFile::remove(e.FileName);
  else if (!config().ExtensionsDeleted.contains(e.Id))
    config().ExtensionsDeleted << e.Id;
  config().reloadExtensions();
  config().save();
  updateCustomCommandsView(int(FCustomCommands.size()) + index);
  updateControls();
}

void PreferencesDialog::addEditCommand(bool add)
{
  auto * view = c<QTreeWidget>("CustomCommandsView");
  int index = view->indexOfTopLevelItem(view->currentItem());
  if (!add && index < 0)
    return;
  if (index >= FCustomCommands.size())
  {
    if (!add)   // rozszerzenie: zamiast edycji – opcje (Konfiguruj)
    {
      const int ext = index - int(FCustomCommands.size());
      if (ext < config().ExtensionList.size() && config().ExtensionList[ext].hasOptions(ExtensionOption::Config))
        ExtensionDialog::execute(this, config().ExtensionList[ext], ExtensionOption::Config, QString());
      return;
    }
    index = int(FCustomCommands.size()) - 1;   // nowe polecenie własne na końcu poleceń (przed rozszerzeniami)
  }
  CustomCommandType cmd = add ? CustomCommandType() : FCustomCommands[index];
  if (!CustomCommandDialogs::edit(this, add ? CustomCommandDialogs::Add : CustomCommandDialogs::Edit, cmd, FCustomCommands))
    return;
  int at = index;
  if (add)
  {
    // Za zaznaczonym poleceniem, bez zaznaczenia na końcu
    at = index < 0 ? int(FCustomCommands.size()) : index + 1;
    FCustomCommands.insert(at, cmd);
  }
  else
    FCustomCommands[index] = cmd;
  FCustomCommandsDefaults = false;
  updateCustomCommandsView(at);
  updateControls();
}

// UpdateEditorListView: nazwa, maska, tryb tekstowy (tylko dla edytora zewnętrznego)
void PreferencesDialog::updateEditorList(int select)
{
  auto * view = c<QTreeWidget>("EditorListView3");
  view->clear();
  for (const EditorPreference & e : std::as_const(FEditorList))
    new QTreeWidgetItem(view, {e.name(), e.FileMask,
                               e.Editor == EditorPreference::External ? (e.ExternalEditorText ? tr("Yes") : tr("No")) : QString()});
  if (view->topLevelItemCount() > 0)
    view->setCurrentItem(view->topLevelItem(qBound(0, select, view->topLevelItemCount() - 1)));
}

void PreferencesDialog::addEditEditor(bool add)
{
  auto * view = c<QTreeWidget>("EditorListView3");
  const int index = view->indexOfTopLevelItem(view->currentItem());
  if (!add && index < 0)
    return;
  EditorPreference e = add ? EditorPreference() : FEditorList[index];
  if (!EditorPrefsDialog::edit(this, e, add ? EditorPrefsDialog::Add : EditorPrefsDialog::Edit))
    return;
  int at = index;
  if (!add)
    FEditorList[index] = e;
  else if (index < 0)
  {
    at = int(FEditorList.size());
    FEditorList << e;
  }
  else
    FEditorList.insert(index, e);   // przed zaznaczonym (FEditorList->Insert)
  updateEditorList(at);
  updateControls();
}

// UpdateFileColorsView / FileColorsViewCustomDrawItem: maska w kolorze pliku
void PreferencesDialog::updateFileColorsView(int select)
{
  auto * view = c<QTreeWidget>("FileColorsView");
  view->clear();
  for (const FileColor & fc : std::as_const(FFileColors))
  {
    auto * item = new QTreeWidgetItem(view, {fc.Mask});
    if (fc.Color)
      item->setForeground(0, SessionColor::toQColor(fc.Color));
  }
  if (view->topLevelItemCount() > 0)
    view->setCurrentItem(view->topLevelItem(qBound(0, select, view->topLevelItemCount() - 1)));
}

void PreferencesDialog::addEditFileColor(bool add)
{
  auto * view = c<QTreeWidget>("FileColorsView");
  const int index = view->indexOfTopLevelItem(view->currentItem());
  if (!add && index < 0)
    return;
  FileColor fc;
  if (add)
    fc.Mask = QStringLiteral("*.*");   // AnyMask
  else
    fc = FFileColors[index];
  if (!SelectMask::execute(this, SelectMask::FileColor, fc.Mask, nullptr, &fc.Color))
    return;
  int at = index;
  if (!add)
    FFileColors[index] = fc;
  else if (index < 0)
  {
    at = int(FFileColors.size());
    FFileColors << fc;
  }
  else
    FFileColors.insert(index, fc);
  updateFileColorsView(at);
  updateControls();
}

void PreferencesDialog::updatePanelFontLabel()
{
  auto * label = c<QLabel>("PanelFontLabel");
  const bool custom = c<QCheckBox>("PanelFontCheck")->isChecked() && !FPanelFont.isEmpty();
  QFont f = custom ? QFont(FPanelFont, FPanelFontSize) : QApplication::font();
  label->setFont(f);
  const QFontInfo info(f);   // czcionka programu ma rozmiar w pikselach (pointSize = -1)
  label->setText(QString("%1, %2 pt").arg(info.family()).arg(qRound(info.pointSizeF())));
}
