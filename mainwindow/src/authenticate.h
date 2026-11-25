// SPDX-License-Identifier: GPL-3.0-or-later
// Okno łączenia jak TAuthenticateForm (Authenticate.dfm): animacja po lewej, dziennik postępu
// (LogView), w tym samym oknie pytania o nazwę użytkownika/hasło (PasswordPanel z "Zapamiętaj hasło
// dla tej sesji") i baner serwera SSH (BannerPanel z "Nigdy nie pokazuj więcej tego banera").
// Zamknięcie okna (Esc/X) podczas łączenia przerywa połączenie.
#pragma once

#include <QDialog>

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QEventLoop;

class AuthenticateDialog : public QDialog
{
  Q_OBJECT
public:
  AuthenticateDialog(QWidget * parent, const QString & sessionName);

  void addLog(const QString & message);   // TAuthenticateForm::Log
  // PromptUser: pusty QString() = anulowano; remember – stan "Zapamiętaj hasło dla tej sesji"
  QString prompt(const QString & title, const QString & prompt, bool echo, bool isPassword, bool * remember);
  // Banner: czeka na "Kontynuuj"; false = okno zamknięte (przerwanie)
  bool banner(const QString & text, bool & neverShowAgain);

signals:
  void aborted();   // okno zamknięte podczas łączenia

protected:
  void reject() override;
  void keyPressEvent(QKeyEvent * e) override;

private:
  class Animation;
  void adjustHeight();
  QWidget * FLeftPanel = nullptr;
  Animation * FAnimation = nullptr;
  QListWidget * FLogView = nullptr;
  QWidget * FPasswordPanel = nullptr;
  QLabel * FInstructionsLabel = nullptr;
  QLabel * FPromptLabel = nullptr;
  QLineEdit * FPromptEdit = nullptr;
  QCheckBox * FRememberCheck = nullptr;
  QPushButton * FOkButton = nullptr;
  QWidget * FBannerPanel = nullptr;
  QPlainTextEdit * FBannerMemo = nullptr;
  QCheckBox * FNeverShowAgainCheck = nullptr;
  QEventLoop * FLoop = nullptr;   // pętla czekająca na odpowiedź (hasło/baner)
  bool FAborted = false;
};
