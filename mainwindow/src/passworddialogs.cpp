// SPDX-License-Identifier: GPL-3.0-or-later
#include "passworddialogs.h"
#include "config.h"
#include "passwords.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("PasswordDialogs", s); }

// TCustomDialog: etykieta nad polem, pola na całą szerokość, OK / Anuluj / Pomoc w prawym dolnym rogu
class CustomDialog : public QDialog
{
public:
  CustomDialog(QWidget * parent, const QString & caption) : QDialog(parent)
  {
    setWindowTitle(caption);
    FLayout = new QVBoxLayout(this);
    FLayout->setContentsMargins(8, 8, 8, 8);
    FLayout->setSpacing(4);
    FButtons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Help);
    FButtons->button(QDialogButtonBox::Help)->setEnabled(false);
    connect(FButtons, &QDialogButtonBox::accepted, this, [this] { if (!Validate || Validate()) accept(); });
    connect(FButtons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    setMinimumWidth(352);
  }
  QLineEdit * addEdit(const QString & label, bool password)
  {
    auto * e = new QLineEdit;
    if (password)
    {
      e->setEchoMode(QLineEdit::Password);
      e->setMaxLength(128);   // PasswordMaxLength
    }
    addLabeled(label, e);
    connect(e, &QLineEdit::textChanged, this, [this] { change(); });
    return e;
  }
  QComboBox * addCombo(const QString & label)
  {
    auto * c = new QComboBox;
    c->setEditable(true);
    addLabeled(label, c);
    return c;
  }
  QCheckBox * addCheck(const QString & text)
  {
    auto * c = new QCheckBox(text);
    FLayout->addSpacing(4);
    FLayout->addWidget(c);
    return c;
  }
  int run()
  {
    FLayout->addSpacing(8);
    FLayout->addWidget(FButtons);
    change();
    adjustSize();
    return exec();
  }
  void change() { FButtons->button(QDialogButtonBox::Ok)->setEnabled(!CanSubmit || CanSubmit()); }

  std::function<bool()> CanSubmit, Validate;

private:
  void addLabeled(const QString & label, QWidget * w)
  {
    auto * l = new QLabel(label);
    l->setBuddy(w);
    FLayout->addWidget(l);
    FLayout->addWidget(w);
    FLayout->addSpacing(4);
  }
  QVBoxLayout * FLayout;
  QDialogButtonBox * FButtons;
};

// MainInstructions: pierwszy akapit pogrubiony (słownik ma tekst bez znaczników "**")
void message(QWidget * parent, QMessageBox::Icon icon, const QString & text)
{
  QMessageBox box(icon, QCoreApplication::applicationName(), "<b>" + text.section("\n\n", 0, 0).toHtmlEscaped() + "</b>",
                  QMessageBox::Ok, parent);
  box.setInformativeText(text.section("\n\n", 1));
  box.exec();
}

// TMasterPasswordDialog: current – tylko bieżące hasło, inaczej też nowe i potwierdzenie
bool masterPasswordDialog(QWidget * parent, bool current, QString & currentPassword, QString & newPassword)
{
  Configuration & cfg = config();
  CustomDialog d(parent, tr("Master password"));
  QLineEdit * currentEdit = d.addEdit(tr("&Current master password:"), true);
  currentEdit->setEnabled(current || cfg.UseMasterPassword);
  QLineEdit * newEdit = current ? nullptr : d.addEdit(tr("&New master password:"), true);
  QLineEdit * confirmEdit = current ? nullptr : d.addEdit(tr("&Re-enter master password:"), true);
  if (newEdit && !cfg.UseMasterPassword)
    newEdit->setFocus();
  d.CanSubmit = [&] {
    return (!cfg.UseMasterPassword || Passwords::quality(currentEdit->text()) >= 0) &&
           (!newEdit || Passwords::quality(newEdit->text()) >= 0) && (!confirmEdit || Passwords::quality(confirmEdit->text()) >= 0);
  };
  d.Validate = [&] {
    if (cfg.UseMasterPassword && !Passwords::verify(currentEdit->text(), cfg.MasterPasswordVerifier.toLatin1()))
    {
      message(&d, QMessageBox::Critical, tr("You did not enter the correct current master password."));
      currentEdit->setFocus();
      currentEdit->selectAll();
      return false;
    }
    if (newEdit)
    {
      if (newEdit->text() != confirmEdit->text())
      {
        message(&d, QMessageBox::Critical, tr("New and re-entered master passwords are not the same."));
        confirmEdit->setFocus();
        confirmEdit->selectAll();
        return false;
      }
      if (Passwords::quality(newEdit->text()) == 0)
      {
        const QString text = tr("Your password is too simple and may not provide enough security against dictionary or brute "
                                "force attacks.\nAre you sure you want to use it?\n\nNote: good passwords have at least six "
                                "characters and contain both lowercase and uppercase letters, numbers and special characters, "
                                "such as delimiters, symbols, letters with accent, etc.");
        QMessageBox box(QMessageBox::Warning, QCoreApplication::applicationName(),
                        "<b>" + text.section("\n\n", 0, 0).toHtmlEscaped().replace("\n", "<br>") + "</b>",
                        QMessageBox::Ok | QMessageBox::Cancel, &d);
        box.setInformativeText(text.section("\n\n", 1));
        if (box.exec() != QMessageBox::Ok)
        {
          newEdit->setFocus();
          newEdit->selectAll();
          return false;
        }
      }
    }
    return true;
  };
  if (d.run() != QDialog::Accepted)
    return false;
  if (currentEdit->isEnabled())
    currentPassword = currentEdit->text();
  if (newEdit)
    newPassword = newEdit->text();
  return true;
}

void changeWithMessage(QWidget * parent, const QString & newPassword, const QString & text)
{
  QStringList errors;
  config().changeMasterPassword(newPassword, errors);
  if (errors.isEmpty())
    message(parent, QMessageBox::Information, text);
  else
  {
    QMessageBox box(QMessageBox::Warning, QCoreApplication::applicationName(),
                    tr("%1\n\nThere were some errors when encrypting passwords using new master password or decrypting "
                       "passwords.").arg(text), QMessageBox::Ok, parent);
    box.setDetailedText(errors.join('\n'));
    box.exec();
  }
}

} // namespace

QString PasswordDialogs::askMasterPassword(QWidget * parent)
{
  QString current, unused;
  if (!masterPasswordDialog(parent, true, current, unused))
    return {};
  config().setMasterPassword(current);
  return current;
}

bool PasswordDialogs::changeMasterPassword(QWidget * parent, QString & newPassword)
{
  QString current;
  if (!masterPasswordDialog(parent, false, current, newPassword))
    return false;
  if (config().UseMasterPassword)
    config().setMasterPassword(current);   // do odszyfrowania haseł przed przeszyfrowaniem
  return true;
}

void PasswordDialogs::useMasterPassword(QWidget * parent, bool on)
{
  if (on == config().UseMasterPassword)
    return;
  if (on)
  {
    QString p;
    if (changeMasterPassword(parent, p))
      changeWithMessage(parent, p, tr("Master password successfully set.\n\nYour stored passwords are secured by AES "
                                      "cipher now."));
  }
  else if (!askMasterPassword(parent).isEmpty())
    changeWithMessage(parent, QString(), tr("You have deleted your master password.\n\nYour stored passwords are not "
                                            "secured now."));
}

void PasswordDialogs::setMasterPassword(QWidget * parent)
{
  QString p;
  if (changeMasterPassword(parent, p))
    changeWithMessage(parent, p, tr("Master password successfully changed."));
}

bool PasswordDialogs::saveSession(QWidget * parent, QString & name, bool & savePassword, bool canSavePassword,
                                  bool notRecommended, const QStringList & folders)
{
  CustomDialog d(parent, tr("Save session as site"));
  QLineEdit * nameEdit = d.addEdit(tr("&Site name:"), false);
  QComboBox * folderCombo = d.addCombo(tr("&Folder:"));
  const QString root = tr("<none>");   // SAVE_SESSION_ROOT_FOLDER2
  folderCombo->addItem(root);
  folderCombo->addItems(folders);
  nameEdit->setText(name.section('/', -1));
  const QString folder = name.contains('/') ? name.section('/', 0, -2) : QString();
  folderCombo->setEditText(folder.isEmpty() ? root : folder);
  QCheckBox * passwordCheck = d.addCheck(notRecommended ? tr("Save &password (not recommended)")
                                         : config().UseMasterPassword ? tr("Save &password (protected by master password)")
                                                                      : tr("Save &password"));
  passwordCheck->setChecked(savePassword);
  passwordCheck->setEnabled(canSavePassword);
  QCheckBox * shortcut = d.addCheck(tr("&Create desktop shortcut"));
  shortcut->setEnabled(false);
  d.CanSubmit = [&] { return !nameEdit->text().trimmed().isEmpty(); };
  d.Validate = [&] {
    // Zapis hasła przy haśle głównym: hasło główne potrzebne teraz (AskForMasterPasswordIfNotSet)
    if (passwordCheck->isEnabled() && passwordCheck->isChecked() && config().UseMasterPassword &&
        config().masterPassword(false).isEmpty() && askMasterPassword(&d).isEmpty())
      return false;
    return true;
  };
  nameEdit->selectAll();
  if (d.run() != QDialog::Accepted)
    return false;
  const QString f = folderCombo->currentText().trimmed();
  name = (f.isEmpty() || f == root ? QString() : f + '/') + nameEdit->text().trimmed();
  savePassword = passwordCheck->isEnabled() && passwordCheck->isChecked();
  return true;
}
