// SPDX-License-Identifier: GPL-3.0-or-later
#include "remotetransfer.h"

#include "customdialog.h"
#include "dfmform.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("RemoteTransfer", s); }

QString joinPath(const QString & dir, const QString & mask)
{
  return (dir.endsWith('/') ? dir : dir + '/') + mask;
}

// "katalog/maska": katalog do ostatniego "/", maska po nim (UnixExtractFilePath / ExtractFileName)
void splitTarget(const QString & text, QString & dir, QString & mask)
{
  const int slash = int(text.lastIndexOf('/'));
  dir = slash < 0 ? QString() : (slash == 0 ? QStringLiteral("/") : text.left(slash));
  mask = text.mid(slash + 1);
  if (mask.isEmpty())
    mask = QStringLiteral("*.*");
}

// TRemoteTransferDialog::FormCloseQuery: wiele plików do jednej nazwy = błąd
bool validate(QWidget * parent, bool multi, const QString & text)
{
  QString dir, mask;
  splitTarget(text, dir, mask);
  if (dir.isEmpty())
  {
    QMessageBox::critical(parent, QApplication::applicationName(), tr("File or folder '%1' does not exist.").arg(text));
    return false;
  }
  if (multi && !mask.contains('*') && !mask.contains('?'))
  {
    QMessageBox::critical(parent, QApplication::applicationName(),
                          tr("You are about to transfer multiple files into a single file '%1'.").arg(mask));
    return false;
  }
  return true;
}

} // namespace

bool RemoteTransfer::copyDialog(QWidget * parent, const QStringList & sessions, const QStringList & dirs, int current,
                                bool allowDirect, bool multi, int & session, QString & dir, QString & mask, bool & direct)
{
  QDialog d(parent);
  DfmForm::build(&d, ":/forms/RemoteTransfer.json");
  d.setWindowTitle(tr("Duplicate"));   // REMOTE_COPY_TITLE
  d.findChild<QWidget *>("HelpButton")->setEnabled(false);
  if (auto * image = d.findChild<QLabel *>("Image"))
    image->setPixmap(QIcon::fromTheme("edit-copy").pixmap(32, 32));
  auto * combo = d.findChild<QComboBox *>("SessionCombo");
  combo->addItems(sessions);
  combo->setCurrentIndex(qBound(0, session, int(sessions.size()) - 1));
  auto * edit = d.findChild<QComboBox *>("DirectoryEdit");
  edit->setEditable(true);
  edit->setEditText(joinPath(dir, mask));
  auto * notDirect = d.findChild<QCheckBox *>("NotDirectCopyCheck");
  notDirect->setChecked(!direct || !allowDirect);
  auto * ok = d.findChild<QPushButton *>("OkButton");
  // UpdateControls: kopia przez kopię tymczasową wybieralna tylko dla bieżącej sesji z kopiowaniem na serwerze;
  // zmiana sesji podstawia jej bieżący katalog (SessionComboChange)
  auto update = [&] {
    const bool currentSession = combo->currentIndex() == current;
    notDirect->setEnabled(currentSession && allowDirect);
    if (!currentSession || !allowDirect)
      notDirect->setChecked(true);
    ok->setEnabled(!edit->currentText().isEmpty());
  };
  QObject::connect(combo, &QComboBox::currentIndexChanged, &d, [&](int i) {
    QString oldDir, oldMask;
    splitTarget(edit->currentText(), oldDir, oldMask);
    edit->setEditText(joinPath(dirs.value(i), oldMask));
    if (i == current && allowDirect)
      notDirect->setChecked(!direct);
    update();
  });
  QObject::connect(edit, &QComboBox::editTextChanged, &d, update);
  QObject::disconnect(ok, &QPushButton::clicked, nullptr, nullptr);
  QObject::connect(ok, &QPushButton::clicked, &d, [&] {
    if (validate(&d, multi, edit->currentText()))
      d.accept();
  });
  update();
  edit->setFocus();
  if (d.exec() != QDialog::Accepted)
    return false;
  session = combo->currentIndex();
  splitTarget(edit->currentText(), dir, mask);
  direct = !notDirect->isChecked();
  return true;
}

bool RemoteTransfer::moveDialog(QWidget * parent, bool multi, QString & dir, QString & mask)
{
  CustomDialog d(parent, tr("Move"));   // REMOTE_MOVE_TITLE
  QComboBox * combo = d.addCombo(tr("Target remote &path:"));   // REMOTE_TRANSFER_PROMPT2
  combo->setEditable(true);
  combo->setEditText(joinPath(dir, mask));
  d.setMinimumWidth(466);
  d.Validate = [&] { return validate(&d, multi, combo->currentText()); };
  if (d.run() != QDialog::Accepted)
    return false;
  splitTarget(combo->currentText(), dir, mask);
  return true;
}
