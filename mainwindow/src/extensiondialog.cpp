// SPDX-License-Identifier: GPL-3.0-or-later
#include "extensiondialog.h"

#include "config.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QFileDialog>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

#include <functional>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("ExtensionDialog", s); }

// Filtr w zapisie Delphi "Opis|wzorce|…" → filtr Qt
QString qtFilter(const QString & delphi)
{
  const QStringList parts = delphi.split('|');
  QStringList filters;
  for (int i = 0; i + 1 < parts.size(); i += 2)
    filters << QString(parts[i]).replace(';', ' ').replace("(*.*)", "(*)");
  return filters.join(";;");
}

// "wartość=podpis" z listy parametrów opcji
void splitParam(const QString & item, QString & value, QString & caption)
{
  const int p = int(item.indexOf('='));
  value = p > 0 ? item.left(p) : item;
  caption = p > 0 ? item.mid(p + 1) : item;
}

} // namespace

bool ExtensionDialog::execute(QWidget * parent, const Extension & e, int flag, const QString & site)
{
  QDialog d(parent);
  d.setWindowTitle(QString(e.Command.Name).remove('&').remove("..."));   // StripEllipsis(StripHotkey)
  d.setMinimumWidth(444);
  auto * root = new QVBoxLayout(&d);
  QVBoxLayout * current = root;
  QHash<QString, QString> & values = config().CustomCommandOptions;
  QList<std::function<void()>> savers;

  for (const ExtensionOption & o : e.Options)
  {
    if (!(o.Flags & flag))
      continue;
    const QString key = e.optionKey(o, site);
    const QString value = values.contains(key) ? values.value(key) : o.Default;
    auto addLabelled = [&](QWidget * w, QWidget * extra = nullptr) {
      auto * l = new QLabel(o.Caption, &d);
      l->setBuddy(w);
      current->addWidget(l);
      if (extra)
      {
        auto * h = new QHBoxLayout;
        h->addWidget(w, 1);
        h->addWidget(extra);
        current->addLayout(h);
      }
      else
        current->addWidget(w);
    };
    switch (o.OptionKind)
    {
      case ExtensionOption::Label:
      {
        auto * l = new QLabel(o.Caption, &d);
        l->setWordWrap(true);
        current->addWidget(l);
        break;
      }
      case ExtensionOption::Link:
      {
        // Odnośnik: podpis będący adresem albo podpis z adresem w wartości domyślnej
        const QString url = o.Caption.startsWith("http") ? o.Caption : o.Default;
        auto * l = new QLabel(url.startsWith("http") ? QString("<a href=\"%1\">%2</a>").arg(url.toHtmlEscaped(), o.Caption.toHtmlEscaped())
                                                     : o.Caption.toHtmlEscaped(), &d);
        l->setOpenExternalLinks(true);
        current->addWidget(l);
        break;
      }
      case ExtensionOption::Group:
      {
        auto * g = new QGroupBox(o.Caption, &d);
        root->addWidget(g);
        current = new QVBoxLayout(g);
        break;
      }
      case ExtensionOption::Separator:
      {
        auto * line = new QFrame(&d);
        line->setFrameShape(QFrame::HLine);
        line->setFrameShadow(QFrame::Sunken);
        current->addWidget(line);
        break;
      }
      case ExtensionOption::TextBox:
      {
        auto * c = new QComboBox(&d);   // THistoryComboBox
        c->setEditable(true);
        c->setEditText(value);
        addLabelled(c);
        savers << [c, key, &values] { values.insert(key, c->currentText()); };
        break;
      }
      case ExtensionOption::File:
      {
        auto * c = new QComboBox(&d);
        c->setEditable(true);
        c->setEditText(value);
        auto * browse = new QPushButton(tr("Browse..."), &d);   // EXTENSION_OPTIONS_BROWSE
        QObject::connect(browse, &QPushButton::clicked, &d, [&d, c, o] {
          QString caption = QString(o.Caption).remove('&');
          if (caption.endsWith(':'))
            caption.chop(1);
          const QString title = !o.FileCaption.isEmpty() ? o.FileCaption : tr("Select '%1'").arg(caption);
          const QString start = c->currentText().isEmpty() ? o.FileInitial : c->currentText();
          const QString file = QFileDialog::getOpenFileName(&d, title, start, qtFilter(o.FileFilter));
          if (!file.isEmpty())
            c->setEditText(file);
        });
        addLabelled(c, browse);
        savers << [c, key, &values] { values.insert(key, c->currentText()); };
        break;
      }
      case ExtensionOption::DropDownList:
      case ExtensionOption::ComboBox:
      {
        auto * c = new QComboBox(&d);
        c->setEditable(o.OptionKind == ExtensionOption::ComboBox);
        for (const QString & item : o.Params)
        {
          QString v, cap;
          splitParam(item, v, cap);
          c->addItem(cap, v);
          if (v == value)
            c->setCurrentIndex(c->count() - 1);
        }
        if (c->isEditable() && c->findData(value) < 0)
          c->setEditText(value);
        addLabelled(c);
        savers << [c, key, &values] {
          // Lista edytowalna: wartość wybranej pozycji albo wpisany tekst
          const int i = c->findText(c->currentText());
          values.insert(key, i >= 0 ? c->itemData(i).toString() : c->currentText());
        };
        break;
      }
      case ExtensionOption::CheckBox:
      {
        auto * c = new QCheckBox(o.Caption, &d);
        c->setChecked(!o.Params.isEmpty() && value == o.Params.value(0));
        current->addWidget(c);
        savers << [c, key, o, &values] { values.insert(key, c->isChecked() ? o.Params.value(0) : o.Params.value(1)); };
        break;
      }
      case ExtensionOption::Unknown:
        break;
    }
  }
  root->addStretch(1);
  // Przyciski jak w TCustomDialog: OK, Anuluj, Pomoc (strona rozszerzenia z @homepage) po prawej
  auto * bar = new QHBoxLayout;
  bar->addStretch(1);
  auto * okButton = new QPushButton(tr("OK"), &d);
  auto * cancelButton = new QPushButton(tr("Cancel"), &d);
  auto * helpButton = new QPushButton(tr("&Help"), &d);
  okButton->setDefault(true);
  helpButton->setEnabled(!e.HomePage.isEmpty());
  for (QPushButton * b : {okButton, cancelButton, helpButton})
  {
    b->setMinimumWidth(80);
    bar->addWidget(b);
  }
  QObject::connect(okButton, &QPushButton::clicked, &d, &QDialog::accept);
  QObject::connect(cancelButton, &QPushButton::clicked, &d, &QDialog::reject);
  QObject::connect(helpButton, &QPushButton::clicked, &d, [e] { QDesktopServices::openUrl(QUrl(e.HomePage)); });
  root->addLayout(bar);
  if (d.exec() != QDialog::Accepted)
    return false;
  for (const auto & save : std::as_const(savers))
    save();
  config().save();
  return true;
}
