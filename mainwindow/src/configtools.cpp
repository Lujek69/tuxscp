// SPDX-License-Identifier: GPL-3.0-or-later
#include "configtools.h"

#include "anchors.h"
#include "config.h"
#include "dfmform.h"
#include "msgdlg.h"

#include <QAbstractButton>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QTreeWidget>

#include <functional>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("ConfigTools", s); }

const QString AppName = QStringLiteral("LinuxSCP");

// EXPORT_CONF_FILTER w zapisie Delphi "Opis|wzorce|…" → filtr Qt
QString iniFilter()
{
  const QStringList parts = tr("INI files (*.ini)|*.ini|All files (*.*)|*.*").split('|');
  QStringList filters;
  for (int i = 0; i + 1 < parts.size(); i += 2)
    filters << QString(parts[i]).replace(';', ' ').replace("(*.*)", "(*)");
  return filters.join(";;");
}

// GetDefaultIniFileExportPath: katalog domowy + nazwa pliku INI
QString defaultExportPath()
{
  return QDir::home().filePath(QFileInfo(Configuration::iniPath()).fileName());
}

} // namespace

void ConfigTools::exportConfiguration(QWidget * parent)
{
  const QString file = QFileDialog::getSaveFileName(parent, tr("Select file to export configuration to"),
                                                    defaultExportPath(), iniFilter());
  if (file.isEmpty())
    return;
  config().save();
  if (QFile::exists(file) && QFileInfo(file).canonicalFilePath() != QFileInfo(Configuration::iniPath()).canonicalFilePath())
    QFile::remove(file);
  if (!QFile::copy(Configuration::iniPath(), file))
    MessageDlg::operationError(parent, tr("Cannot write to file '%1'.").arg(file));
}

bool ConfigTools::importConfiguration(QWidget * parent)
{
  // IMPORT_CONFIGURATION2
  QString text = tr("Restore configuration from a backup?\n\nImporting configuration will overwrite all your preferences "
                    "and sites. WinSCP will be restarted with the new configuration. Consider saving your work and "
                    "creating backup of your current configuration.");
  text.replace("WinSCP", AppName);
  if (MessageDlg::show(parent, MessageDlg::mainInstruction(text.section("\n\n", 0, 0)) + "\n\n" + text.section("\n\n", 1),
                       MessageDlg::Warning, MessageDlg::OK | MessageDlg::Cancel) != MessageDlg::OK)
    return false;
  const QString file = QFileDialog::getOpenFileName(parent, tr("Select file to import configuration from"),
                                                    defaultExportPath(), iniFilter());
  if (file.isEmpty())
    return false;
  const QString ini = Configuration::iniPath();
  if (QFileInfo(file).canonicalFilePath() != QFileInfo(ini).canonicalFilePath())
  {
    QDir().mkpath(QFileInfo(ini).path());
    QFile::remove(ini + ".bak");
    QFile::rename(ini, ini + ".bak");   // poprzednia konfiguracja obok (na wszelki wypadek)
    if (!QFile::copy(file, ini))
    {
      QFile::rename(ini + ".bak", ini);
      MessageDlg::operationError(parent, tr("Cannot read '%1'.").arg(file));
      return false;
    }
    QFile(ini).setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
  }
  config().load();   // bez zapisu starej konfiguracji przy wyjściu
  // ExecuteSelf + TerminateApplication: nowa instancja (w AppImage – sam plik AppImage)
  const QString exe = qEnvironmentVariableIsSet("APPIMAGE") ? qEnvironmentVariable("APPIMAGE")
                                                              : QCoreApplication::applicationFilePath();
  QProcess::startDetached(exe, {});
  QCoreApplication::exit(0);
  return true;
}

bool ConfigTools::cleanup(QWidget * parent)
{
  QDialog d(parent);
  DfmForm::build(&d, ":/forms/Cleanup.json");
  d.findChild<QWidget *>("HelpButton")->setEnabled(false);
  auto * list = d.findChild<QTreeWidget *>("DataListView");
  auto * ok = d.findChild<QPushButton *>("OKButton");
  {
    // Tłumaczenie opisu jest dłuższe niż angielski tekst w .dfm: opis wyższy, lista niżej, okno wyższe
    auto * label = d.findChild<QLabel *>("Label1");
    AnchorHost * host = nullptr;
    for (QObject * o : d.children())
      if ((host = dynamic_cast<AnchorHost *>(o)))
        break;
    const int needed = label->heightForWidth(label->width());
    const int delta = host ? needed - host->designRect(label).height() : 0;
    if (delta > 0)
    {
      const QRect lr = host->designRect(label);
      host->setDesignRect(label, QRect(lr.x(), lr.y(), lr.width(), needed));
      const QRect r = host->designRect(list);
      host->setDesignRect(list, QRect(r.x(), r.y() + delta, r.width(), r.height() - delta));
      d.resize(d.width(), d.height() + delta);
    }
  }

  struct Location { QString Caption, Path; std::function<bool()> Clean; QString Error; };
  QList<Location> locations;
  const QString ini = Configuration::iniPath();
  if (QFile::exists(ini))
    locations.append({tr("Configuration INI file"), ini, [ini] { return QFile::remove(ini); },
                      tr("Error cleaning up INI file.")});
  const QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
  if (QDir(cache).exists() && !QDir(cache).isEmpty())
    locations.append({tr("Caches"), cache, [cache] { return QDir(cache).removeRecursively(); },
                      tr("Error cleaning up caches.")});
  if (!config().findTemporaryFolders().isEmpty())
    locations.append({tr("Temporary folders"), config().expandedTemporaryDirectory() + "/scp*", [] {
                        bool all = true;
                        for (const QString & f : config().findTemporaryFolders())
                          all = QDir(f).removeRecursively() && all;
                        return all;
                      },
                      tr("Some of the temporary folders have not been deleted. If you have some files stored in them "
                         "still opened, close them and try again.")});
  for (const Location & l : std::as_const(locations))
  {
    auto * item = new QTreeWidgetItem(list, {l.Caption, l.Path});
    item->setCheckState(0, Qt::Unchecked);
    item->setToolTip(0, QString("%1\n%2").arg(l.Caption, l.Path));
  }
  list->header()->resizeSections(QHeaderView::ResizeToContents);
  auto update = [list, ok] {
    bool any = false;
    for (int i = 0; i < list->topLevelItemCount(); ++i)
      any = any || list->topLevelItem(i)->checkState(0) == Qt::Checked;
    ok->setEnabled(any);
  };
  QObject::connect(list, &QTreeWidget::itemChanged, &d, update);
  // CheckAllButtonClick: zaznacz/odznacz wszystko
  QObject::connect(d.findChild<QAbstractButton *>("CheckAllButton"), &QAbstractButton::clicked, &d, [list, update] {
    bool anyUnchecked = false;
    for (int i = 0; i < list->topLevelItemCount(); ++i)
      anyUnchecked = anyUnchecked || list->topLevelItem(i)->checkState(0) != Qt::Checked;
    for (int i = 0; i < list->topLevelItemCount(); ++i)
      list->topLevelItem(i)->setCheckState(0, anyUnchecked ? Qt::Checked : Qt::Unchecked);
    update();
  });
  update();
  if (d.exec() != QDialog::Accepted)
    return false;

  bool any = false;
  for (int i = 0; i < list->topLevelItemCount(); ++i)
    if (list->topLevelItem(i)->checkState(0) == Qt::Checked)
    {
      any = true;
      if (!locations[i].Clean())
        MessageDlg::error(&d, locations[i].Error);
    }
  if (any)
    config().load();   // usunięty plik INI – w pamięci ustawienia domyślne (nie zapisze się z powrotem stary)
  return any;
}
