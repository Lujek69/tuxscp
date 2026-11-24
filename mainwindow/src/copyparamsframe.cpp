// SPDX-License-Identifier: GPL-3.0-or-later
#include "copyparamsframe.h"
#include "dfmform.h"
#include "editmask.h"
#include "opdialogs.h"
#include "sessiondata.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QFrame>
#include <QScreen>
#include <QVBoxLayout>

template<class T>
T * CopyParamsFrame::c(const char * name) const
{
  T * w = FHost->findChild<T *>(QString::fromLatin1(name));
  Q_ASSERT_X(w, "CopyParamsFrame", name);
  return w;
}

int copyParamAttrs(bool upload, int protocol)
{
  // Wspólne: archiwum (atrybut Windows) i szyfrowanie plików SFTP – nie w tym porcie
  int a = cpaNoClearArchive | cpaNoEncryptNewFiles | cpaNoCalculateSize;
  if (upload)
    a |= cpaNoPreserveReadOnly;
  else
    a |= cpaNoRights | cpaNoIgnorePermErrors;
  if (protocol == fsWebDAV || protocol == fsS3)
    a |= cpaNoRights;
  return a;
}

CopyParamsFrame::CopyParamsFrame(QWidget * host) : QWidget(host), FHost(host)
{
  hide();   // obiekt pomocniczy; kontrolki są budowane bezpośrednio w host
  DfmForm::build(host, ":/forms/CopyParams.json");
  // Pole uprawnień: tekst "rw-r--r--", ósemkowo albo z "(+x)"; "..." rozwija ramkę
  // uprawnień (TRightsFrame z Popup = true, AllowAddXToDirectories)
  if (auto * rights = c<BrowseEdit>("RightsEdit"))
    for (QAbstractButton * b : rights->findChildren<QAbstractButton *>())
    {
      b->disconnect();
      connect(b, &QAbstractButton::clicked, this, &CopyParamsFrame::dropDownRights);
    }
  connect(c<QPushButton>("IncludeFileMaskButton"), &QPushButton::clicked, this, [this] {
    auto * combo = c<QComboBox>("IncludeFileMaskCombo");
    QString mask = combo->currentText();
    if (EditMask::edit(window(), mask))
      combo->setEditText(mask);
  });
  EditMask::installHint(c<QLabel>("IncludeFileMaskHintText"), true);
  auto * speed = c<QComboBox>("SpeedCombo");
  speed->clear();
  speed->addItem(CopyParam::speedText(0));
  for (int kb : {1024, 512, 256, 128, 64, 32, 16, 8})
    speed->addItem(QString::number(kb));
  for (QRadioButton * r : host->findChildren<QRadioButton *>())
    connect(r, &QRadioButton::toggled, this, &CopyParamsFrame::updateControls);
  for (QCheckBox * b : host->findChildren<QCheckBox *>())
    connect(b, &QCheckBox::toggled, this, &CopyParamsFrame::updateControls);
  setParams(CopyParam());
}

void CopyParamsFrame::setParams(const CopyParam & v)
{
  FParams = v;
  (v.Mode == tmAscii ? c<QRadioButton>("TMTextButton") : v.Mode == tmBinary ? c<QRadioButton>("TMBinaryButton")
                                                                            : c<QRadioButton>("TMAutomaticButton"))->setChecked(true);
  c<QComboBox>("AsciiFileMaskCombo")->setEditText(v.AsciiFileMask);
  (v.NameCase == ncLowerCase ? c<QRadioButton>("CCLowerCaseButton") : v.NameCase == ncUpperCase ? c<QRadioButton>("CCUpperCaseButton")
   : v.NameCase == ncLowerCaseShort ? c<QRadioButton>("CCLowerCaseShortButton") : c<QRadioButton>("CCNoChangeButton"))->setChecked(true);
  c<QCheckBox>("ReplaceInvalidCharsCheck")->setChecked(v.ReplaceInvalidChars);
  c<BrowseEdit>("RightsEdit")->setText(rightsText(v.Rights, v.AddXToDirectories));
  c<QCheckBox>("PreserveRightsCheck")->setChecked(v.PreserveRights);
  c<QCheckBox>("IgnorePermErrorsCheck")->setChecked(v.IgnorePermErrors);
  c<QCheckBox>("PreserveReadOnlyCheck")->setChecked(v.PreserveReadOnly);
  c<QCheckBox>("PreserveTimeCheck")->setChecked(v.PreserveTime);
  c<QCheckBox>("PreserveTimeDirsCheck")->setChecked(v.PreserveTimeDirs);
  c<QCheckBox>("CommonCalculateSizeCheck")->setChecked(v.CalculateSize);
  c<QComboBox>("IncludeFileMaskCombo")->setEditText(v.IncludeFileMask);
  c<QCheckBox>("ClearArchiveCheck")->setChecked(v.ClearArchive);
  c<QCheckBox>("RemoveCtrlZAndBOMCheck")->setChecked(v.RemoveCtrlZ && v.RemoveBOM);
  c<QComboBox>("SpeedCombo")->setEditText(CopyParam::speedText(v.CPSLimit));
  c<QCheckBox>("NewerOnlyCheck")->setChecked(v.NewerOnly);
  c<QCheckBox>("EncryptNewFilesCheck")->setChecked(v.EncryptNewFiles);
  c<QCheckBox>("ExcludeHiddenFilesCheck")->setChecked(v.ExcludeHiddenFiles);
  c<QCheckBox>("ExcludeEmptyDirectoriesCheck")->setChecked(v.ExcludeEmptyDirectories);
  updateControls();
}

CopyParam CopyParamsFrame::params() const
{
  CopyParam r = FParams;
  r.Mode = c<QRadioButton>("TMTextButton")->isChecked() ? tmAscii : c<QRadioButton>("TMBinaryButton")->isChecked() ? tmBinary
                                                                                                                   : tmAutomatic;
  r.AsciiFileMask = c<QComboBox>("AsciiFileMaskCombo")->currentText();
  r.NameCase = c<QRadioButton>("CCLowerCaseButton")->isChecked() ? ncLowerCase
               : c<QRadioButton>("CCUpperCaseButton")->isChecked() ? ncUpperCase
               : c<QRadioButton>("CCLowerCaseShortButton")->isChecked() ? ncLowerCaseShort : ncNoChange;
  r.ReplaceInvalidChars = c<QCheckBox>("ReplaceInvalidCharsCheck")->isChecked();
  parseRightsText(c<BrowseEdit>("RightsEdit")->text(), r.Rights, r.AddXToDirectories);
  r.PreserveRights = c<QCheckBox>("PreserveRightsCheck")->isChecked();
  r.IgnorePermErrors = c<QCheckBox>("IgnorePermErrorsCheck")->isChecked();
  r.PreserveReadOnly = c<QCheckBox>("PreserveReadOnlyCheck")->isChecked();
  r.PreserveTime = c<QCheckBox>("PreserveTimeCheck")->isChecked();
  r.PreserveTimeDirs = c<QCheckBox>("PreserveTimeDirsCheck")->isChecked();
  r.CalculateSize = c<QCheckBox>("CommonCalculateSizeCheck")->isChecked();
  r.IncludeFileMask = c<QComboBox>("IncludeFileMaskCombo")->currentText().trimmed();
  r.ClearArchive = c<QCheckBox>("ClearArchiveCheck")->isChecked();
  r.RemoveCtrlZ = r.RemoveBOM = c<QCheckBox>("RemoveCtrlZAndBOMCheck")->isChecked();
  CopyParam::parseSpeed(c<QComboBox>("SpeedCombo")->currentText(), r.CPSLimit);
  r.NewerOnly = c<QCheckBox>("NewerOnlyCheck")->isChecked();
  r.EncryptNewFiles = c<QCheckBox>("EncryptNewFilesCheck")->isChecked();
  r.ExcludeHiddenFiles = c<QCheckBox>("ExcludeHiddenFilesCheck")->isChecked();
  r.ExcludeEmptyDirectories = c<QCheckBox>("ExcludeEmptyDirectoriesCheck")->isChecked();
  return r;
}

bool CopyParamsFrame::validate()
{
  QString error;
  for (const char * combo : {"IncludeFileMaskCombo", "AsciiFileMaskCombo"})
    if (!FileMasks(c<QComboBox>(combo)->currentText()).isValid(&error))
    {
      QMessageBox::critical(window(), tr("Error"), error);
      c<QComboBox>(combo)->setFocus();
      return false;
    }
  quint32 cps;
  if (!CopyParam::parseSpeed(c<QComboBox>("SpeedCombo")->currentText(), cps))
  {
    QMessageBox::critical(window(), tr("Error"),
                          tr("'%1' is not a valid speed limit.").arg(c<QComboBox>("SpeedCombo")->currentText()));
    return false;
  }
  const QString rights = c<BrowseEdit>("RightsEdit")->text().trimmed();
  quint32 mode;
  bool addX;
  if (c<QCheckBox>("PreserveRightsCheck")->isChecked() && !parseRightsText(rights, mode, addX))
  {
    QMessageBox::critical(window(), tr("Error"), tr("Invalid rights description '%1'").arg(rights));   // RIGHTS_ERROR
    return false;
  }
  return true;
}

// TCopyParamsFrame::UpdateControls
void CopyParamsFrame::updateControls()
{
  const int a = FAttrs;
  const bool maskOnly = a & cpaIncludeMaskOnly;
  auto en = [this](const char * n, bool on) { c<QWidget>(n)->setEnabled(on); };
  en("CommonPropertiesGroup", !maskOnly);
  en("LocalPropertiesGroup", !maskOnly);
  en("RemotePropertiesGroup", !maskOnly);
  en("TransferModeGroup", !(a & cpaNoTransferMode) && !maskOnly);
  const bool automatic = c<QRadioButton>("TMAutomaticButton")->isChecked();
  en("AsciiFileMaskLabel", !(a & cpaNoTransferMode) && !maskOnly && automatic);
  en("AsciiFileMaskCombo", !(a & cpaNoTransferMode) && !maskOnly && automatic);
  en("PreserveRightsCheck", !maskOnly && !(a & cpaNoRights));
  en("RightsEdit", c<QCheckBox>("PreserveRightsCheck")->isChecked() && !maskOnly && !(a & cpaNoRights));
  en("PreserveReadOnlyCheck", !maskOnly && !(a & cpaNoPreserveReadOnly));
  en("IncludeFileMaskCombo", !(a & cpaNoIncludeMask) || maskOnly);
  en("IncludeFileMaskLabel", !(a & cpaNoIncludeMask) || maskOnly);
  en("ClearArchiveCheck", !(a & cpaNoClearArchive) && !maskOnly);
  const bool text = c<QRadioButton>("TMTextButton")->isChecked() || automatic;
  // COPY_PARAM_REMOVE_BOM / COPY_PARAM_REMOVE_BOM_EOF
  c<QCheckBox>("RemoveCtrlZAndBOMCheck")->setText((a & cpaNoRemoveCtrlZ) && !(a & cpaNoRemoveBOM) ? tr("Remo&ve BOM mark")
                                                                                                 : tr("Remo&ve BOM and EOF marks"));
  en("RemoveCtrlZAndBOMCheck", (!(a & cpaNoRemoveCtrlZ) || !(a & cpaNoRemoveBOM)) && !maskOnly && text);
  en("PreserveTimeCheck", !(a & cpaNoPreserveTime) && !maskOnly);
  en("PreserveTimeDirsCheck", !(a & cpaNoPreserveTimeDirs) && !maskOnly && c<QCheckBox>("PreserveTimeCheck")->isChecked());
  en("CommonCalculateSizeCheck", !(a & cpaNoCalculateSize) && !maskOnly);
  en("ChangeCaseGroup", !maskOnly);
  en("IgnorePermErrorsCheck",
     ((c<QCheckBox>("PreserveRightsCheck")->isEnabled() && c<QCheckBox>("PreserveRightsCheck")->isChecked()) ||
      (c<QCheckBox>("PreserveTimeCheck")->isEnabled() && c<QCheckBox>("PreserveTimeCheck")->isChecked())) &&
       !(a & cpaNoIgnorePermErrors) && !maskOnly);
  en("NewerOnlyCheck", !maskOnly && !(a & cpaNoNewerOnly));
  en("EncryptNewFilesCheck", !maskOnly && !(a & cpaNoEncryptNewFiles));
  en("ExcludeHiddenFilesCheck", c<QWidget>("IncludeFileMaskCombo")->isEnabled());
  en("ExcludeEmptyDirectoriesCheck", !maskOnly);
}

// ---------------------------------------------------------------------------
CopyParamCustomDialog::CopyParamCustomDialog(QWidget * parent, const CopyParam & params, int attrs)
  : QDialog(parent), FParams(params)
{
  DfmForm::build(this, ":/forms/CopyParamCustom.json");
  FFrame = new CopyParamsFrame(findChild<QWidget *>("CopyParamsFrame"));
  FFrame->setAttrs(attrs);
  FFrame->setParams(params);
  if (auto * help = findChild<QWidget *>("HelpButton"))
    help->setEnabled(false);
  connect(findChild<QPushButton *>("OkButton"), &QPushButton::clicked, this, [this] {
    if (!FFrame->validate())
      return;
    FParams = FFrame->params();
    accept();
  });
  connect(findChild<QPushButton *>("CancelButton"), &QPushButton::clicked, this, &QDialog::reject);
}

// ---------------------------------------------------------------------------
CopyParamPresetDialog::CopyParamPresetDialog(QWidget * parent, QList<CopyParamPreset> & list, int index, Mode mode,
                                             const CopyParam & defaults)
  : QDialog(parent), FList(list), FIndex(index), FMode(mode)
{
  DfmForm::build(this, ":/forms/CopyParamPreset.json");
  // Tytuł jak COPY_PARAM_PRESET_ADD/EDIT/DUPLICATE
  setWindowTitle(mode == Edit ? tr("Edit transfer settings preset") : tr("Add transfer settings preset"));
  FFrame = new CopyParamsFrame(findChild<QWidget *>("CopyParamsFrame"));
  if (mode == Add)
    FPreset.Params = defaults;
  else if (index >= 0 && index < list.size())
  {
    FPreset = list[index];
    if (mode == Duplicate)
      FPreset.Name.clear();
  }
  else
    FPreset.Params = defaults;   // duplikat ustawień domyślnych
  findChild<QLineEdit *>("DescriptionEdit")->setText(FPreset.Name);
  // OK tylko z opisem (TCopyParamPresetDialog::UpdateControls)
  auto * ok = findChild<QPushButton *>("OkButton");
  auto updateOk = [this, ok] { ok->setEnabled(!findChild<QLineEdit *>("DescriptionEdit")->text().trimmed().isEmpty()); };
  connect(findChild<QLineEdit *>("DescriptionEdit"), &QLineEdit::textChanged, this, updateOk);
  updateOk();
  FFrame->setParams(FPreset.Params);
  // Reguła automatycznego wyboru presetu – zachowywana, ale jeszcze niestosowana
  if (auto * rule = findChild<QWidget *>("RuleGroup"))
    rule->setEnabled(false);
  if (auto * check = findChild<QCheckBox *>("HasRuleCheck"))
  {
    check->setChecked(FPreset.HasRule);
    check->setEnabled(false);
  }
  for (const auto & [name, value] : QList<QPair<const char *, QString>>{
         {"HostNameEdit", FPreset.RuleHostName}, {"UserNameEdit", FPreset.RuleUserName},
         {"RemoteDirectoryEdit", FPreset.RuleRemoteDirectory}, {"LocalDirectoryEdit", FPreset.RuleLocalDirectory}})
    if (auto * e = findChild<QLineEdit *>(name))
      e->setText(value);
  if (auto * help = findChild<QWidget *>("HelpButton"))
    help->setEnabled(false);
  connect(findChild<QPushButton *>("OkButton"), &QPushButton::clicked, this, [this] { if (save()) accept(); });
  connect(findChild<QPushButton *>("CancelButton"), &QPushButton::clicked, this, &QDialog::reject);
}

bool CopyParamPresetDialog::save()
{
  const QString name = findChild<QLineEdit *>("DescriptionEdit")->text().trimmed();
  // TCopyParamList::ValidateName: bez "/\[]"; opis unikalny (IndexOfName)
  if (name.contains(QRegularExpression(R"([/\\\[\]])")))
  {
    QMessageBox::critical(this, tr("Error"), tr("Invalid name '%1'. Name cannot contain '%2'.").arg(name, "/\\[]"));
    return false;
  }
  for (int i = 0; i < FList.size(); ++i)
    if ((FMode != Edit || i != FIndex) && FList[i].Name == name)
    {
      QMessageBox::critical(this, tr("Error"),
                            tr("Transfer settings preset with description '%1' already exists.").arg(name));
      return false;
    }
  if (!FFrame->validate())
    return false;
  FPreset.Name = name;
  FPreset.Params = FFrame->params();
  if (FMode == Edit)
    FList[FIndex] = FPreset;
  else
  {
    // Add/Duplicate: za zaznaczonym presetem, a gdy zaznaczone "Domyślne" – na końcu
    FIndex = (FIndex < 0 || FIndex >= FList.size()) ? int(FList.size()) : FIndex + 1;
    FList.insert(FIndex, FPreset);
  }
  return true;
}

// TRightsFrame::GetText/SetText: "rw-r--r-- (+x)", gdy dodanie X do katalogów coś zmienia
QString CopyParamsFrame::rightsText(quint32 mode, bool addX)
{
  QString t = CopyParam::rightsText(mode);
  if (addX && (mode & 0111) != 0111)
    t += " (+x)";
  return t;
}

bool CopyParamsFrame::parseRightsText(const QString & text, quint32 & mode, bool & addX)
{
  QString t = text;
  const int p = int(t.toLower().indexOf("+x"));
  addX = p >= 0;
  if (addX)
    t.remove(p, 2);
  t.remove('(').remove(')');
  return CopyParam::parseRights(t.trimmed(), mode);
}

void CopyParamsFrame::dropDownRights()
{
  auto * edit = c<BrowseEdit>("RightsEdit");
  quint32 mode = 0644;
  bool addX = true;
  if (!parseRightsText(edit->text(), mode, addX))
    mode = FParams.Rights;
  auto * popup = new QFrame(edit, Qt::Popup);
  popup->setAttribute(Qt::WA_DeleteOnClose);
  popup->setFrameShape(QFrame::Box);
  popup->setBackgroundRole(QPalette::Base);   // Color = clWindow przy Popup
  popup->setAutoFillBackground(true);
  auto * layout = new QVBoxLayout(popup);
  layout->setContentsMargins(1, 1, 1, 1);
  auto * frame = new RightsFrame(popup);
  frame->setModes({mode});
  frame->setDirectoriesXVisible(true);
  frame->setAddXToDirectories(addX);
  frame->setMinimumHeight(126);
  layout->addWidget(frame);
  connect(frame, &RightsFrame::changed, edit, [edit, frame] {
    edit->setText(rightsText(frame->setBits(), frame->addXToDirectories()));
    edit->edit()->selectAll();
  });
  popup->adjustSize();
  // Pod polem, wyrównane do prawej krawędzi, gdy nie mieści się na ekranie (DropDown)
  QPoint pos = edit->mapToGlobal(QPoint(0, edit->height()));
  if (const QScreen * scr = edit->screen())
    if (pos.x() + popup->width() > scr->availableGeometry().right())
      pos.rx() = edit->mapToGlobal(QPoint(edit->width() - popup->width(), 0)).x();
  popup->move(pos);
  popup->show();
}
