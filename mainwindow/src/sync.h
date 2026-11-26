// SPDX-License-Identifier: GPL-3.0-or-later
// Synchronizacja katalogów – port logiki TTerminal::SynchronizeCollect
// (SynchronizedFileCheckModified / SynchronizedFileNewOrModified z core/Terminal.cpp).
// Lewa strona = katalog lokalny, prawa = zdalny.
#pragma once

#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>

struct SyncParams
{
  enum Mode { Remote = 0, Local = 1, Both = 2 };   // TSynchronizeMode: smRemote, smLocal, smBoth
  int Mode = Remote;
  bool Delete = false;          // spDelete
  bool ExistingOnly = false;    // spExistingOnly
  bool PreviewChanges = true;   // spPreviewChanges
  bool ByTime = true;           // !spNotByTime
  bool BySize = false;          // spBySize
  bool CaseSensitive = false;   // spCaseSensitive
  bool ByChecksum = false;      // spByChecksum
  bool Mirror = false;          // spMirror ("Mirror files")
  bool Timestamp = false;       // spTimestamp ("Synchronize timestamps")
  QStringList Selected;         // spSelectedOnly: nazwy na najwyższym poziomie (puste = wszystko)
  bool NoRecurse = false;       // spNoRecurse: bez wchodzenia do podkatalogów istniejących po obu stronach
  bool SubDirs = true;          // spSubDirs: nowe katalogi przesyłane w całości (przy NoRecurse)
  QString IncludeFileMask;      // maska z parametrów kopiowania (CopyParam->AllowTransfer przy porównaniu)
};
Q_DECLARE_METATYPE(SyncParams)

struct SyncFileInfo
{
  QString Name;
  bool IsDir = false;
  qint64 Size = 0;
  qint64 MTime = 0;   // sekundy od epoki
  int Precision = 0;  // 0 sekundy, 1 minuty, 2 dni (LIST na FTP) – TModificationFmt
};

struct SyncItem
{
  // TSynchronizeChecklist::TAction
  enum Action { None = 0, UploadNew, DownloadNew, UploadUpdate, DownloadUpdate, DeleteRemote, DeleteLocal };
  Action Act = None;
  bool Checked = false;
  bool IsDir = false;
  QString Name;
  QString LocalDir;
  QString RemoteDir;
  bool HasLocal = false;
  qint64 LocalSize = 0;
  qint64 LocalTime = 0;
  bool HasRemote = false;
  qint64 RemoteSize = 0;
  qint64 RemoteTime = 0;
  int RemotePrecision = 0;

  QString localPath() const;
  QString remotePath() const;
  bool isUpload() const { return Act == UploadNew || Act == UploadUpdate; }
  bool isDownload() const { return Act == DownloadNew || Act == DownloadUpdate; }
  qint64 transferSize() const;
  static QString actionText(Action a);   // SYNCHRONIZE_CHECKLIST_*
  static Action reversed(Action a, bool hasLocal, bool hasRemote);
};
Q_DECLARE_METATYPE(SyncItem)

using SyncLister = std::function<bool(const QString & dir, QVector<SyncFileInfo> & out, QString & error)>;
// spByChecksum: czy pliki mają tę samą sumę kontrolną (false = nie udało się policzyć)
using SyncChecksum = std::function<bool(const QString & localFile, const QString & remoteFile, bool & same)>;

// Zbiera listę kontrolną. listLocal/listRemote wywoływane w wątku, w którym działa funkcja.
// Zwraca false przy błędzie (error) albo anulowaniu (canceled() == true).
bool collectSynchronization(const SyncParams & params, const QString & localDir, const QString & remoteDir,
                            const SyncLister & listLocal, const SyncLister & listRemote,
                            const std::function<bool()> & canceled, QVector<SyncItem> & out, QString & error,
                            const SyncChecksum & sameChecksum = {});

bool listLocalDirectory(const QString & dir, QVector<SyncFileInfo> & out, QString & error);
