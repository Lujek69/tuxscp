// SPDX-License-Identifier: GPL-3.0-or-later
// Okna operacji na plikach: ramka uprawnień (Rights.dfm), Create folder
// (CreateDirectory.dfm) i Properties (Properties.dfm, karta Common).
#pragma once

#include "dirmodel.h"

#include <QDialog>
class QComboBox;
#include <QWidget>

class FileSystem;
class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;

class RightsFrame : public QWidget
{
  Q_OBJECT
public:
  explicit RightsFrame(QWidget * parent = nullptr);

  // Kilka plików: bity różniące się między plikami są "szare" (bez zmian)
  void setModes(const QList<quint32> & modes);
  quint32 setBits() const;     // bity do ustawienia
  quint32 clearBits() const;   // bity do wyczyszczenia
  bool isChanged() const;
  void setDirectoriesXVisible(bool visible);
  bool addXToDirectories() const;
  void setAddXToDirectories(bool on);

signals:
  void changed();

private:
  void syncOctal();
  void octalEdited();

  QCheckBox * FChecks[12];   // kolejność bitów: 04000 02000 01000 0400 … 01
  QLineEdit * FOctalEdit;
  QCheckBox * FDirectoriesX;
  QList<quint32> FOriginal;
  bool FUpdating = false;
};

class CreateDirectoryDialog : public QDialog
{
  Q_OBJECT
public:
  CreateDirectoryDialog(bool remote, QWidget * parent = nullptr);
  QString name() const;
  int mode() const;   // -1 = bez jawnych uprawnień

private:
  QLineEdit * FNameEdit;
  QCheckBox * FSetRights = nullptr;
  RightsFrame * FRights = nullptr;
};

class PropertiesDialog : public QDialog
{
  Q_OBJECT
public:
  PropertiesDialog(FileSystem * fs, const QString & directory, const QList<DirEntry> & entries,
                   QWidget * parent = nullptr);

  quint32 setBits() const;
  quint32 clearBits() const;
  bool recursive() const;
  bool addXToDirectories() const;
  bool isChanged() const;
  QString owner() const;   // zmieniony właściciel/grupa, inaczej pusty
  QString group() const;

private:
  FileSystem * FFs;
  QComboBox * FOwner = nullptr;
  QComboBox * FGroup = nullptr;
  QString FOwnerInitial, FGroupInitial;
  QStringList FPaths;
  RightsFrame * FRights;
  QCheckBox * FRecursive = nullptr;
  QLineEdit * FSizeLabel;
  int FCalcId = 0;
};
