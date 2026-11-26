// SPDX-License-Identifier: GPL-3.0-or-later
#include "publickey.h"

#include "authenticate.h"
#include "config.h"
#include "msgdlg.h"
#include "ppkkey.h"
#include "remotefilesystem.h"
#include "sessiondata.h"
#include "sessionlog.h"
#include "sshconnection.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QInputDialog>
#include <QLineEdit>
#include <QSaveFile>
#include <QPointer>

#include <memory>

#include <libssh/libssh.h>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("PublicKey", s); }

// LOGIN_PUBLIC_KEY_TITLE / LOGIN_PUBLIC_KEY_FILTER
bool selectKey(QWidget * parent, QString & fileName)
{
  QString start = fileName;
  if (start.isEmpty() && QDir(QDir::home().filePath(".ssh")).exists())
    start = QDir::home().filePath(".ssh");
  // Filtr w zapisie Delphi "Opis|wzorce|…" przełożony na filtr Qt; "*.*" = wszystkie pliki (także bez kropki)
  const QStringList parts =
    tr("PuTTY Private Key Files (*.ppk)|*.ppk|All Private Key Files (*.ppk;*.pem;*.key;id_*)|*.ppk;*.pem;*.key;id_*|"
       "All Files (*.*)|*.*").split('|');
  QStringList filters;
  for (int i = 0; i + 1 < parts.size(); i += 2)
  {
    QString desc = parts[i];
    desc.replace(';', ' ').replace("(*.*)", "(*)");
    filters << desc;
  }
  const QString file = QFileDialog::getOpenFileName(parent, tr("Select key to install into server"), start,
                                                    filters.join(";;"), nullptr);
  if (file.isEmpty())
    return false;
  fileName = file;
  return true;
}

// Linia klucza do authorized_keys albo komunikat błędu
bool keyLine(QWidget * parent, const QString & fileName, QString & line, QString & comment)
{
  QString error;
  if (SshConnection::publicKeyLine(fileName, line, comment, error))
    return true;
  MessageDlg::error(parent, error);
  return false;
}

// LOGIN_NOT_OPENSSH: authorized_keys to mechanizm OpenSSH – przy innym serwerze pytanie
bool confirmServer(QWidget * parent, const QString & sshImplementation)
{
  if (sshImplementation.startsWith("OpenSSH", Qt::CaseInsensitive))
    return true;
  const QString text = tr("Install public key to non-OpenSSH server?\n\nInstalling public key is supported for "
                          "OpenSSH server only (authorized_keys file).\n\nYour server is %1.")
                         .arg(sshImplementation);
  return MessageDlg::show(parent, MessageDlg::mainInstruction(text.section("\n\n", 0, 0)) + "\n\n" + text.section("\n\n", 1),
                          MessageDlg::Confirmation, MessageDlg::OK | MessageDlg::Cancel) == MessageDlg::OK;
}

// Uruchomienie operacji w wątku połączenia i czekanie na wynik (TOperationVisualizer – kursor zajętości)
bool install(QWidget * parent, RemoteFileSystem * fs, const QString & line, const QString & comment)
{
  QEventLoop loop;
  QString result, error;
  const int id = fs->uploadPublicKey(line, comment);
  auto c1 = QObject::connect(fs, &RemoteFileSystem::publicKeyInstalled, &loop,
                             [&](int done, const QString & r, const QString & e) {
                               if (done != id)
                                 return;
                               result = r;
                               error = e;
                               loop.quit();
                             });
  auto c2 = QObject::connect(fs, &RemoteFileSystem::connectionLost, &loop, [&](const QString & m) {
    error = m;
    loop.quit();
  });
  QApplication::setOverrideCursor(Qt::BusyCursor);
  loop.exec();
  QApplication::restoreOverrideCursor();
  QObject::disconnect(c1);
  QObject::disconnect(c2);
  if (!error.isEmpty())
  {
    MessageDlg::operationError(parent, error);
    return false;
  }
  MessageDlg::information(parent, result);
  return true;
}

// Okno łączenia nie zamyka się przez close() (reject() oznacza przerwanie) – ukrycie i usunięcie
void dispose(QPointer<AuthenticateDialog> & dlg)
{
  if (!dlg)
    return;
  dlg->hide();
  dlg->deleteLater();
  dlg = nullptr;
}

} // namespace

bool PublicKey::upload(QWidget * parent, RemoteFileSystem * fs, QString & fileName)
{
  if (!selectKey(parent, fileName))
    return false;
  QString line, comment;
  if (keyLine(parent, fileName, line, comment) && confirmServer(parent, fs->sessionInfo().SshImplementation))
    install(parent, fs, line, comment);
  return true;
}

// TSiteAdvancedDialog::PrivateKeyUploadItemClick: tymczasowe połączenie SFTP (bez SCP – brak katalogu
// domowego), okno łączenia z wpisem "Instalowanie klucza publicznego…", po instalacji rozłączenie
bool PublicKey::upload(QWidget * parent, const SessionData & data, QString & fileName)
{
  if (!selectKey(parent, fileName))
    return false;
  QString line, comment;
  if (!keyLine(parent, fileName, line, comment))
    return true;

  SessionData d = data;
  d.Protocol = fsSFTPonly;
  d.RemoteDirectory.clear();
  {
    // Hasła zapisane w stronie (jak MainWindow::openSession); przy haśle głównym – pytanie o nie
    const QString master = d.needsMasterPassword() ? config().masterPassword(true) : QString();
    QString error;
    if (!d.loadPasswords(master, error))
    {
      MessageDlg::operationError(parent, error);
      return true;
    }
  }

  auto fs = std::make_unique<RemoteFileSystem>(parent);
  const auto log = std::make_shared<SessionLog>(d);
  log->addStartupInfo(d);
  fs->setLog(log, QString());
  QPointer<AuthenticateDialog> dlg = new AuthenticateDialog(parent, d.sessionName());
  QObject::connect(fs.get(), &RemoteFileSystem::progress, dlg, &AuthenticateDialog::addLog);
  RemoteFileSystem::Prompter prompter;
  prompter.Password = [dlg](const QString & title, const QString & prompt, bool echo) {
    return dlg ? dlg->prompt(title, prompt, echo, false, nullptr) : QString();
  };
  prompter.Banner = [dlg](const QString & banner, bool & never) { return dlg && dlg->banner(banner, never); };
  fs->setPrompter(prompter);

  QEventLoop loop;
  bool opened = false;
  QString failure;
  QObject::connect(fs.get(), &RemoteFileSystem::opened, &loop, [&] {
    opened = true;
    loop.quit();
  });
  QObject::connect(fs.get(), &RemoteFileSystem::openFailed, &loop, [&](const QString & m) {
    failure = m;
    loop.quit();
  });
  QObject::connect(dlg, &AuthenticateDialog::aborted, &loop, &QEventLoop::quit);
  dlg->show();
  fs->open(d);
  loop.exec();
  QCoreApplication::processEvents();   // informacje o sesji (wersja serwera) przychodzą zaraz po "opened"

  if (opened && dlg)
  {
    fs->setPrompter({});
    dlg->addLog(tr("Installing public key \"%1\"...").arg(comment));
    if (confirmServer(dlg, fs->sessionInfo().SshImplementation))
    {
      dispose(dlg);
      install(parent, fs.get(), line, comment);
    }
  }
  else if (!failure.isEmpty())
  {
    dispose(dlg);
    MessageDlg::operationError(parent, failure);
  }
  dispose(dlg);
  fs->close();
  return true;
}

void PublicKey::display(QWidget * parent, const QString & fileName)
{
  QString line, comment;
  if (!keyLine(parent, fileName, line, comment))
    return;
  MessageDlg::Params p;
  p.MoreMessages = line;
  p.Aliases = {{MessageDlg::Retry, tr("&Copy Key"), [line] { QGuiApplication::clipboard()->setText(line); }}};
  MessageDlg::show(parent, MessageDlg::mainInstruction(tr("Public key for pasting into OpenSSH authorized_keys file:")), MessageDlg::Information,
                   MessageDlg::OK | MessageDlg::Retry, p);
}

bool PublicKey::isPuttyKey(const QString & fileName)
{
  QFile f(fileName);
  return f.open(QIODevice::ReadOnly) && Ppk::isPpk(f.read(64));
}

bool PublicKey::convert(QWidget * parent, const QString & fileName, QString & newFile)
{
  QFile in(fileName);
  if (!in.open(QIODevice::ReadOnly))
  {
    MessageDlg::operationError(parent, QCoreApplication::translate("RemoteWorker", "Unable to load private key file \"%1\".").arg(fileName));
    return false;
  }
  const QByteArray contents = in.readAll();
  const bool fromPpk = Ppk::isPpk(contents);
  const QString keyName = QFileInfo(fileName).fileName();
  auto askPassphrase = [&](QString & pass) {
    bool ok = false;
    pass = QInputDialog::getText(parent, QCoreApplication::translate("Authenticate", "Key passphrase"),
                                 QCoreApplication::translate("Authenticate", "&Passphrase for key '%1':").arg(keyName),
                                 QLineEdit::Password, QString(), &ok);
    return ok;
  };
  QString passphrase, error;
  QByteArray output;
  QString comment;
  if (fromPpk)
  {
    Ppk::Info info;
    if (!Ppk::readInfo(contents, info, error))
    {
      MessageDlg::operationError(parent, error.arg(fileName));
      return false;
    }
    comment = info.Comment;
    QByteArray pem;
    for (;;)
    {
      if (info.Encrypted && !askPassphrase(passphrase))
        return false;
      if (Ppk::toOpenSsh(contents, passphrase, pem, error))
        break;
      MessageDlg::operationError(parent, error.arg(fileName));
      if (!info.Encrypted)
        return false;
    }
    // Zapis przez libssh w formacie OpenSSH (zaszyfrowany tym samym hasłem)
    ssh_key key = nullptr;
    if (ssh_pki_import_privkey_base64(pem.constData(), nullptr, nullptr, nullptr, &key) != SSH_OK)
    {
      MessageDlg::operationError(parent, QCoreApplication::translate("RemoteWorker", "Unable to load private key file \"%1\".").arg(fileName));
      return false;
    }
    char * b64 = nullptr;
    const QByteArray pass = passphrase.toUtf8();
    const int rc = ssh_pki_export_privkey_base64_format(key, passphrase.isEmpty() ? nullptr : pass.constData(), nullptr,
                                                        nullptr, &b64, SSH_FILE_FORMAT_OPENSSH);
    ssh_key_free(key);
    if (rc != SSH_OK || !b64)
      return false;
    output = b64;
    ssh_string_free_char(b64);
  }
  else
  {
    // OpenSSH (także PEM): import przez libssh, eksport bez szyfrowania do pamięci, zapis jako .ppk z hasłem
    ssh_key key = nullptr;
    const QByteArray path = QFile::encodeName(fileName);
    int rc = ssh_pki_import_privkey_file(path.constData(), nullptr, nullptr, nullptr, &key);
    while (rc != SSH_OK)
    {
      if (!askPassphrase(passphrase))
        return false;
      const QByteArray pass = passphrase.toUtf8();
      rc = ssh_pki_import_privkey_file(path.constData(), pass.constData(), nullptr, nullptr, &key);
      if (rc != SSH_OK)
        MessageDlg::operationError(parent, QCoreApplication::translate("RemoteWorker", "Wrong passphrase."));
    }
    char * b64 = nullptr;
    rc = ssh_pki_export_privkey_base64_format(key, nullptr, nullptr, nullptr, &b64, SSH_FILE_FORMAT_OPENSSH);
    ssh_key_free(key);
    if (rc != SSH_OK || !b64)
      return false;
    const QByteArray pem = b64;
    ssh_string_free_char(b64);
    // Komentarz z pliku .pub obok (jak ssh-keygen), inaczej nazwa pliku
    QFile pub(fileName + ".pub");
    if (pub.open(QIODevice::ReadOnly))
      comment = QString::fromUtf8(pub.readAll()).trimmed().section(' ', 2);
    if (comment.isEmpty())
      comment = keyName;
    if (!Ppk::fromOpenSsh(pem, comment, passphrase, output, error))
    {
      MessageDlg::operationError(parent, error.arg(fileName));
      return false;
    }
  }
  // Plik docelowy: obok źródła, "klucz.ppk" albo "klucz" bez rozszerzenia .ppk
  const QFileInfo fi(fileName);
  const QString suggested = fromPpk ? fi.absolutePath() + "/" + fi.completeBaseName()
                                    : fi.absolutePath() + "/" + fi.fileName() + ".ppk";
  newFile = QFileDialog::getSaveFileName(parent, QString(), suggested,
                                         fromPpk ? QString() : QCoreApplication::translate("PublicKey", "PuTTY Private Key Files (*.ppk)"));
  if (newFile.isEmpty())
    return false;
  QSaveFile out(newFile);
  if (!out.open(QIODevice::WriteOnly) || out.write(output) != output.size() ||
      !out.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) || !out.commit())
  {
    MessageDlg::operationError(parent, QCoreApplication::translate("RemoteWorker", "Cannot create file '%1'.").arg(newFile));
    return false;
  }
  return true;
}
