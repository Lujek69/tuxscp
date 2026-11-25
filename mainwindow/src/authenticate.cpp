// SPDX-License-Identifier: GPL-3.0-or-later
#include "authenticate.h"
#include "config.h"

#include "winlook.h"

#include <QCheckBox>
#include <QEventLoop>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>

// AnimationPaintBox: kręcący się łuk 32×32 (w WinSCP animacja z zasobów, tu własna)
class AuthenticateDialog::Animation : public QWidget
{
public:
  explicit Animation(QWidget * parent) : QWidget(parent)
  {
    setFixedSize(32, 32);
    FTimer.setInterval(60);
    connect(&FTimer, &QTimer::timeout, this, [this] {
      FAngle = (FAngle + 24) % 360;
      update();
    });
    FTimer.start();
  }
  void setRunning(bool running)
  {
    running ? FTimer.start() : FTimer.stop();
    update();
  }

protected:
  void paintEvent(QPaintEvent *) override
  {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const WinLook::Colors & c = WinLook::colors();
    const QRectF r(4, 4, 24, 24);
    p.setPen(QPen(c.Dark ? QColor(0x45, 0x45, 0x45) : QColor(0xdd, 0xe4, 0xee), 4));
    p.drawEllipse(r);
    QPen arc(c.Dark ? c.Link : QColor(0x00, 0x66, 0xcc), 4);
    arc.setCapStyle(Qt::RoundCap);
    p.setPen(arc);
    if (FTimer.isActive())
      p.drawArc(r, -FAngle * 16, 100 * 16);
    else
      p.drawEllipse(r);   // oczekiwanie na użytkownika – pełny okrąg
  }

private:
  QTimer FTimer;
  int FAngle = 0;
};

AuthenticateDialog::AuthenticateDialog(QWidget * parent, const QString & sessionName) : QDialog(parent)
{
  setObjectName("AuthenticateForm");
  setWindowTitle(sessionName);
  setModal(true);
  const WinLook::Colors & c = WinLook::colors();
  auto * root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  // TopPanel: LeftPanel (tło okna listy, animacja) + LogView bez ramki
  auto * top = new QWidget(this);
  top->setObjectName("TopPanel");
  auto * th = new QHBoxLayout(top);
  th->setContentsMargins(0, 0, 0, 0);
  th->setSpacing(0);
  FLeftPanel = new QWidget(top);
  FLeftPanel->setObjectName("LeftPanel");
  FLeftPanel->setFixedWidth(48);
  FLeftPanel->setAutoFillBackground(true);
  QPalette lp = FLeftPanel->palette();
  lp.setColor(QPalette::Window, c.Base);
  FLeftPanel->setPalette(lp);
  FAnimation = new Animation(FLeftPanel);
  FAnimation->move(8, 11);
  th->addWidget(FLeftPanel);
  FLogView = new QListWidget(top);
  FLogView->setObjectName("LogView");
  FLogView->setFrameShape(QFrame::NoFrame);
  FLogView->setFocusPolicy(Qt::NoFocus);
  FLogView->setSelectionMode(QAbstractItemView::NoSelection);
  FLogView->setWordWrap(true);
  FLogView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  FLogView->setFixedSize(368, 126);
  FLogView->setStyleSheet("QListWidget#LogView { border: none; padding-top: 6px; }");
  th->addWidget(FLogView);
  root->addWidget(top);

  // PasswordPanel: instrukcje, etykieta i pole, "Zapamiętaj hasło dla tej sesji", OK/Anuluj/Pomoc
  FPasswordPanel = new QWidget(this);
  FPasswordPanel->setObjectName("PasswordPanel");
  auto * pv = new QVBoxLayout(FPasswordPanel);
  pv->setContentsMargins(8, 6, 8, 8);
  pv->setSpacing(3);
  FInstructionsLabel = new QLabel(FPasswordPanel);
  FInstructionsLabel->setObjectName("InstructionsLabel");
  FInstructionsLabel->setWordWrap(true);
  FInstructionsLabel->setTextFormat(Qt::PlainText);
  pv->addWidget(FInstructionsLabel);
  pv->addSpacing(5);
  FPromptLabel = new QLabel(FPasswordPanel);
  FPromptLabel->setObjectName("PromptLabel1");
  FPromptLabel->setWordWrap(true);
  pv->addWidget(FPromptLabel);
  FPromptEdit = new QLineEdit(FPasswordPanel);
  FPromptEdit->setObjectName("PromptEdit1");
  FPromptEdit->setMaxLength(250);
  FPromptLabel->setBuddy(FPromptEdit);
  pv->addWidget(FPromptEdit);
  pv->addSpacing(4);
  FRememberCheck = new QCheckBox(tr("&Remember password for this session"), FPasswordPanel);
  FRememberCheck->setObjectName("SessionRememberPasswordCheck");
  FRememberCheck->setChecked(config().SessionRememberPassword);   // Preferencje > Bezpieczeństwo
  auto * rh = new QHBoxLayout;
  rh->setContentsMargins(6, 0, 0, 0);
  rh->addWidget(FRememberCheck);
  pv->addLayout(rh);
  auto * pb = new QHBoxLayout;
  pb->setContentsMargins(0, 8, 0, 0);
  pb->setSpacing(6);
  pb->addStretch(1);
  FOkButton = new QPushButton(tr("OK"), FPasswordPanel);
  FOkButton->setObjectName("PasswordOKButton");
  auto * cancel = new QPushButton(tr("Cancel"), FPasswordPanel);
  cancel->setObjectName("PasswordCancelButton");
  auto * help = new QPushButton(tr("&Help"), FPasswordPanel);
  help->setEnabled(false);
  for (QPushButton * b : {FOkButton, cancel, help})
  {
    b->setMinimumWidth(80);
    pb->addWidget(b);
  }
  pv->addLayout(pb);
  connect(FOkButton, &QPushButton::clicked, this, [this] { if (FLoop) FLoop->exit(1); });
  connect(cancel, &QPushButton::clicked, this, [this] { if (FLoop) FLoop->exit(0); });
  FPasswordPanel->hide();
  root->addWidget(FPasswordPanel);

  // BannerPanel: treść banera (tło przycisku, tylko do odczytu), "Nigdy nie pokazuj…", Kontynuuj/Pomoc
  FBannerPanel = new QWidget(this);
  FBannerPanel->setObjectName("BannerPanel");
  auto * bv = new QVBoxLayout(FBannerPanel);
  bv->setContentsMargins(8, 8, 8, 8);
  bv->setSpacing(6);
  FBannerMemo = new QPlainTextEdit(FBannerPanel);
  FBannerMemo->setObjectName("BannerMemo");
  FBannerMemo->setReadOnly(true);
  FBannerMemo->setFixedHeight(110);
  QPalette mp = FBannerMemo->palette();
  mp.setColor(QPalette::Base, palette().color(QPalette::Window));
  FBannerMemo->setPalette(mp);
  bv->addWidget(FBannerMemo);
  auto * bh = new QHBoxLayout;
  bh->setSpacing(6);
  FNeverShowAgainCheck = new QCheckBox(tr("&Never show this banner again"), FBannerPanel);
  FNeverShowAgainCheck->setObjectName("NeverShowAgainCheck");
  bh->addSpacing(6);
  bh->addWidget(FNeverShowAgainCheck);
  bh->addStretch(1);
  auto * cont = new QPushButton(tr("Continue"), FBannerPanel);
  cont->setObjectName("BannerCloseButton");
  auto * bhelp = new QPushButton(tr("&Help"), FBannerPanel);
  bhelp->setEnabled(false);
  for (QPushButton * b : {cont, bhelp})
  {
    b->setMinimumWidth(80);
    bh->addWidget(b);
  }
  bv->addLayout(bh);
  connect(cont, &QPushButton::clicked, this, [this] { if (FLoop) FLoop->exit(1); });
  FBannerPanel->hide();
  root->addWidget(FBannerPanel);

  root->setSizeConstraint(QLayout::SetFixedSize);
}

void AuthenticateDialog::addLog(const QString & message)
{
  // Jak LogViewDrawItem: każdy komunikat jako osobny wiersz, przewinięcie do ostatniego
  for (const QString & line : message.split('\n', Qt::SkipEmptyParts))
    FLogView->addItem(line);
  FLogView->scrollToBottom();
}

QString AuthenticateDialog::prompt(const QString & title, const QString & prompt, bool echo, bool isPassword,
                                   bool * remember)
{
  if (FAborted)
    return QString();
  // Instrukcje: tytuł pytania, gdy różni się od etykiety (np. pytania serwera keyboard-interactive)
  // Pytanie serwera (keyboard-interactive) "instrukcja\n\npytanie": instrukcja nad polem (InstructionsLabel)
  QString label = prompt, instructions;
  // Bez pustego wiersza (np. PAM: "You are required to change…\nCurrent password:") – ostatni wiersz to pytanie
  const QString trimmed = prompt.trimmed();
  int split = int(trimmed.lastIndexOf("\n\n"));
  int skip = 2;
  if (split < 0)
  {
    split = int(trimmed.lastIndexOf('\n'));
    skip = 1;
  }
  if (split >= 0)
  {
    instructions = trimmed.left(split).trimmed();
    label = trimmed.mid(split + skip).trimmed();
  }
  const QString plainLabel = QString(label).remove('&').remove(':').trimmed();
  if (!label.contains('&'))
    label.prepend('&');
  if (instructions.isEmpty() && title.compare(plainLabel, Qt::CaseInsensitive) != 0)
    instructions = title;
  FInstructionsLabel->setText(instructions);
  FInstructionsLabel->setVisible(!instructions.isEmpty());
  FPromptLabel->setText(label);
  FPromptEdit->clear();
  FPromptEdit->setEchoMode(echo ? QLineEdit::Normal : QLineEdit::Password);
  FRememberCheck->setVisible(isPassword && remember);
  FPasswordPanel->show();
  FAnimation->setRunning(false);
  FOkButton->setDefault(true);
  FPromptEdit->setFocus();
  adjustHeight();
  connect(FPromptEdit, &QLineEdit::returnPressed, FOkButton, &QPushButton::click, Qt::UniqueConnection);

  QEventLoop loop;
  FLoop = &loop;
  const int r = loop.exec();
  FLoop = nullptr;
  QString answer;   // null = anulowano; puste hasło musi być niepuste-null (QString(""))
  if (r == 1 && !FAborted)
    answer = FPromptEdit->text().isNull() ? QString("") : FPromptEdit->text();
  if (remember)
    *remember = isPassword && FRememberCheck->isChecked() && !answer.isNull();
  FPromptEdit->clear();
  FPasswordPanel->hide();
  FAnimation->setRunning(true);
  adjustHeight();
  return answer;
}

bool AuthenticateDialog::banner(const QString & text, bool & neverShowAgain)
{
  if (FAborted)
    return false;
  FBannerMemo->setPlainText(text);
  // Baner w czcionce stałej szerokości, gdy wygląda na grafikę ASCII (BannerMonospacedFont)
  if (text.contains("  ") || text.contains("|") || text.contains("___"))
    FBannerMemo->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  FNeverShowAgainCheck->setChecked(false);
  FBannerPanel->show();
  FAnimation->setRunning(false);
  adjustHeight();
  QEventLoop loop;
  FLoop = &loop;
  const int r = loop.exec();
  FLoop = nullptr;
  neverShowAgain = FNeverShowAgainCheck->isChecked();
  FBannerPanel->hide();
  FAnimation->setRunning(true);
  adjustHeight();
  return r == 1 && !FAborted;
}

void AuthenticateDialog::adjustHeight()
{
  // Przy pytaniu dziennik zostaje krótszy (TopPanel 63 px), sam dziennik – wyższy
  const bool asking = FPasswordPanel->isVisible() || FBannerPanel->isVisible();
  FLogView->setFixedHeight(asking ? 80 : 126);
  FLogView->scrollToBottom();
  layout()->activate();
}

void AuthenticateDialog::reject()
{
  // Esc/zamknięcie przy pytaniu o hasło – Anuluj (uwierzytelnianie przerwane); poza tym – przerwanie połączenia
  if (FLoop && FPasswordPanel->isVisible())
  {
    FLoop->exit(0);
    return;
  }
  FAborted = true;
  if (FLoop)
    FLoop->exit(0);
  emit aborted();
}

void AuthenticateDialog::keyPressEvent(QKeyEvent * e)
{
  if (e->key() == Qt::Key_Escape && FBannerPanel->isVisible() && FLoop)
  {
    FLoop->exit(1);   // Esc na banerze – Kontynuuj (ModalResult = mrOk)
    return;
  }
  QDialog::keyPressEvent(e);
}
