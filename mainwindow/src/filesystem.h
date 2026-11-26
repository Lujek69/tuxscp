// SPDX-License-Identifier: GPL-3.0-or-later
// Wspólny interfejs systemu plików dla paneli.
// Odpowiednik TCustomFileSystem z rdzenia WinSCP – panel nie wie, czy pod spodem
// jest dysk lokalny, libssh, czy (w przyszłości) przeniesiony rdzeń WinSCP.
#pragma once

#include "dirmodel.h"

#include <QImage>
#include <QObject>
#include <QVector>
#include <atomic>
#include <memory>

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
                         bool addXToDirectories, const QString & owner = QString(), const QString & group = QString()) = 0;
  // Właściciel/grupa we Właściwościach (fcChangeOwner/fcChangeGroup) i lista grup (LookupUsersGroups)
  virtual bool canChangeOwner() const { return false; }
  virtual QStringList userGroups() { return {}; }
  // Rozmiar katalogów (przycisk "Calculate" w Properties) – wynik sygnałem sizeCalculated
  virtual int calculateSize(const QStringList & paths) = 0;
  // Dowiązanie (Symlink.dfm): link wskazuje na target; hard – dowiązanie twarde
  virtual int createLink(const QString & link, const QString & target, bool hard) = 0;
  virtual bool usesTrash() const { return false; }
  // Miniatury (widok dvsThumbnail): obrazy z katalogu dir w rozmiarze size px, wynik sygnałem
  // thumbnailReady; nowe żądanie i cancelThumbnails przerywają poprzednie
  virtual void requestThumbnails(const QString & dir, const QStringList & names, int size)
  { Q_UNUSED(dir); Q_UNUSED(names); Q_UNUSED(size); }
  virtual void cancelThumbnails() {}

  static QString parentOf(const QString & path);
  // Miniatura z pliku graficznego (proporcje zachowane, najwyżej size×size); pusta, gdy to nie obraz
  static QImage thumbnailFromFile(const QString & file, int size);
  static bool isThumbnailCandidate(const QString & name);   // rozszerzenie obsługiwane przez QImageReader
  static QString join(const QString & dir, const QString & name);

signals:
  void listed(const QString & path, const QVector<DirEntry> & entries);
  void failed(const QString & path, const QString & message);
  void operationFinished(int id, const QString & error);
  void sizeCalculated(int id, qint64 bytes, int files, int directories);
  void thumbnailReady(const QString & dir, const QString & name, const QImage & image);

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
                 bool addXToDirectories, const QString & owner = QString(), const QString & group = QString()) override;
  int calculateSize(const QStringList & paths) override;
  int createLink(const QString & link, const QString & target, bool hard) override;
  bool usesTrash() const override;   // DeleteToRecycleBin
  void requestThumbnails(const QString & dir, const QStringList & names, int size) override;
  void cancelThumbnails() override;

private:
  std::shared_ptr<std::atomic<int>> FThumbGeneration = std::make_shared<std::atomic<int>>(0);
  int finish(const QString & error);   // emituje operationFinished asynchronicznie
};
