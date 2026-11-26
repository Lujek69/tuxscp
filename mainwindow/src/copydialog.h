// SPDX-License-Identifier: GPL-3.0-or-later
// Okno Upload/Download – układ z upstream/source/forms/Copy.dfm,
// oraz okno postępu transferu na pierwszym planie (Progress.dfm, uproszczone).
#pragma once

#include "copyparam.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QProgressBar;
class TransferQueue;

class CopyDialog : public QDialog
{
  Q_OBJECT
public:
  // toRemote = Upload; names = nazwy wybranych plików (do napisu "Upload file 'x' …")
  CopyDialog(bool toRemote, bool move, const QStringList & names, const QString & targetDir,
             const CopyParam & params, int protocol, QWidget * parent = nullptr);

  QString targetDirectory() const;
  bool background() const;
  void setBackground(bool on);
  CopyParam params() const { return FParams; }

private:
  void updateSettings();

  bool FToRemote;
  CopyParam FParams;
  int FAttrs;
  class QLabel * FSettingsLabel;
  QComboBox * FDirectoryEdit;
  QCheckBox * FQueueCheck;
};

// Postęp transferu na pierwszym planie, powiązany z elementem kolejki
class ProgressDialog : public QDialog
{
  Q_OBJECT
public:
  ProgressDialog(TransferQueue * queue, int itemId, QWidget * parent = nullptr);

private:
  void update();

  TransferQueue * FQueue;
  int FItemId;
  QLabel * FFileLabel;
  QLabel * FTargetLabel;
  QProgressBar * FFileBar;
  QProgressBar * FTotalBar;
  QLabel * FBytesLabel;
  QLabel * FSpeedLabel;
  QLabel * FTimeLabel;
};
