// SPDX-License-Identifier: GPL-3.0-or-later
#include "selectmask.h"

#include "config.h"
#include "dfmform.h"
#include "dirmodel.h"
#include "editmask.h"
#include "filemasks.h"
#include "sessioncolor.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("SelectMask", s); }

QString formatPanelBytes(qint64 bytes)   // FormatPanelBytes (jak kolumna Rozmiar w panelu)
{
  switch (config().FormatSizeBytes)
  {
    case 0: return QLocale().toString(bytes);
    case 2: return DirModel::formatBytes(bytes);
    default: return DirModel::formatKilobytes(bytes);
  }
}

} // namespace

bool SelectMask::execute(QWidget * parent, Mode mode, QString & mask, bool * directories, int * color)
{
  QDialog d(parent);
  DfmForm::build(&d, ":/forms/SelectMask.json");
  auto * edit = d.findChild<QComboBox *>("MaskEdit");
  auto * applyDirs = d.findChild<QCheckBox *>("ApplyToDirectoriesCheck");
  auto * colorButton = d.findChild<QPushButton *>("ColorButton");
  auto * ok = d.findChild<QPushButton *>("OKBtn");
  auto * names = d.findChild<QLabel *>("ColorFileNamesLabel");
  auto * sizes = d.findChild<QLabel *>("ColorSizesLabel");
  auto * padding = d.findChild<QLabel *>("ColorPaddingLabel");
  d.findChild<QWidget *>("HelpButton")->setEnabled(false);
  EditMask::installHint(d.findChild<QLabel *>("HintText"), true);

  // TSelectMaskDialog::Init
  switch (mode)
  {
    case Select: d.setWindowTitle(tr("Select")); break;
    case Deselect: d.setWindowTitle(tr("Deselect")); break;
    case Filter: d.setWindowTitle(tr("Filter")); break;
    case FileColor: d.setWindowTitle(tr("File color")); break;
  }
  if (mode != FileColor)
    colorButton->hide();
  if (mode == Filter || mode == FileColor)
    applyDirs->hide();
  if (mode != Select && mode != Deselect)
    d.findChild<QWidget *>("ClearButton")->hide();
  if (!colorButton->isVisible() && mode != FileColor)
  {
    // Bez przycisku koloru okno niższe o wysokość próbki
    for (QLabel * l : {names, sizes, padding})
      l->hide();
    // ClientHeight -= Diff: grupa (zakotwiczona u dołu) maleje, przyciski idą w górę
    const int diff = (names->y() + names->height()) - (applyDirs->y() + applyDirs->height());
    d.resize(d.width(), d.height() - diff);
  }

  int currentColor = color ? *color : 0;
  // Próbka: nazwy i rozmiary plików w kolorze, na tle okna listy
  sizes->setText(formatPanelBytes(10723) + "\n" + formatPanelBytes(25835) + "\n" + formatPanelBytes(276445) + "\n");
  for (QLabel * l : {names, sizes, padding})
  {
    l->setAutoFillBackground(true);
    l->setFont(config().PanelFontName.isEmpty() ? QApplication::font()
                                                 : QFont(config().PanelFontName, config().PanelFontSize));
  }
  names->setText("about.html\nindex.html\nphoto.jpg");
  for (QLabel * l : {names, sizes, padding})   // Alignment = taRightJustify (rozmiary), WordWrap
    l->setAlignment((l == names ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignTop);
  auto update = [&] {
    ok->setEnabled(mode != FileColor || !edit->currentText().isEmpty());
    for (QLabel * l : {names, sizes, padding})
    {
      QPalette p = l->palette();
      p.setColor(QPalette::Window, p.color(QPalette::Base));
      p.setColor(QPalette::WindowText, currentColor ? SessionColor::toQColor(currentColor) : p.color(QPalette::Text));
      l->setPalette(p);
    }
  };

  edit->setEditText(mask);
  if (applyDirs && directories)
    applyDirs->setChecked(*directories);
  QObject::connect(edit, &QComboBox::editTextChanged, &d, update);
  QObject::connect(d.findChild<QPushButton *>("MaskButton"), &QPushButton::clicked, &d, [&] {
    QString m = edit->currentText();
    if (EditMask::edit(&d, m))
      edit->setEditText(m);
  });
  // "Wyczyść" (ModalResult = mrOk): pusta maska = wszystkie pliki, okno zamykane
  auto * clear = d.findChild<QPushButton *>("ClearButton");
  QObject::disconnect(clear, &QPushButton::clicked, nullptr, nullptr);
  QObject::connect(clear, &QPushButton::clicked, &d, [&] {
    edit->setEditText(QString());
    d.accept();
  });
  QObject::connect(colorButton, &QPushButton::clicked, &d, [&] {
    QMenu * menu = SessionColor::createMenu(&d, currentColor, [&](int c) { currentColor = c; update(); }, false);
    menu->exec(colorButton->mapToGlobal(QPoint(0, colorButton->height())));
    menu->deleteLater();
  });
  // OK: maska musi być poprawna (MaskEditExit → ValidateMaskEdit)
  QObject::disconnect(ok, &QPushButton::clicked, nullptr, nullptr);
  QObject::connect(ok, &QPushButton::clicked, &d, [&] {
    QString error;
    if (!FileMasks(edit->currentText()).isValid(&error))
    {
      QMessageBox::critical(&d, QCoreApplication::applicationName(), error);
      edit->setFocus();
      return;
    }
    d.accept();
  });
  update();
  edit->setFocus();
  edit->lineEdit()->selectAll();
  if (d.exec() != QDialog::Accepted)
    return false;
  mask = edit->currentText();
  if (directories)
    *directories = applyDirs->isChecked();
  if (color)
    *color = currentColor;
  return true;
}
