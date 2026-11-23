// SPDX-License-Identifier: GPL-3.0-or-later
// Wspólny interfejs systemu plików dla paneli.
// Odpowiednik TCustomFileSystem z rdzenia WinSCP – panel nie wie, czy pod spodem
// jest dysk lokalny, libssh, czy (w przyszłości) przeniesiony rdzeń WinSCP.
#pragma once

#include "dirmodel.h"

#include <QObject>
#include <QVector>

class FileSystem : public QObject
{
  Q_OBJECT
public:
  using QObject::QObject;

  virtual bool isLocal() const = 0;
  virtual QString homeDirectory() const = 0;
  // Asynchronicznie: wynik przychodzi sygnałem listed() albo failed()
  virtual void list(const QString & path) = 0;

  static QString parentOf(const QString & path);
  static QString join(const QString & dir, const QString & name);

signals:
  void listed(const QString & path, const QVector<DirEntry> & entries);
  void failed(const QString & path, const QString & message);
};

class LocalFileSystem : public FileSystem
{
  Q_OBJECT
public:
  using FileSystem::FileSystem;
  bool isLocal() const override { return true; }
  QString homeDirectory() const override;
  void list(const QString & path) override;
};
