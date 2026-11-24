// SPDX-License-Identifier: GPL-3.0-or-later
#include "editor.h"
#include <QApplication>
#include "mainwindow.h"
#include "config.h"
#include "preferences.h"

#include <QAction>
#include <QActionGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGridLayout>
#include <QGroupBox>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSaveFile>
#include <QStatusBar>
#include <QStringDecoder>
#include <QStringEncoder>
#include <QTextBlock>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

EditorWindow::EditorWindow(const QString & localFile, const QString & caption, QWidget * parent)
  : QMainWindow(parent), FFile(localFile)
{
  setAttribute(Qt::WA_DeleteOnClose);
  // TEditorForm: Caption + TitleSeparator + EDITOR_CAPTION + TitleSeparator + AppName
  setWindowTitle(QString("%1 - %2 - %3").arg(caption, tr("Editor"), AppName));
  setWindowIcon(QIcon::fromTheme("accessories-text-editor"));
  resize(609, 381 + 26 + 22);   // ClientWidth/Height + TopDock + StatusBar

  FEdit = new QPlainTextEdit(this);
  // Ustawienia z Preferences > Editors > Internal editor
  FEdit->setLineWrapMode(config().EditorWordWrap ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
  // DefaultFixedWidthFontName (Consolas 10) – na Linuksie systemowa czcionka o stałej szerokości
  QFont mono = config().EditorFontName.isEmpty() ? QFontDatabase::systemFont(QFontDatabase::FixedFont)
                                                 : QFont(config().EditorFontName);
  mono.setPointSize(config().EditorFontSize);
  FEdit->setFont(mono);
  applyColors();
  // Kodowanie domyślne (Preferencje > Wewnętrzny edytor)
  if (config().EditorEncoding != 65001)
    FEncoding = QStringConverter::nameForEncoding(QStringConverter::System);
  FEdit->setTabStopDistance(FEdit->fontMetrics().horizontalAdvance(' ') * config().EditorTabSize);
  FEdit->setFrameShape(QFrame::NoFrame);
  setCentralWidget(FEdit);

  // EditorActions z Editor.dfm (podpisy, podpowiedzi i skróty z oryginału)
  auto act = [this](const QString & caption, const QString & hint, const char * icon, const QKeySequence & key = {}) {
    auto * a = new QAction(QIcon::fromTheme(icon), caption, this);
    a->setToolTip(hint);
    a->setShortcut(key);
    addAction(a);
    return a;
  };
  QAction * saveA = act(tr("&Save"), tr("Save"), "document-save", QKeySequence(Qt::CTRL | Qt::Key_S));
  QAction * saveAll = act(tr("Save &All"), tr("Save files in all editors"), "document-save-as",
                          QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
  QAction * reloadA = act(tr("&Reload"), tr("Reload"), "view-refresh", QKeySequence(Qt::CTRL | Qt::Key_R));
  QAction * copy = act(tr("&Copy"), tr("Copy"), "edit-copy", QKeySequence(Qt::CTRL | Qt::Key_C));
  QAction * cut = act(tr("Cu&t"), tr("Cut"), "edit-cut", QKeySequence(Qt::CTRL | Qt::Key_X));
  QAction * paste = act(tr("&Paste"), tr("Paste"), "edit-paste", QKeySequence(Qt::CTRL | Qt::Key_V));
  QAction * del = act(tr("&Delete"), tr("Delete"), "edit-delete");
  QAction * selAll = act(tr("Select &All"), tr("Select All"), "edit-select-all", QKeySequence(Qt::CTRL | Qt::Key_A));
  QAction * undo = act(tr("&Undo"), tr("Undo"), "edit-undo", QKeySequence(Qt::CTRL | Qt::Key_Z));
  QAction * redo = act(tr("Re&do"), tr("Redo"), "edit-redo", QKeySequence(Qt::CTRL | Qt::Key_Y));
  QAction * find = act(tr("&Find..."), tr("Find"), "edit-find", QKeySequence(Qt::CTRL | Qt::Key_F));
  QAction * replace = act(tr("&Replace..."), tr("Replace"), "edit-find-replace", QKeySequence(Qt::CTRL | Qt::Key_H));
  QAction * findNextA = act(tr("Find &Next"), tr("Find next"), "go-down", QKeySequence(Qt::Key_F3));
  QAction * goTo = act(tr("&Go to Line Number..."), tr("Go to line"), "go-jump", QKeySequence(Qt::CTRL | Qt::Key_G));
  QAction * prefs = act(tr("&Preferences..."), tr("Preferences"), "preferences-system");
  QAction * help = act(tr("&Help"), tr("Editor help"), "help-browser");
  saveAll->setEnabled(false);   // jedno okno edytora = jeden plik; "wszystkie" – później
  help->setEnabled(false);

  connect(saveA, &QAction::triggered, this, [this] { save(); });
  connect(reloadA, &QAction::triggered, this, &EditorWindow::reload);
  connect(copy, &QAction::triggered, FEdit, &QPlainTextEdit::copy);
  connect(cut, &QAction::triggered, FEdit, &QPlainTextEdit::cut);
  connect(paste, &QAction::triggered, FEdit, &QPlainTextEdit::paste);
  connect(del, &QAction::triggered, FEdit, [this] { FEdit->textCursor().removeSelectedText(); });
  connect(selAll, &QAction::triggered, FEdit, &QPlainTextEdit::selectAll);
  connect(undo, &QAction::triggered, FEdit, &QPlainTextEdit::undo);
  connect(redo, &QAction::triggered, FEdit, &QPlainTextEdit::redo);
  connect(find, &QAction::triggered, this, [this] { showFind(false); });
  connect(replace, &QAction::triggered, this, [this] { showFind(true); });
  connect(findNextA, &QAction::triggered, this, [this] {
    if (FLastFind.isEmpty()) showFind(false);
    else findNext(FLastFind, FLastCase, FLastWord, FLastDown);
  });
  connect(goTo, &QAction::triggered, this, &EditorWindow::goToLine);
  connect(prefs, &QAction::triggered, this, [this] {
    PreferencesDialog dlg(this, "EditorInternalSheet");
    if (dlg.exec() == QDialog::Accepted)
    {
      FEdit->setLineWrapMode(config().EditorWordWrap ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
      QFont f = config().EditorFontName.isEmpty() ? QFontDatabase::systemFont(QFontDatabase::FixedFont)
                                                  : QFont(config().EditorFontName);
      f.setPointSize(config().EditorFontSize);
      FEdit->setFont(f);
      applyColors();
      FEdit->setTabStopDistance(FEdit->fontMetrics().horizontalAdvance(' ') * config().EditorTabSize);
    }
  });
  connect(FEdit, &QPlainTextEdit::undoAvailable, undo, &QAction::setEnabled);
  connect(FEdit, &QPlainTextEdit::redoAvailable, redo, &QAction::setEnabled);
  undo->setEnabled(false);
  redo->setEnabled(false);

  // Encoding: DefaultEncodingAction (systemowe) i UTF8EncodingAction
  auto * encMenu = new QMenu(tr("Encoding"), this);
  auto * encGroup = new QActionGroup(this);
  const QByteArray systemEnc = QStringConverter::nameForEncoding(QStringConverter::System);
  const QList<QPair<QString, QByteArray>> encs = {{tr("Default (%1)").arg(QString(systemEnc)), systemEnc},
                                                   {"UTF-8", "UTF-8"},
                                                   {"ISO-8859-2", "ISO-8859-2"},
                                                   {"Windows-1250", "windows-1250"}};
  for (const auto & e : encs)
  {
    QAction * a = encMenu->addAction(e.first);
    a->setCheckable(true);
    a->setData(e.second);
    encGroup->addAction(a);
    connect(a, &QAction::triggered, this, [this, enc = e.second] {
      if (FEdit->document()->isModified() &&
          QMessageBox::question(this, tr("Confirm"),
                                tr("File was modified. Changes will be lost, if file is reloaded using different "
                                   "encoding. Continue?"), QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok)
        return;
      load(enc);
    });
  }

  auto * tb = addToolBar(tr("ToolBar"));
  tb->setMovable(false);
  tb->setIconSize(QSize(16, 16));
  tb->addActions({saveA, saveAll, reloadA});
  tb->addSeparator();
  tb->addActions({copy, cut, paste, del, selAll});
  tb->addSeparator();
  tb->addActions({undo, redo});
  tb->addSeparator();
  tb->addActions({find, replace, findNextA, goTo});
  tb->addSeparator();
  auto * encButton = new QToolButton(tb);
  encButton->setText(tr("Encoding"));
  encButton->setToolTip(tr("Change file encoding"));
  encButton->setMenu(encMenu);
  encButton->setPopupMode(QToolButton::InstantPopup);
  tb->addWidget(encButton);
  tb->addAction(prefs);
  tb->addSeparator();
  tb->addAction(help);

  // EditorPopup
  FEdit->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(FEdit, &QWidget::customContextMenuRequested, this, [=, this](const QPoint & pos) {
    QMenu m(this);
    m.addActions({undo, redo});
    m.addSeparator();
    m.addActions({cut, copy, paste, del});
    m.addSeparator();
    m.addAction(selAll);
    m.addSeparator();
    m.addActions({find, replace, findNextA, goTo});
    m.addSeparator();
    m.addAction(prefs);
    m.exec(FEdit->viewport()->mapToGlobal(pos));
  });

  // StatusBar: Line | Column | Character | Encoding | Modified
  const int widths[5] = {100, 80, 140, 120, 0};
  for (int i = 0; i < 5; ++i)
  {
    FStatus[i] = new QLabel(this);
    if (widths[i])
    {
      FStatus[i]->setMinimumWidth(widths[i]);
      statusBar()->addWidget(FStatus[i]);
    }
    else
      statusBar()->addWidget(FStatus[i], 1);
  }
  connect(FEdit, &QPlainTextEdit::cursorPositionChanged, this, &EditorWindow::updateStatus);
  connect(FEdit->document(), &QTextDocument::modificationChanged, this, &EditorWindow::updateStatus);

  load(FEncoding);
  for (QAction * a : encGroup->actions())
    a->setChecked(a->data().toByteArray() == FEncoding);
}

bool EditorWindow::load(const QByteArray & encoding)
{
  QFile f(FFile);
  if (!f.open(QIODevice::ReadOnly))
  {
    QMessageBox::critical(this, tr("Error"), tr("Error loading file '%1'.").arg(FFile) + "\n\n" + f.errorString());
    return false;
  }
  QByteArray data = f.readAll();
  FBom = data.startsWith("\xEF\xBB\xBF");
  if (FBom)
    data.remove(0, 3);
  FCrLf = data.contains("\r\n");
  auto decoder = QStringDecoder(encoding.constData());
  QString text = decoder.isValid() ? decoder.decode(data) : QString();
  if (!decoder.isValid() || decoder.hasError())
  {
    // EDITOR_ENCODING_ERROR + EDITOR_ENCODING_REVERTED
    QMessageBox::warning(this, tr("Warning"),
                         tr("Error loading file '%1' using '%2' encoding.").arg(QFileInfo(FFile).fileName(),
                                                                                QString(encoding)) + "\n\n" +
                           tr("Falling back to '%1' encoding.").arg("ISO-8859-1"));
    text = QString::fromLatin1(data);
    FEncoding = "ISO-8859-1";
  }
  else
    FEncoding = encoding;
  if (FCrLf)
    text.replace("\r\n", "\n");
  FEdit->setPlainText(text);
  FEdit->document()->setModified(false);
  updateStatus();
  return true;
}

bool EditorWindow::save()
{
  QString text = FEdit->toPlainText();
  if (FCrLf)
    text.replace("\n", "\r\n");   // zachowaj końce wierszy pliku
  auto encoder = QStringEncoder(FEncoding.constData());
  QByteArray data = encoder.isValid() ? QByteArray(encoder.encode(text)) : text.toUtf8();
  if (FBom)
    data.prepend("\xEF\xBB\xBF");
  QSaveFile f(FFile);
  if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit())
  {
    QMessageBox::critical(this, tr("Error"), tr("Cannot write to file '%1'.").arg(FFile) + "\n\n" + f.errorString());
    return false;
  }
  FEdit->document()->setModified(false);
  emit saved(FFile);
  return true;
}

void EditorWindow::reload()
{
  if (FEdit->document()->isModified() &&
      QMessageBox::question(this, tr("Confirm"), tr("File was modified. Changes will be lost, if file is reloaded. Continue?"),
                            QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok)
    return;
  const int line = FEdit->textCursor().blockNumber();
  load(FEncoding);
  QTextCursor c(FEdit->document()->findBlockByNumber(line));
  FEdit->setTextCursor(c);
}

void EditorWindow::setUploading(bool uploading)
{
  FUploading = uploading;
  updateStatus();
}

void EditorWindow::updateStatus()
{
  const QTextCursor c = FEdit->textCursor();
  // EDITOR_LINE_STATUS, EDITOR_COLUMN_STATUS, EDITOR_CHARACTER_STATUS2, EDITOR_ENCODING_STATUS, EDITOR_MODIFIED
  FStatus[0]->setText(tr("Line: %1/%2").arg(c.blockNumber() + 1).arg(FEdit->document()->blockCount()));
  FStatus[1]->setText(tr("Column: %1").arg(c.positionInBlock() + 1));
  const QString line = c.block().text();
  if (c.positionInBlock() < line.size())
  {
    const uint ch = line.at(c.positionInBlock()).unicode();
    FStatus[2]->setText(tr("Character: %1 (0x%2)").arg(ch).arg(ch, 2, 16, QChar('0')));
  }
  else
    FStatus[2]->clear();
  FStatus[3]->setText(tr("Encoding: %1").arg(QString(FEncoding)));
  FStatus[4]->setText(FUploading ? tr("Saving...") : FEdit->document()->isModified() ? tr("Modified") : QString());
}

bool EditorWindow::findNext(const QString & text, bool matchCase, bool wholeWord, bool down, bool showNotFound)
{
  FLastFind = text;
  FLastCase = matchCase;
  FLastWord = wholeWord;
  FLastDown = down;
  QTextDocument::FindFlags flags;
  if (matchCase) flags |= QTextDocument::FindCaseSensitively;
  if (wholeWord) flags |= QTextDocument::FindWholeWords;
  if (!down) flags |= QTextDocument::FindBackward;
  if (FEdit->find(text, flags))
    return true;
  if (showNotFound)
    QMessageBox::information(this, windowTitle(), tr("Could not find the string '%1'.").arg(text));   // EDITOR_FIND_END
  return false;
}

int EditorWindow::replaceAll(const QString & text, const QString & with, bool matchCase, bool wholeWord)
{
  QTextDocument::FindFlags flags;
  if (matchCase) flags |= QTextDocument::FindCaseSensitively;
  if (wholeWord) flags |= QTextDocument::FindWholeWords;
  QTextCursor c(FEdit->document());
  c.beginEditBlock();   // jedno "Undo" dla całej zamiany
  int n = 0;
  QTextCursor found = FEdit->document()->find(text, 0, flags);
  while (!found.isNull())
  {
    found.insertText(with);
    ++n;
    found = FEdit->document()->find(text, found, flags);
  }
  c.endEditBlock();
  QMessageBox::information(this, windowTitle(), tr("Total replacements performed: %1").arg(n));   // EDITOR_REPLACE_END
  return n;
}

void EditorWindow::showFind(bool replace)
{
  auto * dlg = new FindDialog(this, replace, FEdit->textCursor().hasSelection() ? FEdit->textCursor().selectedText()
                                                                              : FLastFind);
  dlg->setAttribute(Qt::WA_DeleteOnClose);
  dlg->show();
}

void EditorWindow::goToLine()
{
  bool ok = false;
  // EDITOR_GO_TO_LINE / EDITOR_LINE_NUMBER / EDITOR_INVALID_LINE
  const QString s = QInputDialog::getText(this, tr("Go to line"), tr("Line number:"), QLineEdit::Normal,
                                          QString::number(FEdit->textCursor().blockNumber() + 1), &ok);
  if (!ok)
    return;
  bool num = false;
  const int line = s.trimmed().toInt(&num);
  if (!num || line < 1 || line > FEdit->document()->blockCount())
  {
    QMessageBox::warning(this, tr("Warning"), tr("Invalid line number."));
    return;
  }
  FEdit->setTextCursor(QTextCursor(FEdit->document()->findBlockByNumber(line - 1)));
  FEdit->centerCursor();
}

void EditorWindow::closeEvent(QCloseEvent * e)
{
  if (FEdit->document()->isModified())
  {
    // SAVE_CHANGES
    const auto r = QMessageBox::question(this, tr("Confirm"), tr("File was modified. Save changes?"),
                                         QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
    if (r == QMessageBox::Cancel || (r == QMessageBox::Yes && !save()))
    {
      e->ignore();
      return;
    }
  }
  e->accept();
}

// ---------------------------------------------------------------------------
FindDialog::FindDialog(EditorWindow * editor, bool replace, const QString & initial)
  : QDialog(editor), FEditor(editor)
{
  setWindowTitle(replace ? tr("Replace") : tr("Find"));
  auto * grid = new QGridLayout(this);
  FWhat = new QLineEdit(initial);
  auto * whatLabel = new QLabel(tr("Fi&nd what:"));
  whatLabel->setBuddy(FWhat);
  grid->addWidget(whatLabel, 0, 0);
  grid->addWidget(FWhat, 0, 1);
  int row = 1;
  if (replace)
  {
    FWith = new QLineEdit;
    auto * withLabel = new QLabel(tr("Re&place with:"));
    withLabel->setBuddy(FWith);
    grid->addWidget(withLabel, row, 0);
    grid->addWidget(FWith, row++, 1);
  }
  FWord = new QCheckBox(tr("Match &whole word only"));
  FCase = new QCheckBox(tr("Match &case"));
  grid->addWidget(FWord, row++, 0, 1, 2);
  grid->addWidget(FCase, row, 0);
  auto * dir = new QGroupBox(tr("Direction"));
  auto * up = new QRadioButton(tr("&Up"));
  FDown = new QRadioButton(tr("&Down"));
  FDown->setChecked(true);
  auto * dl = new QHBoxLayout(dir);
  dl->addWidget(up);
  dl->addWidget(FDown);
  dir->setVisible(!replace);
  grid->addWidget(dir, row++, 1);

  auto * buttons = new QVBoxLayout;
  auto * next = new QPushButton(tr("&Find Next"));
  next->setDefault(true);
  buttons->addWidget(next);
  connect(next, &QPushButton::clicked, this, [this] { FEditor->findNext(FWhat->text(), FCase->isChecked(),
                                                                      FWord->isChecked(), FDown->isChecked()); });
  if (replace)
  {
    auto * rep = new QPushButton(tr("&Replace"));
    auto * all = new QPushButton(tr("Replace &All"));
    buttons->addWidget(rep);
    buttons->addWidget(all);
    connect(rep, &QPushButton::clicked, this, [this] {
      auto * edit = FEditor->findChild<QPlainTextEdit *>();
      const Qt::CaseSensitivity cs = FCase->isChecked() ? Qt::CaseSensitive : Qt::CaseInsensitive;
      if (edit->textCursor().selectedText().compare(FWhat->text(), cs) == 0)
        edit->textCursor().insertText(FWith->text());
      FEditor->findNext(FWhat->text(), FCase->isChecked(), FWord->isChecked(), true);
    });
    connect(all, &QPushButton::clicked, this, [this] {
      FEditor->replaceAll(FWhat->text(), FWith->text(), FCase->isChecked(), FWord->isChecked());
    });
  }
  auto * cancel = new QPushButton(tr("Cancel"));
  connect(cancel, &QPushButton::clicked, this, &QDialog::close);
  buttons->addWidget(cancel);
  buttons->addStretch();
  grid->addLayout(buttons, 0, 2, row + 1, 1);
  FWhat->selectAll();
}

// Editor.FontColor / Editor.BackgroundColor (0 = kolory domyślne)
void EditorWindow::applyColors()
{
  auto tcolor = [](int c) { return QColor(c & 0xFF, (c >> 8) & 0xFF, (c >> 16) & 0xFF); };
  QPalette p = QApplication::palette(FEdit);
  if (config().EditorFontColor)
    p.setColor(QPalette::Text, tcolor(config().EditorFontColor));
  if (config().EditorBackgroundColor)
    p.setColor(QPalette::Base, tcolor(config().EditorBackgroundColor));
  FEdit->setPalette(p);
}
