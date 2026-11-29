// SPDX-License-Identifier: GPL-3.0-or-later
#include "msgdlg.h"

#include "winlook.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDialog>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QTimer>
#include <cstdio>
#include <QTime>
#include <QVBoxLayout>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("MessageDlg", s); }

// AnswerNameAndCaption
QString answerCaption(unsigned a)
{
  switch (a)
  {
    case MessageDlg::Yes: return tr("&Yes");
    case MessageDlg::No: return tr("&No");
    case MessageDlg::OK: return tr("OK");
    case MessageDlg::Cancel: return tr("Cancel");
    case MessageDlg::YesToAll: return tr("Yes to A&ll");     // YES_TO_ALL_BUTTON
    case MessageDlg::NoToAll: return tr("N&o to All");
    case MessageDlg::Abort: return tr("&Abort");
    case MessageDlg::Retry: return tr("&Retry");
    case MessageDlg::Ignore: return tr("&Ignore");
    case MessageDlg::Skip: return tr("&Skip");               // SKIP_BUTTON
    case MessageDlg::All: return tr("A&ll");                  // ALL_BUTTON
    case MessageDlg::Help: return tr("&Help");
  }
  return QString();
}

// CancelAnswer: przycisk dla Esc/zamknięcia okna
unsigned cancelAnswer(unsigned answers)
{
  for (unsigned a : {MessageDlg::Cancel, MessageDlg::Abort, MessageDlg::No, MessageDlg::OK})
    if (answers & a)
      return a;
  return MessageDlg::Cancel;
}

class MessageForm : public QDialog
{
public:
  using QDialog::QDialog;
  QString FormText;   // GetFormText (Ctrl+C)
protected:
  void keyPressEvent(QKeyEvent * e) override
  {
    if (e->matches(QKeySequence::Copy))
    {
      QApplication::clipboard()->setText(FormText);
      return;
    }
    QDialog::keyPressEvent(e);
  }
};

} // namespace

QString MessageDlg::mainInstruction(const QString & text)
{
  return "**" + text + "**";
}

// TMessageForm::Create
unsigned MessageDlg::show(QWidget * parent, const QString & message, Type type, unsigned answers, const Params & params)
{
  if (answers == 0)
    answers = OK;
  const unsigned defaultAnswer =
    (params.DefaultAnswer & answers) ? params.DefaultAnswer : (answers & Yes) ? Yes : (answers & OK) ? OK : Retry;
  const unsigned cancel = cancelAnswer(answers);

  MessageForm d(parent);
  d.setObjectName("MessageForm");
  static const char * const captions[] = {QT_TRANSLATE_NOOP("MessageDlg", "Warning"), QT_TRANSLATE_NOOP("MessageDlg", "Error"),
                                          QT_TRANSLATE_NOOP("MessageDlg", "Information"),
                                          QT_TRANSLATE_NOOP("MessageDlg", "Confirm")};
  d.setWindowTitle(params.Caption.isEmpty() ? tr(captions[type]) : params.Caption);
  d.setSizeGripEnabled(false);
  auto * root = new QVBoxLayout(&d);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  // Panel treści (ContentsPanel): tło okna listy, ikona po lewej, nagłówek i treść
  const WinLook::Colors & c = WinLook::colors();
  auto * panel = new QWidget(&d);
  panel->setAutoFillBackground(true);
  QPalette pp = panel->palette();
  pp.setColor(QPalette::Window, c.Base);
  panel->setPalette(pp);
  auto * h = new QHBoxLayout(panel);
  h->setContentsMargins(8, 13, 8, 13);   // mcHorzMargin, mcVertMargin
  h->setSpacing(12);                      // mcHorzSpacing
  static const char * const icons[] = {"dialog-warning", "show-error", "about", "show-query"};
  auto * icon = new QLabel(panel);
  icon->setPixmap(QIcon::fromTheme(icons[type]).pixmap(32, 32));
  icon->setAlignment(Qt::AlignTop);
  h->addWidget(icon, 0, Qt::AlignTop);
  auto * texts = new QVBoxLayout;
  texts->setSpacing(13);
  h->addLayout(texts, 1);

  // ExtractMainInstructions: "**nagłówek**reszta"
  QString body = message, main;
  if (body.startsWith("**"))
  {
    const int end = int(body.indexOf("**", 2));
    if (end > 0)
    {
      main = body.mid(2, end - 2);
      body = body.mid(end + 2);
    }
  }
  body = body.trimmed();
  const int maxWidth = qMin(560, (d.screen() ? d.screen()->availableGeometry().width() : 1024) - 100);
  if (!main.isEmpty())
  {
    // Nagłówek (motyw TEXT_MAININSTRUCTION: Segoe UI 12 pt, #003399)
    auto * l = new QLabel(main.trimmed(), panel);
    l->setObjectName("MainMessageLabel");
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    QFont f = l->font();
    f.setPixelSize(16);
    l->setFont(f);
    QPalette lp = l->palette();
    lp.setColor(QPalette::WindowText, c.Dark ? c.Link : QColor(0x00, 0x33, 0x99));
    l->setPalette(lp);
    l->setMaximumWidth(maxWidth);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    texts->addWidget(l);
  }
  if (!body.isEmpty())
  {
    auto * l = new QLabel(body, panel);
    l->setObjectName("MessageLabel");
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    l->setMaximumWidth(maxWidth);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    texts->addWidget(l);
  }
  // Szczegóły (MessageMemo, 86 px)
  QPlainTextEdit * memo = nullptr;
  if (!params.MoreMessages.trimmed().isEmpty())
  {
    memo = new QPlainTextEdit(params.MoreMessages.trimmed(), panel);
    memo->setObjectName("MessageMemo");
    memo->setReadOnly(true);
    memo->setFixedHeight(86 - 13);
    memo->setMinimumWidth(400);
    texts->addWidget(memo);
  }
  texts->addStretch(1);
  panel->setMinimumWidth(memo ? 400 : 310);   // mcMinDialogwithMoreMessagesWidth / mcMinDialogWidth
  root->addWidget(panel);

  // Pasek przycisków: "Nie pytaj mnie więcej" po lewej, przyciski (min. 80 px) po prawej
  auto * bar = new QHBoxLayout;
  bar->setContentsMargins(8, 7, 8, 7);   // mcHorzMargin, mcButtonVertMargin
  bar->setSpacing(5);                     // mcButtonSpacing
  QCheckBox * never = nullptr;
  if (params.NeverAskAgainCheck)
  {
    never = new QCheckBox(params.NeverAskAgainCaption.isEmpty() ? tr("Never ask me a&gain") : params.NeverAskAgainCaption, &d);
    never->setObjectName("NeverAskAgainCheck");
    never->setChecked(params.NeverAskAgainChecked);
    bar->addWidget(never);
  }
  bar->addStretch(1);
  unsigned result = cancel;
  QPushButton * timeoutButton = nullptr;
  QString timeoutCaption;
  QStringList buttonCaptions;
  for (unsigned a = Yes; a <= Help; a <<= 1)
  {
    if (!(answers & a))
      continue;
    QString caption = answerCaption(a);
    std::function<void()> onClick;
    for (const Alias & al : params.Aliases)
      if (al.Button == a)
      {
        if (!al.Caption.isEmpty())
          caption = al.Caption;
        onClick = al.OnClick;
      }
    auto * b = new QPushButton(caption, &d);
    b->setMinimumWidth(80);
    b->setAutoDefault(false);
    if (a == defaultAnswer)
    {
      b->setDefault(true);
      b->setFocus();
    }
    if (a == Help)
      b->setEnabled(false);
    QObject::connect(b, &QPushButton::clicked, &d, [&d, &result, a, onClick] {
      if (onClick)
      {
        onClick();
        return;
      }
      result = a;
      d.accept();
    });
    bar->addWidget(b);
    buttonCaptions << QString(caption).remove('&');
    if (params.Timeout > 0 && a == params.TimeoutAnswer)
    {
      timeoutButton = b;
      timeoutCaption = caption;
    }
  }
  root->addLayout(bar);

  // Odliczanie (TIMEOUT_BUTTON "%s (%d s)")
  QTimer timer;
  int remaining = params.Timeout;
  if (timeoutButton)
  {
    timeoutButton->setText(tr("%1 (%2 s)").arg(timeoutCaption).arg(remaining));
    QObject::connect(&timer, &QTimer::timeout, &d, [&] {
      if (--remaining <= 0)
      {
        result = params.TimeoutAnswer;
        d.accept();
        return;
      }
      timeoutButton->setText(tr("%1 (%2 s)").arg(timeoutCaption).arg(remaining));
    });
    timer.start(1000);
  }

  // GetFormText: tytuł, treść, szczegóły i przyciski oddzielone liniami
  const QString divider = QString(27, '-') + "\n";
  d.FormText = divider + d.windowTitle() + "\n" + divider + (main.isEmpty() ? QString() : main.trimmed() + "\n\n") + body + "\n" +
               divider + (memo ? memo->toPlainText() + "\n" + divider : QString()) + buttonCaptions.join("   ") + "\n" + divider;

  d.layout()->setSizeConstraint(QLayout::SetFixedSize);
  // Testy: TUXSCP_TEST_DIALOG_CLOSE=ms – okno zamykane (jak Esc) po tym czasie, z działającą pętlą zdarzeń
  if (const int ms = qEnvironmentVariableIntValue("TUXSCP_TEST_DIALOG_CLOSE"); ms > 0)
    QTimer::singleShot(ms, &d, &QDialog::reject);
  d.exec();   // zamknięcie okna/Esc – przycisk anulowania (result bez zmian)
  if (params.NeverAskAgain)
    *params.NeverAskAgain = never && never->isChecked();
  return result;
}

void MessageDlg::error(QWidget * parent, const QString & message, const QString & moreMessages)
{
  Params p;
  p.MoreMessages = moreMessages;
  show(parent, message, Error, OK, p);
}

void MessageDlg::operationError(QWidget * parent, const QString & error)
{
  // "Komunikat.\n\nszczegóły z serwera" (RemoteWorker::errorText) – szczegóły w polu pod treścią,
  // jak ExtException z MoreMessages w WinSCP
  const int split = int(error.indexOf("\n\n"));
  if (split < 0 || error.startsWith("**"))
    MessageDlg::error(parent, error);
  else
    MessageDlg::error(parent, error.left(split), error.mid(split + 2));
}

void MessageDlg::warning(QWidget * parent, const QString & message)
{
  show(parent, message, Warning, OK);
}

void MessageDlg::information(QWidget * parent, const QString & message)
{
  show(parent, message, Information, OK);
}

bool MessageDlg::confirm(QWidget * parent, const QString & message, unsigned answers)
{
  const unsigned a = show(parent, message, Confirmation, answers);
  return a == Yes || a == OK;
}
