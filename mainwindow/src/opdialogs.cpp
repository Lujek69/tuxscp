// SPDX-License-Identifier: GPL-3.0-or-later
#include "opdialogs.h"
#include "anchors.h"
#include "filesystem.h"

#include <QCheckBox>
#include <QFrame>
#include <QComboBox>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QTabWidget>
#include <QToolButton>

namespace {

constexpr quint32 Bits[12] = {04000, 02000, 01000, 0400, 0200, 0100, 040, 020, 010, 04, 02, 01};

// Pole tylko do odczytu wyglądające jak etykieta (TEdit z BorderStyle = bsNone w Properties.dfm)
QLineEdit * viewEdit(const QString & text)
{
  auto * e = new QLineEdit(text);
  e->setReadOnly(true);
  e->setFrame(false);
  e->setFocusPolicy(Qt::ClickFocus);
  e->setStyleSheet("QLineEdit { background: transparent; }");
  e->setCursorPosition(0);
  return e;
}

QFrame * bevel()
{
  auto * f = new QFrame;
  f->setFrameShape(QFrame::HLine);
  f->setFrameShadow(QFrame::Sunken);
  return f;
}

} // namespace

// ---------------------------------------------------------------------------
// TRightsFrame: Width = 273, Height = 130
RightsFrame::RightsFrame(QWidget * parent) : QWidget(parent)
{
  auto * a = new AnchorHost(this, {273, 130});
  const char * rowNames[3] = {QT_TR_NOOP("&Owner"), QT_TR_NOOP("&Group"), QT_TR_NOOP("Ot&hers")};
  const int rowTop[3] = {6, 29, 52};
  for (int r = 0; r < 3; ++r)
  {
    // TSpeedButton: przełącza cały wiersz R/W/X
    auto * b = new QToolButton;
    b->setText(tr(rowNames[r]));   // przed place(): szerokość dopasowuje się do (tłumaczonego) tekstu
    b->setAutoRaise(true);
    a->place(b, 3, rowTop[r] - 2, 44, 21);
    connect(b, &QToolButton::clicked, this, [this, r] {
      const bool allOn = FChecks[3 + r * 3]->checkState() == Qt::Checked &&
                         FChecks[4 + r * 3]->checkState() == Qt::Checked &&
                         FChecks[5 + r * 3]->checkState() == Qt::Checked;
      for (int c = 0; c < 3; ++c)
        FChecks[3 + r * 3 + c]->setCheckState(allOn ? Qt::Unchecked : Qt::Checked);
    });
    const char * rwx[3] = {"R", "W", "X"};
    const int left[3] = {73, 111, 149};
    for (int c = 0; c < 3; ++c)
      FChecks[3 + r * 3 + c] = a->place(new QCheckBox(rwx[c]), left[c], rowTop[r], 36, 17);
  }
  FChecks[0] = a->place(new QCheckBox(tr("Set UID")), 187, 6, 86, 17);
  FChecks[1] = a->place(new QCheckBox(tr("Set GID")), 187, 29, 86, 17);
  FChecks[2] = a->place(new QCheckBox(tr("Sticky bit")), 187, 52, 86, 17);
  for (QCheckBox * c : FChecks)
    connect(c, &QCheckBox::checkStateChanged, this, [this] {
      if (!FUpdating) { syncOctal(); emit changed(); }
    });

  FOctalEdit = a->place(new QLineEdit, 73, 75, 70, 23);
  FOctalEdit->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-7]{0,4}"), FOctalEdit));
  a->place(new QLabel(tr("O&ctal:")), 7, 78, 60, 15)->setBuddy(FOctalEdit);
  connect(FOctalEdit, &QLineEdit::textEdited, this, &RightsFrame::octalEdited);

  FDirectoriesX = a->place(new QCheckBox(tr("Add &X to directories")), 10, 102, 200, 17);
  FDirectoriesX->setVisible(false);
  connect(FDirectoriesX, &QCheckBox::toggled, this, [this] { if (!FUpdating) emit changed(); });
  setMinimumSize(273, 102);
}

void RightsFrame::setModes(const QList<quint32> & modes)
{
  FOriginal = modes;
  FUpdating = true;
  for (int i = 0; i < 12; ++i)
  {
    int on = 0;
    for (quint32 m : modes)
      if (m & Bits[i]) ++on;
    const bool mixed = on > 0 && on < modes.size();
    FChecks[i]->setTristate(mixed);
    FChecks[i]->setCheckState(mixed ? Qt::PartiallyChecked : (on ? Qt::Checked : Qt::Unchecked));
  }
  FUpdating = false;
  syncOctal();
}

quint32 RightsFrame::setBits() const
{
  quint32 m = 0;
  for (int i = 0; i < 12; ++i)
    if (FChecks[i]->checkState() == Qt::Checked) m |= Bits[i];
  return m;
}

quint32 RightsFrame::clearBits() const
{
  quint32 m = 0;
  for (int i = 0; i < 12; ++i)
    if (FChecks[i]->checkState() == Qt::Unchecked) m |= Bits[i];
  return m;
}

bool RightsFrame::isChanged() const
{
  for (quint32 m : FOriginal)
    if (((m & ~clearBits()) | setBits()) != m)
      return true;
  return FOriginal.isEmpty();
}

void RightsFrame::setDirectoriesXVisible(bool visible)
{
  FDirectoriesX->setVisible(visible);
}

bool RightsFrame::addXToDirectories() const
{
  return !FDirectoriesX->isHidden() && FDirectoriesX->isChecked();
}

void RightsFrame::setAddXToDirectories(bool on)
{
  FDirectoriesX->setChecked(on);
}

void RightsFrame::syncOctal()
{
  for (QCheckBox * c : FChecks)
    if (c->checkState() == Qt::PartiallyChecked)
    {
      FOctalEdit->clear();   // stan mieszany – brak jednej wartości ósemkowej
      return;
    }
  FOctalEdit->setText(QString("%1").arg(setBits(), 4, 8, QChar('0')));
}

void RightsFrame::octalEdited()
{
  bool ok = false;
  const quint32 m = FOctalEdit->text().toUInt(&ok, 8);
  if (!ok || FOctalEdit->text().size() < 3)
    return;
  FUpdating = true;
  for (int i = 0; i < 12; ++i)
  {
    FChecks[i]->setTristate(false);
    FChecks[i]->setCheckState((m & Bits[i]) ? Qt::Checked : Qt::Unchecked);
  }
  FUpdating = false;
  emit changed();
}

// ---------------------------------------------------------------------------
// object CreateDirectoryDialog: Caption = 'Create folder', ClientWidth = 337, ClientHeight = 263
CreateDirectoryDialog::CreateDirectoryDialog(bool remote, QWidget * parent) : QDialog(parent)
{
  setWindowTitle(tr("Create folder"));
  const int height = remote ? 263 : 263 - 179;   // lokalnie bez MorePanel (atrybutów)
  resize(337, height);
  setMinimumWidth(300);
  setFixedHeight(height);
  auto * a = new AnchorHost(this, {337, height});

  FNameEdit = a->place(new QLineEdit(tr("New folder")), 8, 25, 321, 23, akLeft | akTop | akRight);
  FNameEdit->selectAll();
  a->place(new QLabel(tr("New &folder name:")), 8, 8, 200, 15)->setBuddy(FNameEdit);

  if (remote)
  {
    auto * group = a->place(new QGroupBox(tr("Attributes")), 8, 54, 321, 170, akLeft | akTop | akRight | akBottom);
    auto * ga = new AnchorHost(group, {321, 170});
    FSetRights = ga->place(new QCheckBox(tr("Set pe&rmissions")), 11, 22, 156, 17);
    FRights = ga->place(new RightsFrame, 2, 39, 273, 98);
    FRights->setModes({0755});   // domyślne uprawnienia katalogu w WinSCP: rwxr-xr-x
    FRights->setEnabled(false);
    connect(FSetRights, &QCheckBox::toggled, FRights, &QWidget::setEnabled);
    ga->place(new QCheckBox(tr("Use &same settings next time")), 11, 143, 301, 17)->setEnabled(false);
  }

  auto * ok = a->place(new QPushButton(tr("OK")), 77, height - 33, 80, 25, akRight | akBottom);
  ok->setDefault(true);
  connect(ok, &QPushButton::clicked, this, [this] { if (!name().isEmpty()) accept(); });
  connect(a->place(new QPushButton(tr("Cancel")), 163, height - 33, 80, 25, akRight | akBottom),
          &QPushButton::clicked, this, &QDialog::reject);
  a->place(new QPushButton(tr("&Help")), 249, height - 33, 80, 25, akRight | akBottom)->setEnabled(false);
  FNameEdit->setFocus();
}

QString CreateDirectoryDialog::name() const
{
  return FNameEdit->text().trimmed();
}

int CreateDirectoryDialog::mode() const
{
  return (FSetRights && FSetRights->isChecked()) ? int(FRights->setBits()) : -1;
}

// ---------------------------------------------------------------------------
// object PropertiesDialog: ClientWidth = 398, ClientHeight = 424; karta CommonSheet
PropertiesDialog::PropertiesDialog(FileSystem * fs, const QString & directory, const QList<DirEntry> & entries,
                                   QWidget * parent)
  : QDialog(parent), FFs(fs)
{
  int files = 0, dirs = 0, links = 0;
  bool anyDir = false;
  qint64 size = 0;
  QList<quint32> modes;
  for (const DirEntry & e : entries)
  {
    FPaths << FileSystem::join(directory, e.Name);
    if (e.IsLink) ++links;
    else if (e.IsDir) ++dirs;
    else ++files;
    anyDir |= e.IsDir && !e.IsLink;
    size += e.Size;
    if (!e.IsLink)
      modes << e.Mode;
  }
  const bool single = entries.size() == 1;
  const DirEntry & first = entries.first();
  // PROPERTIES_FILE_CAPTION "%s Properties" / PROPERTIES_FILES_CAPTION "%s, ... Properties"
  setWindowTitle(single ? tr("%1 Properties").arg(first.Name) : tr("%1, ... Properties").arg(first.Name));
  resize(398, 424);
  setMinimumSize(360, 424);

  auto * a = new AnchorHost(this, {398, 424});
  auto * tabs = a->place(new QTabWidget, 0, 0, 398, 385, akLeft | akTop | akRight | akBottom);
  auto * page = new QWidget;
  tabs->addTab(page, tr("Common"));
  auto * p = new AnchorHost(page, {390, 355});

  auto * icon = p->place(new QLabel, 8, 5, 32, 32);
  icon->setPixmap((single ? first.Icon : QIcon::fromTheme("edit-copy")).pixmap(32, 32));
  QStringList parts;   // PROPERTIES_FILES / _DIRECTORIES / _SYMLINKS
  if (files) parts << (files == 1 ? tr("%1 file") : tr("%1 files")).arg(files);
  if (dirs) parts << (dirs == 1 ? tr("%1 folder") : tr("%1 folders")).arg(dirs);
  if (links) parts << (links == 1 ? tr("%1 symbolic link") : tr("%1 symbolic links")).arg(links);
  p->place(viewEdit(single ? first.Name : parts.join(", ")), 90, 13, 293, 17, akLeft | akTop | akRight);

  p->place(bevel(), 5, 44, 378, 9, akLeft | akTop | akRight);
  p->place(new QLabel(tr("Location:")), 5, 55, 80, 15);
  p->place(viewEdit(directory), 90, 55, 293, 17, akLeft | akTop | akRight);
  p->place(new QLabel(tr("Size:")), 5, 78, 80, 15);
  auto sizeText = [](qint64 bytes) {
    return tr("%1 (%2 bytes)").arg(DirModel::formatBytes(bytes), QLocale().toString(bytes));
  };
  FSizeLabel = p->place(viewEdit(anyDir ? tr("Unknown") : sizeText(size)), 90, 78, 215, 17, akLeft | akTop | akRight);
  if (anyDir)
  {
    auto * calc = p->place(new QPushButton(tr("C&alculate")), 303, 72, 80, 25, akTop | akRight);
    connect(calc, &QPushButton::clicked, this, [this, calc] {
      calc->setEnabled(false);
      FSizeLabel->setText(tr("Calculating..."));
      FCalcId = FFs->calculateSize(FPaths);
    });
    connect(fs, &FileSystem::sizeCalculated, this, [this, sizeText](int id, qint64 bytes, int, int) {
      if (id == FCalcId) FSizeLabel->setText(sizeText(bytes));
    });
  }
  if (single && first.IsLink)
  {
    p->place(new QLabel(tr("Links to:")), 5, 101, 80, 15);
    p->place(viewEdit(first.LinkTarget), 90, 101, 293, 17, akLeft | akTop | akRight);
  }

  p->place(bevel(), 5, 124, 378, 9, akLeft | akTop | akRight);
  auto ownerOf = [&](bool group) {
    QString v;
    for (const DirEntry & e : entries)
    {
      const QString o = group ? e.Group : e.Owner;
      if (v.isNull()) v = o;
      else if (v != o) return QString();   // różne – puste pole jak w WinSCP
    }
    return v;
  };
  FOwnerInitial = ownerOf(false);
  FGroupInitial = ownerOf(true);
  if (fs && fs->canChangeOwner() && !modes.isEmpty())
  {
    // OwnerComboBox/GroupComboBox (Properties.dfm): edytowalne, lista z plików i grup użytkownika
    QStringList owners, groups = fs->userGroups();
    for (const DirEntry & e : entries)
    {
      if (!e.Owner.isEmpty() && !owners.contains(e.Owner)) owners << e.Owner;
      if (!e.Group.isEmpty() && !groups.contains(e.Group)) groups << e.Group;
    }
    owners.sort();
    groups.sort();
    auto combo = [](const QStringList & items, const QString & value) {
      auto * c = new QComboBox;
      c->setEditable(true);
      c->addItems(items);
      c->setEditText(value);
      return c;
    };
    p->place(new QLabel(tr("Owner:")), 5, 136, 80, 15)->setBuddy(
      FOwner = p->place(combo(owners, FOwnerInitial), 90, 132, 293, 21, akLeft | akTop | akRight));
    p->place(new QLabel(tr("Group:")), 5, 162, 80, 15)->setBuddy(
      FGroup = p->place(combo(groups, FGroupInitial), 90, 158, 293, 21, akLeft | akTop | akRight));
  }
  else
  {
    p->place(new QLabel(tr("Owner:")), 5, 136, 80, 15);
    p->place(viewEdit(FOwnerInitial), 90, 136, 293, 17, akLeft | akTop | akRight);
    p->place(new QLabel(tr("Group:")), 5, 162, 80, 15);
    p->place(viewEdit(FGroupInitial), 90, 162, 293, 17, akLeft | akTop | akRight);
  }

  p->place(bevel(), 5, 190, 378, 9, akLeft | akTop | akRight);
  p->place(new QLabel(tr("Permissions:")), 5, 201, 80, 15);
  FRights = p->place(new RightsFrame, 89, 194, 273, 128);
  FRights->setModes(modes.isEmpty() ? QList<quint32>{0} : modes);
  FRights->setEnabled(!modes.isEmpty());
  FRights->setDirectoriesXVisible(anyDir);

  if (anyDir)
  {
    p->place(bevel(), 5, 322, 378, 9, akLeft | akTop | akRight);
    FRecursive = p->place(new QCheckBox(tr("Set owner, group and permissions &recursively")), 8, 332, 375, 17,
                          akLeft | akTop | akRight);
  }

  auto * ok = a->place(new QPushButton(tr("OK")), 138, 391, 80, 25, akRight | akBottom);
  ok->setDefault(true);
  connect(ok, &QPushButton::clicked, this, &QDialog::accept);
  connect(a->place(new QPushButton(tr("Cancel")), 224, 391, 80, 25, akRight | akBottom), &QPushButton::clicked, this,
          &QDialog::reject);
  a->place(new QPushButton(tr("&Help")), 310, 391, 80, 25, akRight | akBottom)->setEnabled(false);
}

quint32 PropertiesDialog::setBits() const { return FRights->setBits(); }
quint32 PropertiesDialog::clearBits() const { return FRights->clearBits(); }
bool PropertiesDialog::recursive() const { return FRecursive && FRecursive->isChecked(); }
bool PropertiesDialog::addXToDirectories() const { return FRights->addXToDirectories(); }
bool PropertiesDialog::isChanged() const
{
  return (FRights->isEnabled() && (FRights->isChanged() || recursive())) || !owner().isEmpty() || !group().isEmpty();
}

QString PropertiesDialog::owner() const
{
  const QString v = FOwner ? FOwner->currentText().trimmed() : QString();
  return v == FOwnerInitial ? QString() : v;
}

QString PropertiesDialog::group() const
{
  const QString v = FGroup ? FGroup->currentText().trimmed() : QString();
  return v == FGroupInitial ? QString() : v;
}
