// SPDX-License-Identifier: GPL-3.0-or-later
// Proste okno jak TCustomDialog (forms/Custom.cpp): etykiety nad polami, pola wyboru,
// OK / Anuluj / Pomoc w prawym dolnym rogu.
#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <functional>

// TCustomDialog: etykieta nad polem, pola na całą szerokość, OK / Anuluj / Pomoc w prawym dolnym rogu
class CustomDialog : public QDialog
{
public:
  CustomDialog(QWidget * parent, const QString & caption) : QDialog(parent)
  {
    setWindowTitle(caption);
    FLayout = new QVBoxLayout(this);
    FLayout->setContentsMargins(8, 8, 8, 8);
    FLayout->setSpacing(4);
    FButtons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Help);
    FButtons->button(QDialogButtonBox::Help)->setEnabled(false);
    connect(FButtons, &QDialogButtonBox::accepted, this, [this] { if (!Validate || Validate()) accept(); });
    connect(FButtons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    setMinimumWidth(352);
  }
  QLineEdit * addEdit(const QString & label, bool password)
  {
    auto * e = new QLineEdit;
    if (password)
    {
      e->setEchoMode(QLineEdit::Password);
      e->setMaxLength(128);   // PasswordMaxLength
    }
    addLabeled(label, e);
    connect(e, &QLineEdit::textChanged, this, [this] { change(); });
    return e;
  }
  QComboBox * addCombo(const QString & label)
  {
    auto * c = new QComboBox;
    c->setEditable(true);
    addLabeled(label, c);
    return c;
  }
  QCheckBox * addCheck(const QString & text)
  {
    auto * c = new QCheckBox(text);
    FLayout->addSpacing(4);
    FLayout->addWidget(c);
    return c;
  }
  int run()
  {
    FLayout->addSpacing(8);
    FLayout->addWidget(FButtons);
    change();
    adjustSize();
    return exec();
  }
  void change() { FButtons->button(QDialogButtonBox::Ok)->setEnabled(!CanSubmit || CanSubmit()); }

  std::function<bool()> CanSubmit, Validate;

private:
  void addLabeled(const QString & label, QWidget * w)
  {
    auto * l = new QLabel(label);
    l->setBuddy(w);
    FLayout->addWidget(l);
    FLayout->addWidget(w);
    FLayout->addSpacing(4);
  }
  QVBoxLayout * FLayout;
  QDialogButtonBox * FButtons;
};

