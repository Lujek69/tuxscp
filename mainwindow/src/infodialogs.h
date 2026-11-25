// SPDX-License-Identifier: GPL-3.0-or-later
// Okna "Informacje o serwerze/protokole" (TFileSystemInfoDialog, FileSystemInfo.dfm),
// "O programie" (TAboutDialog, About.dfm) i "Licencja" (TLicenseDialog, License.dfm).
#pragma once

#include <QString>

class QWidget;
class RemoteFileSystem;

namespace InfoDialogs
{
  void fileSystemInfo(QWidget * parent, RemoteFileSystem * fs, const QString & currentPath);
  void about(QWidget * parent);
  void license(QWidget * parent);
}
