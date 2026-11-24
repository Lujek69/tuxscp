// SPDX-License-Identifier: GPL-3.0-or-later
// Wbudowany edytor (TEditorForm, upstream/source/forms/Editor.dfm).
#pragma once

#include <QDialog>
#include <QMainWindow>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QRadioButton;

class EditorWindow : public QMainWindow
{
  Q_OBJECT
public:
  // caption: np. "/home/test/plik.txt - test@host" (tytuł: "<caption> - Editor - LinuxSCP")
  EditorWindow(const QString & localFile, const QString & caption, QWidget * parent = nullptr);

  QString fileName() const { return FFile; }
  // Właściciel informuje o stanie odsyłania pliku na serwer
  void setUploading(bool uploading);

  bool findNext(const QString & text, bool matchCase, bool wholeWord, bool down, bool showNotFound = true);
  int replaceAll(const QString & text, const QString & with, bool matchCase, bool wholeWord);

signals:
  void saved(const QString & localFile);

protected:
  void closeEvent(QCloseEvent * e) override;

private:
  void applyColors();
  bool load(const QByteArray & encoding);
  bool save();
  void reload();
  void updateStatus();
  void showFind(bool replace);
  void goToLine();

  QString FFile;
  QPlainTextEdit * FEdit;
  QByteArray FEncoding = "UTF-8";
  bool FBom = false;
  bool FCrLf = false;
  bool FUploading = false;
  QLabel * FStatus[5];
  QString FLastFind;
  bool FLastCase = false, FLastWord = false, FLastDown = true;
};

// Okno Find / Replace (odpowiednik standardowego okna Windows używanego przez WinSCP)
class FindDialog : public QDialog
{
  Q_OBJECT
public:
  FindDialog(EditorWindow * editor, bool replace, const QString & initial);

private:
  EditorWindow * FEditor;
  QLineEdit * FWhat;
  QLineEdit * FWith = nullptr;
  QCheckBox * FCase;
  QCheckBox * FWord;
  QRadioButton * FDown;
};
