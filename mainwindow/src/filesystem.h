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

  // Operacje na plikach – asynchronicznie, wynik sygnałem operationFinished(id, błąd)
  virtual int remove(const QStringList & paths) = 0;
  virtual int rename(const QString & from, const QString & to) = 0;
  virtual int createDirectory(const QString & path, int mode) = 0;      // mode < 0 = domyślne
  // chmod: bity z setBits ustawiane, z clearBits czyszczone (stan "szary" = bez zmian)
  virtual int changeMode(const QStringList & paths, quint32 setBits, quint32 clearBits, bool recursive,
                         bool addXToDirectories) = 0;
  // Rozmiar katalogów (przycisk "Calculate" w Properties) – wynik sygnałem sizeCalculated
  virtual int calculateSize(const QStringList & paths) = 0;
  // Dowiązanie (Symlink.dfm): link wskazuje na target; hard – dowiązanie twarde
  virtual int createLink(const QString & link, const QString & target, bool hard) = 0;
  virtual bool usesTrash() const { return false; }

  static QString parentOf(const QString & path);
  static QString join(const QString & dir, const QString & name);

signals:
  void listed(const QString & path, const QVector<DirEntry> & entries);
  void failed(const QString & path, const QString & message);
  void operationFinished(int id, const QString & error);
  void sizeCalculated(int id, qint64 bytes, int files, int directories);

protected:
  int nextOperationId() { return FNextOp++; }

private:
  int FNextOp = 1;
};

class LocalFileSystem : public FileSystem
{
  Q_OBJECT
public:
  using FileSystem::FileSystem;
  bool isLocal() const override { return true; }
  QString homeDirectory() const override;
  void list(const QString & path) override;
  int remove(const QStringList & paths) override;
  int rename(const QString & from, const QString & to) override;
  int createDirectory(const QString & path, int mode) override;
  int changeMode(const QStringList & paths, quint32 setBits, quint32 clearBits, bool recursive,
                 bool addXToDirectories) override;
  int calculateSize(const QStringList & paths) override;
  int createLink(const QString & link, const QString & target, bool hard) override;
  bool usesTrash() const override;   // DeleteToRecycleBin

private:
  int finish(const QString & error);   // emituje operationFinished asynchronicznie
};
