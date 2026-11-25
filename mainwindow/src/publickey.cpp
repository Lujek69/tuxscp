// SPDX-License-Identifier: GPL-3.0-or-later
#include "publickey.h"

#include "authenticate.h"
#include "config.h"
#include "msgdlg.h"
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
#include <QPointer>

#include <memory>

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
