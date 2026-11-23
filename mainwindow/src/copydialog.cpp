// SPDX-License-Identifier: GPL-3.0-or-later
#include "copydialog.h"
#include "anchors.h"
#include "dirmodel.h"
#include "transferqueue.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QGroupBox>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QProgressBar>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

CopyDialog::CopyDialog(bool toRemote, bool move, const QStringList & names, const QString & targetDir,
                       QWidget * parent)
  : QDialog(parent), FToRemote(toRemote)
{
  // COPY_COPY_TOREMOTE / COPY_COPY_TOLOCAL; tytuł: COPY_(COPY|MOVE)_TO(REMOTE|LOCAL)_CAPTION
  const QString op = toRemote ? tr("Upload") : tr("Download");
  setWindowTitle(move ? (toRemote ? tr("Upload and Delete") : tr("Download and Delete")) : op);
  // object CopyDialog: ClientWidth = 567, ClientHeight = 235 (bez ShortCutHintPanel: 197)
  resize(567, 197);
  setMinimumWidth(400);
  setFixedHeight(197);
  auto * a = new AnchorHost(this, {567, 197});

  auto * image = a->place(new QLabel, 8, 11, 32, 32);
  image->setPixmap(QIcon::fromTheme(toRemote ? "document-send" : "emblem-downloads").pixmap(32, 32));

  // COPY_FILE "%s file '%s' to %s:" / COPY_FILES "%s %d files to %s:"
  const QString where = toRemote ? tr("remote directory") : tr("local directory");
  // COPY_FILE(S) / MOVE_FILE(S)
  QString text;
  if (move)
    text = names.size() == 1 ? tr("%1 file '%2' to %3 and delete original:").arg(op, names.first(), where)
                             : tr("%1 %2 files to %3 and delete originals:").arg(op).arg(names.size()).arg(where);
  else
    text = names.size() == 1 ? tr("%1 file '%2' to %3:").arg(op, names.first(), where)
                             : tr("%1 %2 files to %3:").arg(op).arg(names.size()).arg(where);
  auto * label = a->place(new QLabel(text), 46, 8, 513, 15, akLeft | akTop | akRight);
  label->setTextFormat(Qt::PlainText);

  FDirectoryEdit = new QComboBox;
  FDirectoryEdit->setEditable(true);
  // WinSCP pokazuje katalog z maską "*.*"
  FDirectoryEdit->setEditText((targetDir.endsWith('/') ? targetDir : targetDir + '/') + "*.*");
  if (toRemote)
    a->place(FDirectoryEdit, 46, 26, 513, 23, akLeft | akTop | akRight);   // RemoteDirectoryEdit
  else
  {
    a->place(FDirectoryEdit, 46, 26, 427, 23, akLeft | akTop | akRight);   // LocalDirectoryEdit
    auto * browse = a->place(new QPushButton(tr("B&rowse...")), 479, 25, 80, 25, akTop | akRight);
    connect(browse, &QPushButton::clicked, this, [this] {
      const QString d = QFileDialog::getExistingDirectory(this, QString(), targetDirectory());
      if (!d.isEmpty())
        FDirectoryEdit->setEditText(d + "/*.*");
    });
  }

  auto * group = a->place(new QGroupBox(tr("Transfer settings")), 8, 55, 551, 59, akLeft | akTop | akRight);
  auto * ga = new AnchorHost(group, {551, 59});
  ga->place(new QLabel(tr("Default transfer settings")), 9, 20, 533, 35, akLeft | akTop | akRight | akBottom)
    ->setAlignment(Qt::AlignLeft | Qt::AlignTop);

  // QueueCheck2: COPY_QUEUE z COPY_BACKGROUND
  FQueueCheck = a->place(new QCheckBox(tr("%1 (add to transfer queue)").arg(tr("Transfer in &background"))), 10, 120, 317, 17);

  auto * settingsMenu = new QMenu(this);
  settingsMenu->addAction(tr("&Default"))->setEnabled(false);
  auto * settings = a->place(new QToolButton, 8, 143, 175, 25);
  settings->setText(tr("Transfer settin&gs..."));
  settings->setMenu(settingsMenu);
  settings->setPopupMode(QToolButton::MenuButtonPopup);
  settings->setEnabled(false);  // okno ustawień transferu – jeszcze nie przeniesione

  auto * ok = a->place(new QPushButton(tr("OK")), 307, 143, 80, 25, akTop | akRight);
  ok->setDefault(true);
  connect(ok, &QPushButton::clicked, this, &QDialog::accept);
  auto * cancel = a->place(new QPushButton(tr("Cancel")), 393, 143, 80, 25, akTop | akRight);
  connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
  a->place(new QPushButton(tr("&Help")), 479, 143, 80, 25, akTop | akRight)->setEnabled(false);

  a->place(new QCheckBox(tr("&Do not show this dialog box again")), 10, 174, 253, 17)->setEnabled(false);
  FDirectoryEdit->setFocus();
}

QString CopyDialog::targetDirectory() const
{
  QString t = FDirectoryEdit->currentText().trimmed();
  // Odetnij maskę nazw ("*.*") – zmiana nazwy przy przesyłaniu jeszcze nieobsługiwana
  const int slash = t.lastIndexOf('/');
  if (slash >= 0 && t.mid(slash + 1).contains('*'))
    t = t.left(slash);
  if (t.isEmpty())
    t = "/";
  return t;
}

bool CopyDialog::background() const
{
  return FQueueCheck->isChecked();
}

// ---------------------------------------------------------------------------
ProgressDialog::ProgressDialog(TransferQueue * queue, int itemId, QWidget * parent)
  : QDialog(parent), FQueue(queue), FItemId(itemId)
{
  setMinimumWidth(460);
  auto * grid = new QGridLayout(this);
  grid->setColumnStretch(1, 1);
  int r = 0;
  grid->addWidget(new QLabel(tr("File:")), r, 0);
  FFileLabel = new QLabel;
  FFileLabel->setTextFormat(Qt::PlainText);
  grid->addWidget(FFileLabel, r++, 1, 1, 3);
  grid->addWidget(new QLabel(tr("Target:")), r, 0);
  FTargetLabel = new QLabel;
  FTargetLabel->setTextFormat(Qt::PlainText);
  grid->addWidget(FTargetLabel, r++, 1, 1, 3);
  FFileBar = new QProgressBar;
  grid->addWidget(FFileBar, r++, 0, 1, 4);
  grid->addWidget(new QLabel(tr("Bytes transferred:")), r, 0);
  FBytesLabel = new QLabel;
  grid->addWidget(FBytesLabel, r, 1);
  grid->addWidget(new QLabel(tr("Speed:")), r, 2);
  FSpeedLabel = new QLabel;
  grid->addWidget(FSpeedLabel, r++, 3);
  grid->addWidget(new QLabel(tr("Time elapsed:")), r, 0);
  FTimeLabel = new QLabel;
  grid->addWidget(FTimeLabel, r++, 1);
  FTotalBar = new QProgressBar;
  grid->addWidget(FTotalBar, r++, 0, 1, 4);
  auto * cancel = new QPushButton(tr("Cancel"));
  grid->addWidget(cancel, r, 3, Qt::AlignRight);
  connect(cancel, &QPushButton::clicked, this, [this] { FQueue->cancel(FItemId); });

  connect(queue, &TransferQueue::itemProgress, this, [this](int id) { if (id == FItemId) update(); });
  connect(queue, &TransferQueue::changed, this, &ProgressDialog::update);
  connect(queue, &TransferQueue::itemFinished, this, [this](int id) { if (id == FItemId) accept(); });
  update();
}

void ProgressDialog::update()
{
  const QueueItem * i = FQueue->item(FItemId);
  if (!i)
    return;
  const TransferProgress & p = i->Progress;
  const int pct = p.Total > 0 ? int(p.Done * 100 / p.Total) : 0;
  // Tytuł jak w WinSCP: "37% Uploading"
  const QString op = i->Sync ? tr("Synchronizing") : i->Upload ? tr("Uploading") : tr("Downloading");
  setWindowTitle(i->St == QueueItem::Running ? QString("%1% %2").arg(pct).arg(op) : tr("Connecting..."));
  FFileLabel->setText(p.File.isEmpty() ? i->Sources.value(0) : p.File);
  FTargetLabel->setText(i->Target);
  FFileBar->setValue(p.FileSize > 0 ? int(p.FileDone * 100 / p.FileSize) : 0);
  FTotalBar->setValue(pct);
  FBytesLabel->setText(DirModel::formatBytes(p.Done));
  FSpeedLabel->setText(DirModel::formatBytes(i->speed()) + "/s");
  const qint64 s = i->Timer.isValid() ? i->Timer.elapsed() / 1000 : 0;
  FTimeLabel->setText(QString("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0')));
}
