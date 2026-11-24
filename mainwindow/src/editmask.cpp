// SPDX-License-Identifier: GPL-3.0-or-later
#include "editmask.h"
#include "dfmform.h"
#include "filemasks.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDialog>
#include <QEvent>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolTip>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("EditMask", s); }

class HintFilter : public QObject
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

QStringList lines(QPlainTextEdit * e)
{
  return e->toPlainText().split('\n');
}

} // namespace

void EditMask::installHint(QLabel * label, bool withDirectories)
{
  if (!label)
    return;
  QStringList parts = {
    tr("* matches any number of characters.\n? matches exactly one character.\n[abc] matches one character from the set.\n"
       "[a-z] matches one character from the range.\nExample: *.html; photo??.png"),
    tr(">size matches file larger than size\n<size matches file smaller than size\n>yyyy-mm-dd matches file modified after "
       "the date\n<yyyy-mm-dd matches file modified before the date\nExample: *.zip>1G; <2012-01-21")};
  if (withDirectories)
    parts << tr("Masks are separated by semicolon or comma.\nPlace exclude masks after pipe.");
  parts << tr("Mask can be extended with path mask.\nExample: */public_html/*.html");
  if (withDirectories)
    parts << tr("Mask ending with slash selects directories.");
  parts << tr("See help for more options.");
  label->setToolTip(parts.join("\n \n"));
  label->setToolTipDuration(30000);
  QPalette p = label->palette();
  p.setColor(QPalette::WindowText, p.color(QPalette::Link));
  label->setPalette(p);
  label->setCursor(Qt::PointingHandCursor);
  label->installEventFilter(new HintFilter(label));
}

bool EditMask::edit(QWidget * parent, QString & mask)
{
  QDialog d(parent);
  DfmForm::build(&d, ":/forms/EditMask.json");
  installHint(d.findChild<QLabel *>("MaskHintText"), false);
  d.findChild<QWidget *>("HelpButton")->setEnabled(false);
  const char * names[4] = {"IncludeFileMasksMemo", "ExcludeFileMasksMemo", "IncludeDirectoryMasksMemo", "ExcludeDirectoryMasksMemo"};
  QPlainTextEdit * memo[4];
  for (int i = 0; i < 4; ++i)
  {
    memo[i] = d.findChild<QPlainTextEdit *>(names[i]);
    memo[i]->setLineWrapMode(QPlainTextEdit::NoWrap);
  }
  auto * result = d.findChild<QPlainTextEdit *>("MaskMemo");
  result->setReadOnly(true);
  result->setBackgroundRole(QPalette::Window);   // ReadOnlyControl
  auto * all = d.findChild<QCheckBox *>("ExcludeDirectoryAllCheck");
  QString savedExclude;
  bool changing = false;

  QStringList lists[4];
  FileMasks::split(mask, lists);
  auto update = [&] {
    QStringList l[4];
    for (int i = 0; i < 4; ++i) l[i] = lines(memo[i]);
    const QString composed = FileMasks::compose(l);
    QString error;
    result->setPlainText(FileMasks(composed).isValid(&error) ? composed : error);
    d.findChild<QPushButton *>("OKBtn")->setEnabled(error.isEmpty());
  };
  for (int i = 0; i < 4; ++i)
    memo[i]->setPlainText(lists[i].join('\n'));
  {
    const QString t = memo[3]->toPlainText().trimmed();
    all->setChecked(t == "*" || t == "*/");
  }
  for (int i = 0; i < 3; ++i)
    QObject::connect(memo[i], &QPlainTextEdit::textChanged, &d, update);
  QObject::connect(memo[3], &QPlainTextEdit::textChanged, &d, [&] {
    if (!changing)
    {
      changing = true;
      const QString t = memo[3]->toPlainText().trimmed();
      all->setChecked(t == "*" || t == "*/");
      changing = false;
    }
    update();
  });
  // "Wszystkie (bez rekurencji)": wykluczone katalogi = "*", odznaczenie przywraca poprzednie
  QObject::connect(all, &QCheckBox::toggled, &d, [&](bool on) {
    if (changing)
      return;
    changing = true;
    if (on)
    {
      savedExclude = memo[3]->toPlainText();
      memo[3]->setPlainText("*");
    }
    else
      memo[3]->setPlainText(savedExclude);
    changing = false;
    update();
  });
  QObject::connect(d.findChild<QPushButton *>("ClearButton"), &QPushButton::clicked, &d, [&] {
    for (QPlainTextEdit * m : memo) m->clear();
    all->setChecked(false);
    update();
  });
  QObject::connect(d.findChild<QPushButton *>("OKBtn"), &QPushButton::clicked, &d, &QDialog::accept);
  QObject::connect(d.findChild<QPushButton *>("CancelBtn"), &QPushButton::clicked, &d, &QDialog::reject);
  update();
  if (d.exec() != QDialog::Accepted)
    return false;
  mask = result->toPlainText();
  return true;
}
