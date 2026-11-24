// SPDX-License-Identifier: GPL-3.0-or-later
// Okna poleceń własnych: "Dodaj/Edytuj polecenie własne" i "Polecenie własne" ad hoc
// (TCustomCommandDialog, CustomCommand.dfm), pytania wzorców !?…?…! (TWinInteractiveCustomCommand)
// oraz okno konsoli (TConsoleDialog, Console.dfm).
#pragma once

#include "customcommand.h"

#include <QDialog>
#include <QPointer>

class QComboBox;
class QLabel;
class QPlainTextEdit;
class RemoteFileSystem;

namespace CustomCommandDialogs
{
  enum Mode { Add, Edit, AdHoc };
  // list: pozostałe polecenia (kontrola powtórzonej nazwy, zajęte skróty)
  bool edit(QWidget * parent, Mode mode, CustomCommandType & command, const QList<CustomCommandType> & list,
            bool disableRemote = false);
  // Pierwszy przebieg: pytania i !`polecenie`; false = anulowano
  bool interactive(QWidget * parent, const CustomCommandType & command, QString & result);
  // Polecenie lokalne przez /bin/sh -c; wynik (stdout+stderr), exitCode < 0 = nie uruchomiono
  QString runLocal(const QString & command, const QString & workingDirectory, int * exitCode = nullptr);
  void installPatternsHint(QLabel * label);
}

class ConsoleDialog : public QDialog
{
  Q_OBJECT
public:
  // log: wynik polecenia własnego do pokazania (ccShowResults); command: polecenie do wykonania od razu
  ConsoleDialog(QWidget * parent, RemoteFileSystem * fs, const QString & directory, const QString & log = QString(),
                const QString & command = QString());
  QString directory() const { return FDirectory; }
  bool directoryChanged() const { return FDirectoryChanged; }

protected:
  void reject() override;

private:
  void execute();
  void updateControls();
  void addOutput(const QString & text);

  QPointer<RemoteFileSystem> FFs;
  QString FDirectory;
  bool FDirectoryChanged = false;
  int FId = 0;
  bool FExecuting = false;
  QComboBox * FCommand;
  QPlainTextEdit * FOutput;
};
