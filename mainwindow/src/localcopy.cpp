// SPDX-License-Identifier: GPL-3.0-or-later
#include "localcopy.h"

#include "config.h"
#include "copyparam.h"
#include "dfmform.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QThread>
#include <QTimer>
#include <QEventLoop>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("LocalCopy", s); }

QString sysError() { return QString::fromLocal8Bit(strerror(errno)); }

// Wątek kopiujący (jak TFileOperator: kopiowanie/przenoszenie z wieloma celami)
class Worker : public QThread
{
public:
  Worker(QWidget * ui, QStringList sources, QStringList targets, bool move)
    : FUi(ui), FSources(std::move(sources)), FTargets(std::move(targets)), FMove(move) {}

  std::atomic<bool> Cancel{false};
  std::atomic<qint64> Done{0}, Total{0};
  QString Current;   // tylko do odczytu w wątku GUI (podgląd postępu)
  QString Error;     // pierwszy błąd, który przerwał operację
  bool Failed = false;

protected:
  void run() override
  {
    for (const QString & s : std::as_const(FSources))
      Total += sizeOf(s);
    for (int i = 0; i < FSources.size() && !Cancel; ++i)
    {
      const QString src = FSources[i], dst = FTargets[i];
      if (QDir::cleanPath(src) == QDir::cleanPath(dst))
      {
        if (!report(tr("Cannot copy or move file '%1' onto itself.").arg(src)))
          return;
        continue;
      }
      if (QFileInfo(src).isDir() && !QFileInfo(src).isSymLink() && (dst + "/").startsWith(QDir::cleanPath(src) + "/"))
      {
        if (!report(tr("Cannot copy or move folder '%1' into itself.").arg(src)))
          return;
        continue;
      }
      // Przeniesienie: rename w obrębie systemu plików, inaczej kopia i usunięcie
      if (FMove && !QFileInfo::exists(dst) && !QFileInfo(dst).isSymLink())
      {
        const QByteArray s = QFile::encodeName(src), d = QFile::encodeName(dst);
        if (::rename(s.constData(), d.constData()) == 0)
        {
          Done += sizeOf(dst);
          continue;
        }
        if (errno != EXDEV)
        {
          if (!report(tr("Cannot move '%1' to '%2'.").arg(src, dst) + "\n\n" + sysError()))
            return;
          continue;
        }
      }
      bool skipped = false;
      if (!copyItem(src, dst, skipped))
        return;
      if (FMove && !skipped && !Cancel && !removeTree(src))
        return;
    }
  }

private:
  static qint64 sizeOf(const QString & path)
  {
    struct stat st;
    if (::lstat(QFile::encodeName(path).constData(), &st) != 0)
      return 0;
    if (!S_ISDIR(st.st_mode))
      return S_ISREG(st.st_mode) ? qint64(st.st_size) : 0;
    qint64 total = 0;
    for (const QFileInfo & e : QDir(path).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
      total += sizeOf(e.filePath());
    return total;
  }

  // Błąd: 0 = przerwij, 1 = pomiń, 2 = pomiń wszystkie (jak pytanie Abort/Skip/Skip All)
  bool report(const QString & message)
  {
    if (FSkipAll)
      return true;
    int answer = 0;
    QMetaObject::invokeMethod(FUi, [&] {
      QMessageBox box(QMessageBox::Critical, QApplication::applicationName(), message, QMessageBox::NoButton, FUi);
      QPushButton * abort = box.addButton(tr("&Abort"), QMessageBox::RejectRole);
      QPushButton * skip = box.addButton(tr("&Skip"), QMessageBox::AcceptRole);
      QPushButton * skipAll = box.addButton(tr("Ski&p all"), QMessageBox::AcceptRole);
      box.setDefaultButton(abort);
      box.exec();
      answer = box.clickedButton() == skip ? 1 : box.clickedButton() == skipAll ? 2 : 0;
    }, Qt::BlockingQueuedConnection);
    if (answer == 2)
      FSkipAll = true;
    if (answer == 0)
    {
      Failed = true;
      Error = message;
      Cancel = true;
      return false;
    }
    Failed = true;
    return true;
  }

  // Istniejący plik docelowy: true = nadpisz (ConfirmOverwriting, Tak/Tak dla wszystkich/Nie/Nie dla wszystkich)
  bool confirmOverwrite(const QString & src, const QString & dst, bool & cancel)
  {
    if (FOverwriteAll == 1 || !config().ConfirmOverwriting)
      return true;
    if (FOverwriteAll == 2)
      return false;
    int answer = 4;
    QMetaObject::invokeMethod(FUi, [&] {
      const QFileInfo s(src), d(dst);
      const QLocale l;
      QMessageBox box(FUi);
      box.setWindowTitle(tr("Confirm"));
      box.setIcon(QMessageBox::Question);
      const QString full = tr("Overwrite local file '%1'?\n\nDestination directory already contains file "
                              "'%2'.\nChoose, if you want to overwrite the file or skip this transfer and "
                              "keep existing file.").arg(d.fileName(), d.fileName());
      box.setText("<b>" + full.section("\n\n", 0, 0).toHtmlEscaped() + "</b>");
      box.setInformativeText(full.section("\n\n", 1) + "\n\n" +
                             tr("%1\n \nNew:      \t%2 bytes, %3\nExisting: \t%4 bytes, %5")
                               .arg(QString(), l.toString(s.size()), l.toString(s.lastModified(), QLocale::ShortFormat),
                                    l.toString(d.size()), l.toString(d.lastModified(), QLocale::ShortFormat)).trimmed());
      QPushButton * yes = box.addButton(tr("&Yes"), QMessageBox::YesRole);
      QPushButton * yesAll = box.addButton(tr("Yes to &All"), QMessageBox::YesRole);
      QPushButton * no = box.addButton(tr("&No"), QMessageBox::NoRole);
      QPushButton * noAll = box.addButton(tr("N&o to All"), QMessageBox::NoRole);
      box.addButton(QMessageBox::Cancel);
      box.setDefaultButton(yes);
      box.exec();
      answer = box.clickedButton() == yes ? 0 : box.clickedButton() == yesAll ? 1 : box.clickedButton() == no ? 2
             : box.clickedButton() == noAll ? 3 : 4;
    }, Qt::BlockingQueuedConnection);
    if (answer == 1) FOverwriteAll = 1;
    if (answer == 3) FOverwriteAll = 2;
    cancel = answer == 4;
    return answer == 0 || answer == 1;
  }

  // Kopia z zachowaniem praw i czasów; dowiązania symboliczne kopiowane jako dowiązania
  bool copyItem(const QString & src, const QString & dst, bool & skipped)
  {
    if (Cancel)
      return false;
    const QByteArray s = QFile::encodeName(src), d = QFile::encodeName(dst);
    struct stat st;
    if (::lstat(s.constData(), &st) != 0)
      return report(tr("Cannot read '%1'.").arg(src) + "\n\n" + sysError());
    Current = src;
    if (S_ISLNK(st.st_mode))
    {
      char buf[4096];
      const ssize_t n = ::readlink(s.constData(), buf, sizeof(buf) - 1);
      if (n < 0)
        return report(tr("Cannot read '%1'.").arg(src) + "\n\n" + sysError());
      buf[n] = 0;
      struct stat dt;
      if (::lstat(d.constData(), &dt) == 0)
      {
        bool cancel = false;
        if (!confirmOverwrite(src, dst, cancel))
        {
          skipped = true;
          return !cancel || (Cancel = true, false);
        }
        ::unlink(d.constData());
      }
      if (::symlink(buf, d.constData()) != 0)
        return report(tr("Cannot create link '%1'.").arg(dst) + "\n\n" + sysError());
      return true;
    }
    if (S_ISDIR(st.st_mode))
    {
      struct stat dt;
      if (::stat(d.constData(), &dt) != 0)
      {
        if (::mkdir(d.constData(), 0700) != 0)
          return report(tr("Cannot create folder '%1'.").arg(dst) + "\n\n" + sysError());
      }
      else if (!S_ISDIR(dt.st_mode))
        return report(tr("Cannot create folder '%1'.").arg(dst) + "\n\n" + tr("File with the same name already exists."));
      bool anySkipped = false;
      for (const QFileInfo & e : QDir(src).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
      {
        bool sk = false;
        if (!copyItem(e.filePath(), dst + "/" + e.fileName(), sk))
          return false;
        anySkipped = anySkipped || sk;
      }
      skipped = anySkipped;
      ::chmod(d.constData(), st.st_mode & 07777);
      const struct timespec times[2] = {st.st_atim, st.st_mtim};
      ::utimensat(AT_FDCWD, d.constData(), times, AT_SYMLINK_NOFOLLOW);
      return true;
    }
    struct stat dt;
    if (::stat(d.constData(), &dt) == 0)
    {
      if (S_ISDIR(dt.st_mode))
        return report(tr("Cannot copy file '%1' over folder '%2'.").arg(src, dst));
      bool cancel = false;
      if (!confirmOverwrite(src, dst, cancel))
      {
        skipped = true;
        Done += qint64(st.st_size);
        if (cancel)
          Cancel = true;
        return !cancel;
      }
    }
    QFile in(src), out(dst);
    if (!in.open(QIODevice::ReadOnly))
      return report(tr("Cannot read '%1'.").arg(src) + "\n\n" + in.errorString());
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
      return report(tr("Cannot create file '%1'.").arg(dst) + "\n\n" + out.errorString());
    QByteArray buf(1024 * 1024, Qt::Uninitialized);
    for (;;)
    {
      if (Cancel)
      {
        out.close();
        out.remove();   // niedokończona kopia
        return false;
      }
      const qint64 n = in.read(buf.data(), buf.size());
      if (n < 0)
        return report(tr("Cannot read '%1'.").arg(src) + "\n\n" + in.errorString());
      if (n == 0)
        break;
      if (out.write(buf.constData(), n) != n)
      {
        const QString e = out.errorString();
        out.close();
        out.remove();
        return report(tr("Cannot write to file '%1'.").arg(dst) + "\n\n" + e);
      }
      Done += n;
    }
    out.close();
    ::chmod(d.constData(), st.st_mode & 07777);
    const struct timespec times[2] = {st.st_atim, st.st_mtim};
    ::utimensat(AT_FDCWD, d.constData(), times, 0);
    return true;
  }

  bool removeTree(const QString & path)
  {
    const QByteArray p = QFile::encodeName(path);
    struct stat st;
    if (::lstat(p.constData(), &st) != 0)
      return true;
    if (S_ISDIR(st.st_mode))
    {
      for (const QFileInfo & e : QDir(path).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
        if (!removeTree(e.filePath()))
          return false;
      if (::rmdir(p.constData()) != 0)
        return report(tr("Cannot delete '%1'.").arg(path) + "\n\n" + sysError());
      return true;
    }
    if (::unlink(p.constData()) != 0)
      return report(tr("Cannot delete '%1'.").arg(path) + "\n\n" + sysError());
    return true;
  }

  QWidget * FUi;
  QStringList FSources, FTargets;
  bool FMove;
  bool FSkipAll = false;
  int FOverwriteAll = 0;   // 1 = tak dla wszystkich, 2 = nie dla wszystkich
};

} // namespace

// TCopyLocalDialog: "Ścieżka docelowa" z maską (katalog/*.*), przeglądanie, "Nie pokazuj więcej"
bool LocalCopy::dialog(QWidget * parent, bool move, const QStringList & sources, QString & targetDir, QString & mask,
                       bool & doNotShowAgain)
{
  QDialog d(parent);
  DfmForm::build(&d, ":/forms/CopyLocal.json");
  d.setWindowTitle(move ? tr("Move") : tr("Copy"));   // COPY_LOCAL_MOVE_CAPTION / COPY_LOCAL_COPY_CAPTION
  d.findChild<QWidget *>("HelpButton")->setEnabled(false);
  if (QWidget * hint = d.findChild<QWidget *>("ShortCutHintPanel"))
  {
    // Podpowiedź o skrótach (CopyShortCutHintShown) – bez niej okno niższe
    const int h = hint->height();
    hint->hide();
    d.resize(d.width(), d.height() - h);
  }
  if (auto * image = d.findChild<QLabel *>("Image"))
    image->setPixmap(QIcon::fromTheme(move ? "go-next" : "edit-copy").pixmap(32, 32));
  auto * edit = d.findChild<QComboBox *>("DirectoryEdit");
  edit->setEditable(true);
  edit->setEditText(QDir(targetDir).filePath(mask.isEmpty() ? QStringLiteral("*.*") : mask));
  auto * never = d.findChild<QCheckBox *>("NeverShowAgainCheck");
  never->setChecked(doNotShowAgain);
  QObject::connect(d.findChild<QPushButton *>("LocalDirectoryBrowseButton"), &QPushButton::clicked, &d, [&] {
    const QString dir = QFileDialog::getExistingDirectory(&d, tr("Select local directory."),
                                                          QFileInfo(edit->currentText()).path());
    if (!dir.isEmpty())
      edit->setEditText(QDir(dir).filePath(QFileInfo(edit->currentText()).fileName()));
  });
  // FormCloseQuery: katalog musi istnieć (CopyDialogValidateLocalDirectory); sam katalog = maska *.*
  auto * ok = d.findChild<QPushButton *>("OkButton");
  QObject::disconnect(ok, &QPushButton::clicked, nullptr, nullptr);
  QObject::connect(ok, &QPushButton::clicked, &d, [&] {
    QString text = edit->currentText().trimmed();
    if (QFileInfo(text).isDir())
      text = QDir(text).filePath("*.*");
    const QString dir = QFileInfo(text).path();
    if (!QFileInfo(dir).isDir())
    {
      QMessageBox::critical(&d, QApplication::applicationName(), tr("File or folder '%1' does not exist.").arg(dir));
      return;
    }
    const QString m = QFileInfo(text).fileName();
    if (sources.size() > 1 && !m.contains('*') && !m.contains('?'))
    {
      // CopyDialogValidateFileMask: wiele plików do jednej nazwy
      QMessageBox::critical(&d, QApplication::applicationName(),
                            tr("You are about to transfer multiple files into a single file '%1'.").arg(m));
      return;
    }
    edit->setEditText(text);
    d.accept();
  });
  edit->setFocus();
  if (d.exec() != QDialog::Accepted)
    return false;
  targetDir = QFileInfo(edit->currentText()).path();
  mask = QFileInfo(edit->currentText()).fileName();
  doNotShowAgain = never->isChecked();
  return true;
}

bool LocalCopy::run(QWidget * parent, const QStringList & sources, const QString & targetDir, const QString & mask,
                    bool move)
{
  CopyParam p;
  p.OperationMask = mask;
  QStringList targets;
  for (const QString & s : sources)
    targets << QDir(targetDir).filePath(p.applyOperationMask(QFileInfo(s).fileName()));
  Worker w(parent, sources, targets, move);
  QProgressDialog progress(parent);
  progress.setWindowTitle(move ? tr("Moving") : tr("Copying"));
  progress.setMinimumDuration(400);
  progress.setRange(0, 1000);
  progress.setCancelButtonText(tr("Cancel"));
  progress.setMinimumWidth(420);
  QObject::connect(&progress, &QProgressDialog::canceled, &progress, [&w] { w.Cancel = true; });
  QTimer timer;
  QObject::connect(&timer, &QTimer::timeout, &progress, [&] {
    const qint64 total = w.Total.load();
    progress.setValue(total > 0 ? int(w.Done.load() * 1000 / total) : 0);
    progress.setLabelText(QFileInfo(w.Current).fileName());
  });
  QEventLoop loop;
  QObject::connect(&w, &QThread::finished, &loop, &QEventLoop::quit);
  timer.start(100);
  w.start();
  loop.exec();
  timer.stop();
  progress.reset();
  return !w.Failed && !w.Cancel;
}
