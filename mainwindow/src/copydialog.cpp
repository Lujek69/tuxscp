// SPDX-License-Identifier: GPL-3.0-or-later
#include "copydialog.h"
#include "config.h"
#include "copyparamsframe.h"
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

namespace {
// TLabel z OnClick (CopyParamLabel): kliknięcie otwiera ustawienia transferu
class ClickLabel : public QLabel
{
public:
  std::function<void()> Clicked;
protected:
  void mouseReleaseEvent(QMouseEvent * e) override
  {
    QLabel::mouseReleaseEvent(e);
    if (Clicked && isEnabled()) Clicked();
  }
};
} // namespace

CopyDialog::CopyDialog(bool toRemote, bool move, const QStringList & names, const QString & targetDir,
                       const CopyParam & params, int protocol, QWidget * parent)
  : QDialog(parent), FToRemote(toRemote), FParams(params), FAttrs(copyParamAttrs(toRemote, protocol))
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
  // CopyParamLabel: opis ustawień (GetInfoStr z separatorem "; "), kliknięcie otwiera ustawienia
  auto * clickLabel = new ClickLabel;
  FSettingsLabel = ga->place(clickLabel, 9, 20, 533, 35, akLeft | akTop | akRight | akBottom);
  FSettingsLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  FSettingsLabel->setWordWrap(true);
  FSettingsLabel->setTextFormat(Qt::PlainText);

  // QueueCheck2: COPY_QUEUE z COPY_BACKGROUND
  FQueueCheck = a->place(new QCheckBox(tr("%1 (add to transfer queue)").arg(tr("Transfer in &background"))), 10, 120, 317, 17);
  FQueueCheck->setChecked(config().QueueByDefault);   // "Przesyłaj domyślnie w tle"

  // TransferSettingsButton z menu presetów (CopyParamListPopup): Domyślne, presety, Konfiguruj...
  auto * settingsMenu = new QMenu(this);
  auto * settings = a->place(new QToolButton, 8, 143, 175, 25);
  settings->setText(tr("Transfer settin&gs..."));
  settings->setMenu(settingsMenu);
  settings->setPopupMode(QToolButton::MenuButtonPopup);
  auto openCustom = [this] {
    CopyParamCustomDialog d(this, FParams, FAttrs);
    if (d.exec() == QDialog::Accepted)
    {
      FParams = d.params();
      updateSettings();
    }
  };
  connect(settings, &QToolButton::clicked, this, openCustom);
  connect(settingsMenu, &QMenu::aboutToShow, this, [this, settingsMenu] {
    settingsMenu->clear();
    auto addPreset = [&](const QString & name, const CopyParam & p) {
      QAction * act = settingsMenu->addAction(name);
      act->setCheckable(true);
      act->setChecked(p == FParams);
      connect(act, &QAction::triggered, this, [this, p] { FParams = p; updateSettings(); });
    };
    addPreset(tr("&Default"), config().DefaultCopyParam);
    for (const CopyParamPreset & p : std::as_const(config().CopyParamList))
      addPreset(p.Name, p.Params);
  });
  clickLabel->Clicked = openCustom;

  auto * ok = a->place(new QPushButton(tr("OK")), 307, 143, 80, 25, akTop | akRight);
  ok->setDefault(true);
  connect(ok, &QPushButton::clicked, this, &QDialog::accept);
  auto * cancel = a->place(new QPushButton(tr("Cancel")), 393, 143, 80, 25, akTop | akRight);
  connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
  a->place(new QPushButton(tr("&Help")), 479, 143, 80, 25, akTop | akRight)->setEnabled(false);

  a->place(new QCheckBox(tr("&Do not show this dialog box again")), 10, 174, 253, 17)->setEnabled(false);
  updateSettings();
  FDirectoryEdit->setFocus();
}

void CopyDialog::updateSettings()
{
  FSettingsLabel->setText(FParams.infoStr("; ", FAttrs));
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

void CopyDialog::setBackground(bool on)
{
  FQueueCheck->setChecked(on);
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
