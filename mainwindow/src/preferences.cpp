// SPDX-License-Identifier: GPL-3.0-or-later
#include "preferences.h"
#include "passworddialogs.h"
#include "config.h"
#include "dfmform.h"
#include "translator.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QFontDatabase>
#include <QFontDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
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

PreferencesDialog::PreferencesDialog(QWidget * parent, const QString & startSheet) : QDialog(parent)
{
  DfmForm::build(this, ":/forms/Preferences.json");
  if (auto * components = findChild<QWidget *>("ComponentsPanel"))
    components->hide();   // informacja o komponentach (PuTTY, .NET) – nie dotyczy Linuksa
  // Okno zmiennej wielkości jak w WinSCP; bez ComponentsPanel niższe o 50 px
  resize(width(), height() - 50);

  FSupported = {
    "ConfirmOverwritingCheck", "ConfirmDeletingCheck", "ConfirmRecyclingCheck",
    "ShowHiddenFilesCheck", "RenameWholeNameCheck", "FullRowSelectCheck", "FormatSizeBytesCombo",
    "NaturalOrderNumericalSortingCheck", "AlwaysSortDirectoriesByNameCheck",
    "DeleteToRecycleBinCheck", "AutoReadDirectoryAfterOpCheck",
    "EditorWordWrapCheck", "EditorTabSizeEdit", "EditorFontButton", "EditorWarnLargeFileCheck",
    "EditorLargeFileSizeEdit",
    "QueueViewShowButton", "QueueViewHideWhenEmptyButton", "QueueViewHideButton",
    "ResumeOnButton", "ResumeSmartButton", "ResumeOffButton", "ResumeThresholdEdit",
    "OKButton", "CloseButton", "LanguagesView",
    "UseMasterPasswordCheck", "SetMasterPasswordButton",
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
  disableUnsupported();
  updateControls();

  for (const char * r : {"ResumeOnButton", "ResumeSmartButton", "ResumeOffButton"})
    connect(c<QRadioButton>(r), &QRadioButton::toggled, this, &PreferencesDialog::updateControls);
  connect(c<QCheckBox>("EditorWarnLargeFileCheck"), &QCheckBox::toggled, this, &PreferencesDialog::updateControls);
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
  updateEditorFontLabel();
  c<QRadioButton>("QueueViewShowButton")->setChecked(cfg.QueueViewShow == 0);
  c<QRadioButton>("QueueViewHideWhenEmptyButton")->setChecked(cfg.QueueViewShow == 1);
  c<QRadioButton>("QueueViewHideButton")->setChecked(cfg.QueueViewShow == 2);
  c<QRadioButton>("ResumeOnButton")->setChecked(cfg.DefaultCopyParam.ResumeSupport == 0);
  c<QRadioButton>("ResumeSmartButton")->setChecked(cfg.DefaultCopyParam.ResumeSupport == 1);
  c<QRadioButton>("ResumeOffButton")->setChecked(cfg.DefaultCopyParam.ResumeSupport == 2);
  c<QSpinBox>("ResumeThresholdEdit")->setValue(int(cfg.DefaultCopyParam.ResumeThreshold / 1024));
  c<QCheckBox>("UseMasterPasswordCheck")->setChecked(cfg.UseMasterPassword);

  // Stan, który w tym porcie jest stały – pokazany jak w WinSCP, ale wyłączony
  c<QRadioButton>("CommanderInterfaceButton2")->setChecked(true);
  c<QRadioButton>("AutomaticIniFileStorageButton")->setChecked(true);
  c<QRadioButton>("DDSystemTemporaryDirectoryButton")->setChecked(true);
  auto * editors = c<QTreeWidget>("EditorListView3");
  new QTreeWidgetItem(editors, {tr("Internal editor"), QString()});
  // Języki: angielski (wbudowany) i tłumaczenia z upstream/translations
  auto * languages = c<QTreeWidget>("LanguagesView");
  const int current = cfg.LocaleSafe ? cfg.LocaleSafe : DictTranslator::systemLcid();
  for (const auto & [lcid, name] : QList<QPair<int, QString>>{{1033, "English"}, {1045, QString::fromUtf8("Polski - Polish")}})
  {
    auto * item = new QTreeWidgetItem(languages, {name});
    item->setData(0, Qt::UserRole, lcid);
    if (lcid == current)
      languages->setCurrentItem(item);
  }
  c<QComboBox>("ThemeCombo")->addItem(tr("Light"));
}

void PreferencesDialog::saveConfiguration()
{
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
  label->setWordWrap(true);
  label->setText(QString("%1, %2 pt\nThe Quick Brown Fox Jumps Over The Lazy Dog").arg(f.family()).arg(FEditorFontSize));
}
