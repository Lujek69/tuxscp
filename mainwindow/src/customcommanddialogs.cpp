// SPDX-License-Identifier: GPL-3.0-or-later
#include "customcommanddialogs.h"
#include "anchors.h"
#include "customdialog.h"
#include "dfmform.h"
#include "remotefilesystem.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QFontDatabase>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollBar>
#include <QToolTip>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("CustomCommandDialogs", s); }

class HintClick : public QObject
{
public:
  using QObject::QObject;
  bool eventFilter(QObject * o, QEvent * e) override
  {
    if (e->type() == QEvent::MouseButtonRelease)
      if (auto * l = qobject_cast<QLabel *>(o))
        QToolTip::showText(l->mapToGlobal(QPoint(0, l->height())), l->toolTip(), l);
    return false;
  }
};

} // namespace

void CustomCommandDialogs::installPatternsHint(QLabel * label)
{
  if (!label)
    return;
  // CUSTOM_COMMAND_PATTERNS_HINT5 z wstawionymi HINT6 (!E), PATTERNS_HINT_K i PATTERNS_HINT_BACKSLASH
  QStringList lines = tr(
    "Patterns:\n!! expands to exclamation mark\n! expands to file name\n!& expands to list of selected files (quoted, "
    "space-delimited)\n!/ expands to current remote path\n!S expands to current session URL\n!@ expands to current "
    "session hostname\n!U expands to current session username\n!P expands to current session password\n!# expands to "
    "current session port number\n!N expands to current session name\n!?prompt[\\]?default! expands to user-entered "
    "value with given prompt and default (optional \\ avoids escaping)\n!`command` expands to output of local command\n"
    " \nLocal command patterns:\n!^! expands to file name from local panel\n \nExample:\ngrep \"!?Pattern:?!\" !&").split('\n');
  if (lines.size() > 18)
  {
    lines.insert(6, tr("!E expands to serialized connection data of current session"));
    lines.insert(11, tr("!K expands to current session private key path"));
    lines.insert(18, tr("!\\ expands to current local path"));
  }
  label->setToolTip(lines.join('\n').trimmed());
  label->setToolTipDuration(60000);
  QPalette p = label->palette();
  p.setColor(QPalette::WindowText, p.color(QPalette::Link));
  label->setPalette(p);
  label->setCursor(Qt::PointingHandCursor);
  label->installEventFilter(new HintClick(label));
}

// ---------------------------------------------------------------------------
bool CustomCommandDialogs::edit(QWidget * parent, Mode mode, CustomCommandType & command,
                                const QList<CustomCommandType> & list, bool disableRemote)
{
  QDialog d(parent);
  DfmForm::build(&d, ":/forms/CustomCommand.json");
  auto c = [&d](const char * n) { return d.findChild<QWidget *>(n); };
  auto * description = d.findChild<QLineEdit *>("DescriptionEdit");
  auto * edit = d.findChild<QComboBox *>("CommandEdit");
  auto * remote = d.findChild<QRadioButton *>("RemoteCommandButton");
  auto * local = d.findChild<QRadioButton *>("LocalCommandButton");
  auto * applyDirs = d.findChild<QCheckBox *>("ApplyToDirectoriesCheck");
  auto * recursive = d.findChild<QCheckBox *>("RecursiveCheck");
  auto * showResults = d.findChild<QCheckBox *>("ShowResultsCheck");
  auto * copyResults = d.findChild<QCheckBox *>("CopyResultsCheck");
  auto * remoteFiles = d.findChild<QCheckBox *>("RemoteFilesCheck");
  auto * shortCut = d.findChild<QComboBox *>("ShortCutCombo");
  edit->setEditable(true);
  edit->setInsertPolicy(QComboBox::NoInsert);
  c("HelpButton")->setEnabled(false);
  installPatternsHint(d.findChild<QLabel *>("HintText"));
  if (auto * l = d.findChild<QLabel *>("DescriptionLabel")) l->setBuddy(description);
  if (auto * l = d.findChild<QLabel *>("Label1")) l->setBuddy(edit);
  if (auto * l = d.findChild<QLabel *>("ShortCutLabel")) l->setBuddy(shortCut);
  d.setWindowTitle(mode == Add ? tr("Add Custom Command") : mode == Edit ? tr("Edit Custom Command") : tr("Custom Command"));

  if (mode == AdHoc)
  {
    // Bez opisu i skrótu: kontrolki poniżej opisu przesunięte w górę, okno niższe (kotwice
    // grupy i przycisków dopasowują resztę)
    auto * group = d.findChild<QGroupBox *>("Group");
    AnchorHost * host = nullptr;
    for (QObject * o : group->children())
      if ((host = dynamic_cast<AnchorHost *>(o)))
        break;
    const QRect descR = host->designRect(description);
    const int shift = host->designRect(edit).top() - descR.top();
    const int shift2 = host->designSize().height() - host->designRect(c("ShortCutLabel")).top();
    for (const char * n : {"DescriptionLabel", "DescriptionEdit", "ShortCutLabel", "ShortCutCombo"})
      c(n)->hide();
    for (QWidget * w : group->findChildren<QWidget *>(Qt::FindDirectChildrenOnly))
    {
      const QRect r = host->designRect(w);
      if (!w->isHidden() && r.isValid() && r.top() > descR.top())
        host->setDesignRect(w, r.translated(0, -shift));
    }
    d.resize(d.width(), d.height() - shift - shift2);
  }
  else
  {
    // InitializeShortCutCombo: brak, Ctrl+0..9, Ctrl+Shift+Alt+A..Z bez zajętych
    QList<int> used;
    for (const CustomCommandType & o : list)
      if (o.ShortCut && o.Name != command.Name) used << o.ShortCut;
    shortCut->addItem(tr("None"), 0);
    QList<int> keys;
    for (int k = '0'; k <= '9'; ++k) keys << (k | 0x4000);
    for (int k = 'A'; k <= 'Z'; ++k) keys << (k | 0x2000 | 0x4000 | 0x8000);
    if (command.ShortCut && !keys.contains(command.ShortCut)) keys << command.ShortCut;
    for (int k : keys)
      if (!used.contains(k))
        shortCut->addItem(CustomCommand::shortCutText(k), k);
    shortCut->setCurrentIndex(qMax(0, shortCut->findData(command.ShortCut)));
  }
  for (const CustomCommandType & o : list)
    edit->addItem(o.Command);
  description->setText(command.Name);
  edit->setEditText(command.Command);
  (command.Params & ccLocal ? local : remote)->setChecked(true);
  applyDirs->setChecked(command.Params & ccApplyToDirectories);
  recursive->setChecked(command.Params & ccRecursive);
  showResults->setChecked(command.Params & ccShowResults);
  copyResults->setChecked(command.Params & ccCopyResults);
  remoteFiles->setChecked(command.Params & ccRemoteFiles);
  if (disableRemote)
    remote->setEnabled(false);

  auto * ok = d.findChild<QPushButton *>("OkButton");
  auto update = [&] {
    const QString text = edit->currentText();
    ok->setEnabled(!text.isEmpty() && (mode == AdHoc || !description->text().isEmpty()));
    const bool rem = remote->isChecked();
    const auto kind = rem ? CustomCommand::Remote : CustomCommand::Local;
    // Po przebiegu interaktywnym (pytania nie są wzorcami plików)
    const QString cmd = CustomCommand::interactive(text, kind, {}, nullptr);
    const bool fileCommand = CustomCommand::isFileCommand(cmd, kind);
    const bool allowRemoteFiles = !rem && fileCommand && !CustomCommand::hasLocalFileName(cmd);
    bool allowRecursive = fileCommand && !CustomCommand::isFileListCommand(cmd, kind);
    if (allowRecursive && !rem)
      allowRecursive = !CustomCommand::hasLocalFileName(cmd);
    recursive->setEnabled(allowRecursive && (!remoteFiles->isEnabled() || !remoteFiles->isChecked()));
    applyDirs->setEnabled(fileCommand);
    showResults->setEnabled(rem);
    remoteFiles->setEnabled(allowRemoteFiles && (!recursive->isEnabled() || !recursive->isChecked()));
  };
  QObject::connect(edit, &QComboBox::editTextChanged, &d, update);
  QObject::connect(description, &QLineEdit::textChanged, &d, update);
  for (QAbstractButton * b : std::initializer_list<QAbstractButton *>{remote, local, recursive, remoteFiles})
    QObject::connect(b, &QAbstractButton::toggled, &d, update);
  // Historia poleceń: wybór polecenia z listy przywraca jego flagi
  QObject::connect(edit, &QComboBox::activated, &d, [&](int i) {
    if (i >= 0 && i < list.size())
    {
      const int p = list[i].Params;
      (p & ccLocal ? local : remote)->setChecked(true);
      applyDirs->setChecked(p & ccApplyToDirectories);
      recursive->setChecked(p & ccRecursive);
      showResults->setChecked(p & ccShowResults);
      copyResults->setChecked(p & ccCopyResults);
      remoteFiles->setChecked(p & ccRemoteFiles);
    }
  });
  update();

  // FormCloseQuery: nazwa bez "=", bez powtórzeń, poprawne wzorce
  QObject::disconnect(ok, &QPushButton::clicked, &d, nullptr);
  QObject::connect(ok, &QPushButton::clicked, &d, [&] {
    const QString desc = description->text();
    if (mode != AdHoc)
    {
      if (desc.contains('='))
      {
        QMessageBox::critical(&d, tr("Error"), tr("Custom command description cannot contain '%1'.").arg("="));
        description->setFocus();
        return;
      }
      if (mode == Add || desc != command.Name)
        for (const CustomCommandType & o : list)
          if (o.Name == desc)
          {
            QMessageBox::critical(&d, tr("Error"), tr("Custom command with description '%1' already exists.").arg(desc));
            description->setFocus();
            return;
          }
    }
    const auto kind = remote->isChecked() ? CustomCommand::Remote : CustomCommand::Local;
    QString error;
    const QString text = edit->currentText();
    CustomCommand::complete(text, kind, false, [](int, const QString &, QString &, bool &) { return false; }, &error);
    if (error.isEmpty())
      CustomCommand::validate(CustomCommand::interactive(text, kind, {}, nullptr), kind, error);
    if (!error.isEmpty())
    {
      QMessageBox::critical(&d, tr("Error"), error);
      edit->setFocus();
      return;
    }
    d.accept();
  });
  if (d.exec() != QDialog::Accepted)
    return false;
  command.Name = mode == AdHoc ? command.Name : description->text();
  command.Command = edit->currentText();
  int params = command.Params & ~(ccApplyToDirectories | ccRecursive | ccLocal | ccShowResults | ccCopyResults | ccRemoteFiles);
  if (local->isChecked()) params |= ccLocal;
  if (applyDirs->isChecked() && applyDirs->isEnabled()) params |= ccApplyToDirectories;
  if (recursive->isChecked() && recursive->isEnabled()) params |= ccRecursive;
  if (showResults->isChecked() && showResults->isEnabled()) params |= ccShowResults;
  if (copyResults->isChecked() && copyResults->isEnabled()) params |= ccCopyResults;
  if (remoteFiles->isChecked() && remoteFiles->isEnabled()) params |= ccRemoteFiles;
  command.Params = params;
  if (mode != AdHoc)
    command.ShortCut = shortCut->currentData().toInt();
  return true;
}

// ---------------------------------------------------------------------------
QString CustomCommandDialogs::runLocal(const QString & command, const QString & workingDirectory, int * exitCode)
{
  QProcess p;
  p.setWorkingDirectory(workingDirectory);
  p.setProcessChannelMode(QProcess::MergedChannels);
  p.start("/bin/sh", {"-c", command});
  if (!p.waitForStarted())
  {
    if (exitCode) *exitCode = -1;
    return p.errorString();
  }
  p.closeWriteChannel();
  p.waitForFinished(-1);
  if (exitCode) *exitCode = p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1;
  return QString::fromUtf8(p.readAll());
}

// TWinInteractiveCustomCommand: każde pytanie osobnym oknem z tytułem = nazwa polecenia
bool CustomCommandDialogs::interactive(QWidget * parent, const CustomCommandType & command, QString & result)
{
  const auto kind = command.Params & ccLocal ? CustomCommand::Local : CustomCommand::Remote;
  QStringList values;
  for (const CustomCommand::Prompt & p : CustomCommand::prompts(command.Command, kind))
  {
    CustomDialog d(parent, QString(command.Name).remove('&'));
    QString prompt = p.Text.isEmpty() ? tr("&Parameter value:") : p.Text;
    QLineEdit * e = d.addEdit(prompt, false);
    e->setText(p.Default);
    e->selectAll();
    if (d.run() != QDialog::Accepted)
      return false;
    values << e->text();
  }
  result = CustomCommand::interactive(command.Command, kind, values, [](const QString & cmd) {
    // TWinInteractiveCustomCommand::Execute: wynik bez końcowych znaków nowej linii
    QString out = runLocal(cmd, QString());
    while (out.endsWith('\n') || out.endsWith('\r')) out.chop(1);
    return out;
  });
  return true;
}

// ---------------------------------------------------------------------------
ConsoleDialog::ConsoleDialog(QWidget * parent, RemoteFileSystem * fs, const QString & directory, const QString & log,
                             const QString & command)
  : QDialog(parent), FFs(fs), FDirectory(directory)
{
  DfmForm::build(this, ":/forms/Console.json");
  setSizeGripEnabled(true);
  setWindowFlag(Qt::WindowMaximizeButtonHint, true);
  FCommand = findChild<QComboBox *>("CommandEdit");
  FCommand->setEditable(true);
  FCommand->setInsertPolicy(QComboBox::NoInsert);
  FOutput = findChild<QPlainTextEdit *>("OutputMemo");
  FOutput->setReadOnly(true);
  FOutput->setLineWrapMode(QPlainTextEdit::NoWrap);
  // OutputMemo: czarne tło, szary tekst, czcionka o stałej szerokości
  QPalette pal = FOutput->palette();
  pal.setColor(QPalette::Base, Qt::black);
  pal.setColor(QPalette::Text, QColor(0xBB, 0xBB, 0xBB));
  FOutput->setPalette(pal);
  FOutput->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  if (auto * img = findChild<QLabel *>("Image"))
    img->setPixmap(QIcon::fromTheme("utilities-terminal").pixmap(32, 32));
  if (auto * l = findChild<QLabel *>("Label1"))
    l->setBuddy(FCommand);
  findChild<QWidget *>("HelpButton")->setEnabled(false);
  auto * execute = findChild<QPushButton *>("ExecuteButton");
  execute->setDefault(true);
  connect(execute, &QPushButton::clicked, this, &ConsoleDialog::execute);
  connect(FCommand, &QComboBox::editTextChanged, this, &ConsoleDialog::updateControls);
  // Zamknij (CancelBtn ma ModalResult = mrCancel)
  if (fs)
  {
    connect(fs, &RemoteFileSystem::commandOutput, this, [this](int id, const QString &, const QString & output) {
      if (id == FId) addOutput(output);
    });
    connect(fs, &RemoteFileSystem::commandFinished, this, [this](int id, const QString & dir, const QString & error) {
      if (id != FId)
        return;
      FExecuting = false;
      if (!dir.isEmpty() && dir != FDirectory)
      {
        FDirectory = dir;
        FDirectoryChanged = true;
      }
      updateControls();
      if (!error.isEmpty())
        QMessageBox::critical(this, tr("Error"), error);
      FCommand->setFocus();
      FCommand->lineEdit()->selectAll();
    });
    connect(fs, &QObject::destroyed, this, &QDialog::reject);
  }
  if (!log.isEmpty())
    addOutput(log);
  updateControls();
  if (!command.isEmpty())
  {
    FCommand->setEditText(command);
    execute->click();
  }
}

void ConsoleDialog::addOutput(const QString & text)
{
  QString t = text;
  if (t.endsWith('\n'))
    t.chop(1);
  if (t.isEmpty())
    return;
  FOutput->appendPlainText(t);
  FOutput->verticalScrollBar()->setValue(FOutput->verticalScrollBar()->maximum());
}

void ConsoleDialog::updateControls()
{
  if (auto * l = findChild<QLabel *>("DirectoryLabel"))
    l->setText(FDirectory);
  findChild<QWidget *>("ExecuteButton")->setEnabled(FFs && !FCommand->currentText().trimmed().isEmpty() && !FExecuting);
  findChild<QWidget *>("CancelBtn")->setEnabled(!FExecuting);
}

// DoExecuteCommand: "katalog$ polecenie", potem wynik
void ConsoleDialog::execute()
{
  const QString command = FCommand->currentText();
  if (!FFs || command.trimmed().isEmpty() || FExecuting)
    return;
  const int i = FCommand->findText(command);
  if (i >= 0) FCommand->removeItem(i);
  FCommand->insertItem(0, command);
  FCommand->setEditText(command);
  FOutput->appendPlainText(QString("%1$ %2").arg(FDirectory, command));
  RemoteCommandJob job;
  job.Directory = FDirectory;
  // Konsola wysyła polecenie bez rozwijania wzorców – "!" zostaje "!" (escapowane do przebiegu końcowego)
  job.Command = QString(command).replace("!", "!!");
  FExecuting = true;
  updateControls();
  FId = FFs->runCommand(job);
}

void ConsoleDialog::reject()
{
  if (FExecuting)
    return;
  QDialog::reject();
}
