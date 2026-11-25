// SPDX-License-Identifier: GPL-3.0-or-later
#include "integration.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("Integration", s); }

const QStringList Schemes = {"sftp", "scp", "ftp", "ftps", "ftpes", "dav", "davs", "s3"};

QString applicationsDir()
{
  return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/applications";
}

// Ikona programu w ~/.local/share/icons, gdy program nie jest zainstalowany z paczki (AppImage, budowanie)
QString iconName()
{
  if (QFile::exists("/usr/share/icons/hicolor/256x256/apps/tuxscp.png"))
    return "tuxscp";
  const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/icons/hicolor/256x256/apps";
  QDir().mkpath(dir);
  const QString file = dir + "/tuxscp.png";
  if (!QFile::exists(file))
    QFile::copy(":/icons/tuxscp-256.png", file);
  QFile(file).setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther);
  return "tuxscp";
}

QString desktopEntry(bool urlHandler)
{
  QString e = "[Desktop Entry]\nType=Application\nVersion=1.0\nName=TuxSCP\n"
              "GenericName=SFTP, SCP, FTP, WebDAV and S3 client\n"
              "GenericName[pl]=Klient SFTP, SCP, FTP, WebDAV i S3\n"
              "Comment=Transfer files between local and remote computers (Linux port of WinSCP)\n"
              "Comment[pl]=Przesyłanie plików między komputerem lokalnym a zdalnym (port WinSCP na Linuksa)\n";
  e += QString("Exec=\"%1\" %u\nIcon=%2\nTerminal=false\nCategories=Network;FileTransfer;Qt;\nStartupWMClass=tuxscp\n")
         .arg(Integration::executable(), iconName());
  if (urlHandler)
  {
    QStringList mime;
    for (const QString & s : Schemes)
      mime << "x-scheme-handler/" + s;
    e += "MimeType=" + mime.join(';') + ";\n";
  }
  return e;
}

bool writeFile(const QString & path, const QString & text, bool executable, QString & message)
{
  QDir().mkpath(QFileInfo(path).path());
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(text.toUtf8()) < 0)
  {
    message = tr("Cannot write to file '%1'.").arg(path);
    return false;
  }
  f.close();
  QFileDevice::Permissions p = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther;
  if (executable)
    p |= QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther;
  f.setPermissions(p);
  return true;
}

} // namespace

QString Integration::executable()
{
  return qEnvironmentVariableIsSet("APPIMAGE") ? qEnvironmentVariable("APPIMAGE") : QCoreApplication::applicationFilePath();
}

bool Integration::createDesktopIcon(QString & message)
{
  const QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
  const QString file = desktop + "/tuxscp.desktop";
  if (!writeFile(file, desktopEntry(false), true, message))
    return false;
  // GNOME: uruchamianie ikon z pulpitu wymaga zaufania do pliku
  if (!QStandardPaths::findExecutable("gio").isEmpty())
    QProcess::execute("gio", {"set", file, "metadata::trusted", "true"});
  message = tr("Desktop icon was created: %1").arg(file);
  return true;
}

bool Integration::registerUrlHandlers(QString & message)
{
  // Wpis użytkownika (nadpisuje systemowy z paczki) z bieżącą ścieżką programu i typami adresów
  const QString file = applicationsDir() + "/tuxscp.desktop";
  if (!writeFile(file, desktopEntry(true), false, message))
    return false;
  if (QStandardPaths::findExecutable("xdg-mime").isEmpty())
  {
    message = tr("Cannot find the \"xdg-mime\" program (package xdg-utils).");
    return false;
  }
  for (const QString & s : Schemes)
    if (QProcess::execute("xdg-mime", {"default", "tuxscp.desktop", "x-scheme-handler/" + s}) != 0)
    {
      message = tr("Cannot register the program for \"%1\" addresses.").arg(s + "://");
      return false;
    }
  if (!QStandardPaths::findExecutable("update-desktop-database").isEmpty())
    QProcess::execute("update-desktop-database", {applicationsDir()});
  message = tr("TuxSCP now handles these addresses: %1").arg(QStringList(Schemes).replaceInStrings(QRegularExpression("$"), "://").join(", "));
  return true;
}

bool Integration::addToSearchPath(QString & message)
{
  const QString bin = QDir::homePath() + "/.local/bin";
  QDir().mkpath(bin);
  const QString link = bin + "/tuxscp";
  const QFileInfo existing(link);
  if (existing.exists() || existing.isSymLink())
  {
    if (!existing.isSymLink())
    {
      message = tr("File '%1' already exists.").arg(link);
      return false;
    }
    QFile::remove(link);
  }
  if (!QFile::link(executable(), link))
  {
    message = tr("Cannot create link '%1'.").arg(link);
    return false;
  }
  const bool inPath = qEnvironmentVariable("PATH").split(':').contains(bin);
  message = tr("Link '%1' was created.").arg(link) +
            (inPath ? QString() : "\n\n" + tr("Add \"%1\" to the PATH environment variable to run the program as \"tuxscp\".").arg(bin));
  return true;
}
