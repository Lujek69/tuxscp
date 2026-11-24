// SPDX-License-Identifier: GPL-3.0-or-later
#include "dfmform.h"
#include "anchors.h"
#include "translator.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFile>
#include <QFileDialog>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <QTreeWidget>

namespace {

int anchorsOf(const QJsonObject & p)
{
  if (!p.contains("Anchors"))
    return akDefault;
  int a = 0;
  for (const auto & v : p["Anchors"].toObject()["set"].toArray())
  {
    const QString s = v.toString();
    if (s == "akLeft") a |= akLeft;
    else if (s == "akTop") a |= akTop;
    else if (s == "akRight") a |= akRight;
    else if (s == "akBottom") a |= akBottom;
  }
  return a;
}

int alignOf(const QJsonObject & p, const QString & cls = QString())
{
  // Wartości domyślne nie są zapisywane w .dfm: TStatusBar ma domyślnie Align = alBottom
  if (!p.contains("Align") && (cls == "TStatusBar" || cls == "TTBXStatusBar"))
    return alBottom;
  const QString a = p["Align"].toObject()["ident"].toString();
  if (a == "alTop") return alTop;
  if (a == "alBottom") return alBottom;
  if (a == "alLeft") return alLeft;
  if (a == "alRight") return alRight;
  if (a == "alClient") return alClient;
  return alNone;
}

QString ident(const QJsonObject & p, const char * key)
{
  return p[key].toObject()["ident"].toString();
}

QStringList strings(const QJsonObject & p, const char * key)
{
  QStringList out;
  for (const auto & v : p[key].toObject()["list"].toArray())
    out << trText(v.toString());
  return out;
}

// Część podpowiedzi przed "|" (krótka) – jak TControl.Hint w VCL
QString hintOf(const QJsonObject & p)
{
  return trText(p["Hint"].toString().section('|', 0, 0));
}

} // namespace

QString DfmForm::caption(const QString & c)
{
  static const QRegularExpression placeholder("([a-z.)]) ?X$");   // znacznik WinSCP: "…X" albo "… X"
  QString s = c;
  s.replace(placeholder, "\\1");
  return trText(s);
}

bool DfmForm::build(QWidget * root, const QString & jsonPath)
{
  QFile f(jsonPath);
  if (!f.open(QIODevice::ReadOnly))
    return false;
  const QJsonObject form = QJsonDocument::fromJson(f.readAll()).object();
  const QJsonObject p = form["props"].toObject();
  const QSize client(p["ClientWidth"].toInt(p["Width"].toInt()), p["ClientHeight"].toInt(p["Height"].toInt()));
  root->setObjectName(form["name"].toString());
  root->setWindowTitle(caption(p["Caption"].toString()));
  root->resize(client);
  if (p.contains("Constraints.MinWidth") || p.contains("Constraints.MinHeight"))
    root->setMinimumSize(p["Constraints.MinWidth"].toInt() * client.width() / qMax(1, p["Width"].toInt(client.width())),
                         p["Constraints.MinHeight"].toInt() * client.height() / qMax(1, p["Height"].toInt(client.height())));
  root->setProperty("dfmActions", form["actions"].toObject());
  auto * host = new AnchorHost(root, client);
  for (const auto & c : form["children"].toArray())
    create(c.toObject(), root, host);

  // FocusControl -> buddy etykiety (po utworzeniu wszystkich kontrolek)
  std::function<void(const QJsonObject &)> buddies = [&](const QJsonObject & o) {
    const QJsonObject op = o["props"].toObject();
    if (op.contains("FocusControl"))
      if (auto * l = root->findChild<QLabel *>(o["name"].toString()))
        if (auto * w = root->findChild<QWidget *>(ident(op, "FocusControl")))
          l->setBuddy(w);
    for (const auto & c : o["children"].toArray())
      buddies(c.toObject());
  };
  buddies(form);
  return true;
}

QJsonArray DfmForm::treeNodes(QWidget * root, const QString & treeName)
{
  if (auto * t = root->findChild<QTreeWidget *>(treeName))
    return t->property("dfmNodes").toJsonArray();
  return {};
}

void DfmForm::create(const QJsonObject & obj, QWidget * parent, AnchorHost * host)
{
  const QString cls = obj["class"].toString();
  const QString name = obj["name"].toString();
  const QJsonObject p = obj["props"].toObject();
  const QString cap = caption(p["Caption"].toString());
  QWidget * w = nullptr;
  bool container = false;
  QString p_hint;   // podpowiedź przejęta z akcji (TButton.Action)

  if (cls == "TTabSheet")
  {
    // Strona TPageControl – dodawana do QTabWidget rodzica (parent to wewnętrzny stos)
    auto * tabs = qobject_cast<QTabWidget *>(parent);
    auto * page = new QWidget;
    page->setObjectName(name);
    page->setProperty("dfmTag", p["Tag"].toInt());
    if (tabs)
      tabs->addTab(page, cap);
    // Obszar klienta strony: TPageControl minus ramka i zakładki (VCL: ok. 8 × 31 px);
    // TabVisible = False (np. Preferences z drzewem nawigacji) – bez paska zakładek
    const bool tabVisible = p["TabVisible"].toBool(true);
    if (tabs && !tabVisible)
    {
      tabs->tabBar()->hide();
      tabs->setDocumentMode(true);
    }
    // Rozmiar projektowy z .dfm (nie bieżący – rodzeństwo z Align może jeszcze nie istnieć)
    const QSize pcSize = tabs ? tabs->property("dfmSize").toSize() : QSize(400, 300);
    const QSize size = pcSize - (tabVisible ? QSize(8, 31) : QSize(0, 0));
    auto * pageHost = new AnchorHost(page, QSize(p["Width"].toInt(size.width()), p["Height"].toInt(size.height())));
    for (const auto & c : obj["children"].toArray())
      create(c.toObject(), page, pageHost);
    return;
  }

  if (cls == "TPanel" || cls == "TScrollBox")
  {
    auto * f = new QFrame;
    // TPanel ma domyślnie BevelOuter = bvRaised; WinSCP prawie zawsze ustawia bvNone
    if (cls == "TPanel" && ident(p, "BevelOuter") != "bvNone")
      f->setFrameShape(QFrame::StyledPanel);
    w = f;
    container = true;
  }
  else if (cls == "TGroupBox")
  {
    w = new QGroupBox(cap);
    container = true;
  }
  else if (cls == "TLabel" || cls == "TStaticText" || cls == "TPathLabel")
  {
    // TStaticText (podpowiedzi "wzory", "informacje maski") nie ma powiązanej kontrolki – bez znaku skrótu
    QString text = cap;
    if (cls == "TStaticText")
      text.replace("&&", QChar(0xE000)).remove('&').replace(QChar(0xE000), "&");
    auto * l = new QLabel(text);
    l->setWordWrap(p["WordWrap"].toBool());
    l->setAlignment(Qt::AlignLeft | (l->wordWrap() ? Qt::AlignTop : Qt::AlignVCenter));
    if (p["ShowAccelChar"].toBool(true) == false)
      l->setTextFormat(Qt::PlainText);
    w = l;
  }
  else if (cls == "TEdit")
  {
    auto * e = new QLineEdit(p["Text"].toString());
    e->setReadOnly(p["ReadOnly"].toBool());
    if (p.contains("PasswordChar"))
      e->setEchoMode(QLineEdit::Password);
    if (p.contains("MaxLength"))
      e->setMaxLength(p["MaxLength"].toInt());
    w = e;
  }
  else if (cls == "TMemo")
  {
    auto * m = new QPlainTextEdit(strings(p, "Lines.Strings").join('\n'));
    m->setReadOnly(p["ReadOnly"].toBool());
    w = m;
  }
  else if (cls == "TListBox")
  {
    auto * l = new QListWidget;
    l->addItems(strings(p, "Items.Strings"));
    w = l;
  }
  else if (cls == "TCheckBox" || cls == "TGrayedCheckBox")
  {
    auto * c = new QCheckBox(cap);
    c->setChecked(p["Checked"].toBool() || ident(p, "State") == "cbChecked");
    w = c;
  }
  else if (cls == "TRadioButton")
  {
    auto * r = new QRadioButton(cap);
    r->setChecked(p["Checked"].toBool());
    w = r;
  }
  else if (cls == "TComboBox" || cls == "THistoryComboBox")
  {
    auto * c = new QComboBox;
    const QString style = ident(p, "Style");
    c->setEditable(style != "csDropDownList" && style != "csOwnerDrawFixed");
    c->addItems(strings(p, "Items.Strings"));
    if (c->isEditable())
      c->setEditText(p["Text"].toString());
    w = c;
  }
  else if (cls == "TButton" || cls == "TBitBtn")
  {
    // Przycisk z Action: podpis i podpowiedź z akcji formularza
    QString text = cap;
    if (p.contains("Action"))
    {
      const QJsonObject act = parent->window()->property("dfmActions").toJsonObject()[ident(p, "Action")].toObject();
      if (text.isEmpty())
        text = caption(act["caption"].toString());
      if (!p.contains("Hint") && !act["hint"].toString().isEmpty())
        p_hint = trText(act["hint"].toString().section('|', 0, 0));
    }
    auto * b = new QPushButton(text);
    if (p["Default"].toBool())
      b->setDefault(true);
    // ModalResult: mrOk = 1, mrCancel = 2
    if (auto * dlg = qobject_cast<QDialog *>(parent->window()))
    {
      const int mr = p["ModalResult"].toInt();
      if (mr == 1) QObject::connect(b, &QPushButton::clicked, dlg, &QDialog::accept);
      else if (mr == 2) QObject::connect(b, &QPushButton::clicked, dlg, &QDialog::reject);
    }
    w = b;
  }
  else if (cls == "TSpeedButton")
  {
    auto * b = new QToolButton;
    b->setText(cap);
    b->setAutoRaise(true);
    w = b;
  }
  else if (cls == "TUpDownEdit")
  {
    auto * s = new QSpinBox;
    s->setRange(p.contains("MinValue") ? p["MinValue"].toInt() : 0,
                p.contains("MaxValue") ? p["MaxValue"].toInt() : 999999999);
    s->setSingleStep(p["Increment"].toInt(1));
    s->setValue(p["Value"].toInt());
    s->setAlignment(ident(p, "Alignment") == "taRightJustify" ? Qt::AlignRight : Qt::AlignLeft);
    w = s;
  }
  else if (cls == "TListView" || cls == "TIEListView")
  {
    auto * t = new QTreeWidget;
    t->setRootIsDecorated(false);
    t->setUniformRowHeights(true);
    QStringList headers;
    QList<int> widths;
    for (const auto & c : p["Columns"].toObject()["collection"].toArray())
    {
      headers << caption(c.toObject()["Caption"].toString());
      widths << c.toObject()["Width"].toInt(80);
    }
    t->setColumnCount(qMax(1, int(headers.size())));
    if (!headers.isEmpty())
      t->setHeaderLabels(headers);
    for (int i = 0; i < widths.size(); ++i)
      t->header()->resizeSection(i, widths[i]);
    t->setHeaderHidden(p["ShowColumnHeaders"].toBool(true) == false || headers.isEmpty());
    w = t;
  }
  else if (cls == "TTreeView")
  {
    auto * t = new QTreeWidget;
    t->setHeaderHidden(true);
    t->setProperty("dfmNodes", p["nodes"].toArray());
    w = t;
  }
  else if (cls == "TPageControl")
  {
    auto * tabs = new QTabWidget;
    w = tabs;
    w->setObjectName(name);
    tabs->setProperty("dfmSize", QSize(p["Width"].toInt(), p["Height"].toInt()));
    const int al = alignOf(p);
    if (al != alNone)
      host->placeAligned(w, al, p["Left"].toInt(), p["Top"].toInt(), p["Width"].toInt(), p["Height"].toInt());
    else
      host->place(w, p["Left"].toInt(), p["Top"].toInt(), p["Width"].toInt(), p["Height"].toInt(), anchorsOf(p));
    for (const auto & c : obj["children"].toArray())
      create(c.toObject(), tabs, nullptr);
    return;
  }
  else if (cls == "TImage")
  {
    w = new QLabel;
  }
  else if (cls == "TBevel")
  {
    auto * f = new QFrame;
    const QString shape = ident(p, "Shape");
    f->setFrameShape(shape == "bsLeftLine" || shape == "bsRightLine" ? QFrame::VLine : QFrame::HLine);
    f->setFrameShadow(QFrame::Sunken);
    w = f;
  }
  else if (cls == "TFilenameEdit" || cls == "TDirectoryEdit" || cls == "TComboEdit")
  {
    w = new BrowseEdit(cls == "TDirectoryEdit");
  }
  else if (cls == "TSplitter")
  {
    return;
  }
  else
  {
    // Nieobsłużona klasa – zachowaj miejsce w układzie (widoczne w debugowaniu)
    w = new QWidget;
    w->setProperty("dfmClass", cls);
  }

  w->setObjectName(name);
  if (p.contains("Hint"))
    w->setToolTip(hintOf(p));
  else if (!p_hint.isEmpty())
    w->setToolTip(p_hint);
  if (p["Enabled"].toBool(true) == false)
    w->setEnabled(false);

  const int al = alignOf(p, cls);
  const int left = p["Left"].toInt(), top = p["Top"].toInt();
  int width = p["Width"].toInt(w->sizeHint().width());
  const int height = p["Height"].toInt(w->sizeHint().height());
  // TLabel.AutoSize = True (domyślnie): etykieta ma szerokość swojego tekstu
  if (auto * l = qobject_cast<QLabel *>(w); l && cls == "TLabel" && !l->wordWrap() && p["AutoSize"].toBool(true))
    width = qMax(width, l->sizeHint().width());
  if (host)
  {
    if (al != alNone)
      host->placeAligned(w, al, left, top, width, height);
    else
      host->place(w, left, top, width, height, anchorsOf(p));
  }
  else
  {
    w->setParent(parent);
    w->setGeometry(left, top, width, height);
  }
  if (p["Visible"].toBool(true) == false)
    w->hide();

  if (container)
  {
    auto * childHost = new AnchorHost(w, QSize(width, height));
    for (const auto & c : obj["children"].toArray())
      create(c.toObject(), w, childHost);
  }
}

// ---------------------------------------------------------------------------
BrowseEdit::BrowseEdit(bool directory, QWidget * parent) : QWidget(parent), FDirectory(directory)
{
  auto * h = new QHBoxLayout(this);
  h->setContentsMargins(0, 0, 0, 0);
  h->setSpacing(0);
  FEdit = new QLineEdit(this);
  auto * b = new QToolButton(this);
  b->setText("...");
  b->setFixedWidth(24);
  h->addWidget(FEdit, 1);
  h->addWidget(b);
  connect(b, &QToolButton::clicked, this, [this] {
    const QString r = FDirectory ? QFileDialog::getExistingDirectory(this, QString(), FEdit->text())
                                 : QFileDialog::getOpenFileName(this, QString(), FEdit->text());
    if (!r.isEmpty())
      FEdit->setText(r);
  });
}
