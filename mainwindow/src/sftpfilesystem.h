// SPDX-License-Identifier: GPL-3.0-or-later
// System plików SFTP na libssh. Cała praca z libssh odbywa się w osobnym wątku
// (SftpWorker), a SftpFileSystem żyje w wątku GUI i tylko przekazuje polecenia.
// Docelowo zastąpi go rdzeń WinSCP (TSFTPFileSystem) za tym samym interfejsem.
#pragma once

#include "filesystem.h"
#include "sessiondata.h"

class QThread;
class SftpWorker;

struct RemoteEntry  // bez QIcon – ikony tworzy wątek GUI
{
  QString Name;
  bool IsDir = false;
  bool IsLink = false;
  qint64 Size = 0;
  qint64 MTime = 0;
  quint32 Mode = 0;
  QString Owner;
  QString Group;
  QString LinkTarget;
};

Q_DECLARE_METATYPE(RemoteEntry)

class SftpFileSystem : public FileSystem
{
  Q_OBJECT
public:
  explicit SftpFileSystem(QWidget * dialogParent, QObject * parent = nullptr);
  ~SftpFileSystem() override;

  void open(const SessionData & data);
  void close();

  bool isLocal() const override { return false; }
  QString homeDirectory() const override { return FHome; }
  void list(const QString & path) override;

  const SessionData & session() const { return FSession; }
  QString protocolName() const { return FProtocolName; }

  // Pytania do użytkownika, wywoływane z wątku roboczego (BlockingQueuedConnection)
  Q_INVOKABLE int askHostKey(const QString & host, const QString & keyType, const QString & fingerprint,
                             bool changed);
  Q_INVOKABLE QString askPassword(const QString & title, const QString & prompt, bool echo);

signals:
  void progress(const QString & message);
  void opened(const QString & home);
  void openFailed(const QString & message);
  void connectionLost(const QString & message);

private:
  void onListed(const QString & path, const QVector<RemoteEntry> & entries);

  QWidget * FDialogParent;
  QThread * FThread;
  SftpWorker * FWorker;
  SessionData FSession;
  QString FHome;
  QString FProtocolName;
};
