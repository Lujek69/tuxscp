// SPDX-License-Identifier: GPL-3.0-or-later
#include "editorprefsdialog.h"
#include "dfmform.h"
#include "editmask.h"
#include "filemasks.h"
#include "xdgapps.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>

namespace {
QString tr(const char * s) { return QCoreApplication::translate("EditorPrefsDialog", s); }

// Domyślny edytor systemu: pierwszy program dla text/plain, z Exec bez kodów pól (%f, %U…)
QString systemEditorCommand()
{
  const QList<DesktopApp> apps = XdgApps::textEditors();
  if (apps.isEmpty())
    return QString();
  QString exec = apps.first().Exec;
  exec.remove(QRegularExpression("\\s*%[fFuUick]"));
  return exec.trimmed();
}
} // namespace

bool EditorPrefsDialog::edit(QWidget * parent, EditorPreference & e, Mode mode)
{
  QDialog d(parent);
  DfmForm::build(&d, ":/forms/EditorPreferences.json");
  d.setWindowTitle(mode == Add ? tr("Add editor") : tr("Edit editor"));
  auto * internal = d.findChild<QRadioButton *>("EditorInternalButton");
  auto * external = d.findChild<QRadioButton *>("EditorExternalButton");
  auto * open = d.findChild<QRadioButton *>("EditorOpenButton");
  auto * command = d.findChild<QComboBox *>("ExternalEditorEdit");
  auto * mask = d.findChild<QComboBox *>("MaskEdit");
  auto * text = d.findChild<QCheckBox *>("ExternalEditorTextCheck");
  auto * sdi = d.findChild<QCheckBox *>("SDIExternalEditorCheck");
  command->setEditable(true);
  mask->setEditable(true);
  d.findChild<QWidget *>("RememberCheck")->hide();   // tylko w trybie "Edytuj z…"
  d.findChild<QWidget *>("HelpButton")->setEnabled(false);
  if (auto * l = d.findChild<QLabel *>("MaskLabel"))
    l->setBuddy(mask);
  (e.Editor == EditorPreference::External ? external : e.Editor == EditorPreference::Open ? open : internal)->setChecked(true);
  command->setEditText(e.ExternalEditor);
  mask->setEditText(e.FileMask);
  text->setChecked(e.ExternalEditorText);
  sdi->setChecked(e.SDIExternalEditor);

  auto * ok = d.findChild<QPushButton *>("OkButton");
  auto update = [&] {
    const bool ext = external->isChecked();
    command->setEnabled(ext);
    d.findChild<QWidget *>("ExternalEditorBrowseButton")->setEnabled(ext);
    d.findChild<QWidget *>("DefaultButton")->setEnabled(ext && !systemEditorCommand().isEmpty());
    text->setEnabled(ext);
    sdi->setEnabled(ext);
    ok->setEnabled(!ext || !command->currentText().trimmed().isEmpty());
  };
  for (QRadioButton * r : {internal, external, open})
    QObject::connect(r, &QRadioButton::toggled, &d, update);
  QObject::connect(command, &QComboBox::editTextChanged, &d, update);
  QObject::connect(d.findChild<QPushButton *>("ExternalEditorBrowseButton"), &QPushButton::clicked, &d, [&] {
    // PREFERENCES_SELECT_EXTERNAL_EDITOR
    const QString f = QFileDialog::getOpenFileName(&d, tr("Select editor application."), "/usr/bin");
    if (!f.isEmpty())
      command->setEditText(f.contains(' ') ? "\"" + f + "\"" : f);
  });
  QObject::connect(d.findChild<QPushButton *>("DefaultButton"), &QPushButton::clicked, &d, [&] {
    command->setEditText(systemEditorCommand());
  });
  QObject::disconnect(ok, &QPushButton::clicked, &d, nullptr);
  QObject::connect(ok, &QPushButton::clicked, &d, [&] {
    QString error;
    if (!FileMasks(mask->currentText()).isValid(&error))
    {
      QMessageBox::critical(&d, tr("Error"), error);
      mask->setFocus();
      return;
    }
    d.accept();
  });
  update();
  if (d.exec() != QDialog::Accepted)
    return false;
  e.Editor = external->isChecked() ? EditorPreference::External : open->isChecked() ? EditorPreference::Open
                                                                                    : EditorPreference::Internal;
  e.ExternalEditor = command->currentText().trimmed();
  e.FileMask = mask->currentText().trimmed().isEmpty() ? QStringLiteral("*.*") : mask->currentText().trimmed();
  e.ExternalEditorText = text->isChecked();
  e.SDIExternalEditor = sdi->isChecked();
  return true;
}
