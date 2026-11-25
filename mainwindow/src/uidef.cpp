// SPDX-License-Identifier: GPL-3.0-or-later
#include "uidef.h"
#include "translator.h"

#include <QAction>
#include <QActionGroup>
#include <QComboBox>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QRegularExpression>
#include <QToolBar>
#include <QToolButton>

UiDef::UiDef(QObject * parent) : QObject(parent) {}

// WinSCP oznacza napisy ustawiane w kodzie końcowym "X" (np. "&LocalX").
QString UiDef::cleanCaption(QString c)
{
  static const QRegularExpression placeholder("([a-z.)])X$");
  c.replace(placeholder, "\\1");
  return trText(c);
}

// ImageIndex z GlyphsModule.ExplorerImages -> ikona z motywu LinuxSCP
// (mapa z art/icons/icons.json, zapisana przez art/icons/slice.py w :/icons/LinuxSCP/imageindex.json)
QIcon UiDef::imageIcon(int i)
{
  static const QHash<int, QString> map = [] {
    QHash<int, QString> m;
    QFile f(QStringLiteral(":/icons/LinuxSCP/imageindex.json"));
    if (f.open(QIODevice::ReadOnly))
    {
      const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
      for (auto it = o.begin(); it != o.end(); ++it)
        m.insert(it.key().toInt(), it.value().toString());
    }
    return m;
  }();
  const QString name = map.value(i);
  return name.isEmpty() ? QIcon() : QIcon::fromTheme(name);
}

bool UiDef::load(const QString & path, bool explorer)
{
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return false;
  const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
  FRoot = root;
  selectLayout(explorer);

  QHash<int, QActionGroup *> groups;
  const QJsonObject acts = root.value("actions").toObject();
  for (auto it = acts.begin(); it != acts.end(); ++it)
  {
    const QJsonObject d = it.value().toObject();
    auto * a = new QAction(cleanCaption(d.value("caption").toString()), this);
    a->setObjectName(it.key());
    a->setToolTip(trText(d.value("hint").toString()));
    a->setStatusTip(trText(d.value("statusTip").toString()));
    if (d.contains("image"))
      a->setIcon(imageIcon(d.value("image").toInt()));
    QList<QKeySequence> keys;
    if (d.contains("shortcut"))
      keys << QKeySequence(d.value("shortcut").toString());
    for (const auto & s : d.value("secondaryShortcuts").toArray())
      keys << QKeySequence(s.toString());
    a->setShortcuts(keys);
    if (d.value("autoCheck").toBool() || d.contains("checked") || d.contains("group"))
      a->setCheckable(true);
    a->setChecked(d.value("checked").toBool());
    if (d.contains("group"))
    {
      const int g = d.value("group").toInt();
      if (!groups.contains(g))
        groups[g] = new QActionGroup(this);
      groups[g]->addAction(a);
    }
    if (d.contains("visible"))
      a->setVisible(d.value("visible").toBool());
    FActions.insert(it.key(), a);
  }
  return true;
}

QString UiDef::itemText(const QJsonObject & item) const
{
  if (item.contains("caption"))
    return cleanCaption(item.value("caption").toString());
  if (auto * a = action(item.value("action").toString()))
    return a->text();
  return {};
}

// Element bez akcji, ale z własnym napisem (np. "&File Names") – akcja lokalna
QAction * UiDef::itemAction(const QJsonObject & item) const
{
  QAction * a = action(item.value("action").toString());
  if (a && !item.contains("caption"))
    return a;
  auto * local = new QAction(itemText(item), const_cast<UiDef *>(this));
  if (a)
  {
    local->setIcon(a->icon());
    local->setToolTip(a->toolTip());
    connect(local, &QAction::triggered, a, &QAction::trigger);
  }
  if (item.contains("image"))
    local->setIcon(imageIcon(item.value("image").toInt()));
  if (item.contains("hint"))
    local->setToolTip(trText(item.value("hint").toString()));
  return local;
}

void UiDef::selectLayout(bool explorer)
{
  const QJsonObject layout = explorer ? FRoot.value("explorer").toObject() : FRoot;
  FMenubar = layout.value("menubar").toArray();
  FDocks = layout.value("docks").toObject();
  FRuntimeMenus.clear();
  FActionSubmenus.clear();
}

void UiDef::updateSubmenuShortcuts() const
{
  for (const auto & [sub, a] : FActionSubmenus)
  {
    if (!sub)
      continue;
    const QString base = sub->title().section('\t', 0, 0);
    sub->setTitle(a->shortcut().isEmpty() ? base : base + '\t' + a->shortcut().toString(QKeySequence::NativeText));
  }
}

void UiDef::fillMenu(QMenu * menu, const QJsonArray & items) const
{
  bool lastSeparator = true;
  for (const auto & v : items)
  {
    const QJsonObject item = v.toObject();
    const QString type = item.value("type").toString();
    if (item.value("visible").toBool(true) == false)
      continue;
    if (type == "separator")
    {
      if (!lastSeparator)
        menu->addSeparator();
      lastSeparator = true;
      continue;
    }
    if (type == "color" && menu)
    {
      // TTBXColorItem w menu (Karty > Kolor): podmenu z paletą wypełniane w czasie działania
      QAction * a = action(item.value("action").toString());
      QMenu * sub = menu->addMenu(a ? a->icon() : QIcon(), a ? a->text() : itemText(item));
      if (a)
        FRuntimeMenus.insert(a->objectName(), sub);
      lastSeparator = false;
      continue;
    }
    if (type == "label" || type == "combo" || type == "color")
      continue;
    lastSeparator = false;
    if (type == "submenu")
    {
      QAction * a = action(item.value("action").toString());
      QMenu * sub = menu->addMenu(itemText(item));
      if (a)
      {
        sub->setIcon(a->icon());
        FActionSubmenus.append({sub, a});
      }
      const QJsonArray children = item.value("items").toArray();
      if (children.isEmpty() || (children.size() == 1 && !children[0].toObject().contains("action")
                                 && !children[0].toObject().contains("caption")))
      {
        // Podmenu wypełniane w czasie działania (strony, polecenia własne…)
        FRuntimeMenus.insert(item.value("name").toString(), sub);
        if (a)
          FRuntimeMenus.insert(a->objectName(), sub);
        if (a)
          sub->addAction(a);
        else
          sub->addAction(tr("(empty)"))->setEnabled(false);
      }
      else
        fillMenu(sub, children);
      continue;
    }
    menu->addAction(itemAction(item));
  }
}

QToolBar * UiDef::makeToolBar(const QJsonObject & def, QWidget * parent, const ComboFactory & combo) const
{
  auto * tb = new QToolBar(cleanCaption(def.value("caption").toString()), parent);
  tb->setObjectName(def.value("name").toString());
  tb->setIconSize(QSize(16, 16));
  tb->setToolButtonStyle(Qt::ToolButtonIconOnly);
  tb->setVisible(def.value("visible").toBool(true));

  for (const auto & v : def.value("items").toArray())
  {
    const QJsonObject item = v.toObject();
    const QString type = item.value("type").toString();
    if (item.value("visible").toBool(true) == false)
      continue;
    if (type == "separator")
    {
      tb->addSeparator();
      continue;
    }
    if (type == "label")
    {
      auto * l = new QLabel(itemText(item).remove('&'), tb);
      l->setContentsMargins(4, 0, 4, 0);
      tb->addWidget(l);
      continue;
    }
    if (type == "combo")
    {
      if (QWidget * w = combo ? combo(item, tb) : nullptr)
        tb->addWidget(w);
      continue;
    }
    if (type == "color")
      continue;

    const bool showText = item.value("showText").toBool();
    if (type == "submenu")
    {
      auto * menu = new QMenu(tb);
      fillMenu(menu, item.value("items").toArray());
      auto * b = new QToolButton(tb);
      b->setMenu(menu);
      QAction * a = action(item.value("action").toString());
      if (a && item.value("split").toBool())
      {
        b->setDefaultAction(a);
        b->setPopupMode(QToolButton::MenuButtonPopup);
      }
      else
      {
        b->setText(itemText(item));
        b->setIcon(a ? a->icon() : imageIcon(item.value("image").toInt(-1)));
        b->setToolTip(a ? a->toolTip() : item.value("hint").toString(itemText(item).remove('&')));
        b->setPopupMode(QToolButton::InstantPopup);
        if (a && menu->isEmpty())
          menu->addAction(a);
      }
      b->setToolButtonStyle(showText || b->icon().isNull() ? Qt::ToolButtonTextBesideIcon
                                                           : Qt::ToolButtonIconOnly);
      b->setProperty("selectiveText", showText && !b->icon().isNull());   // SelectiveToolbarText
      b->setIconSize(QSize(16, 16));
      tb->addWidget(b);
      continue;
    }

    QAction * a = itemAction(item);
    tb->addAction(a);
    if (showText || a->icon().isNull())
      if (auto * b = qobject_cast<QToolButton *>(tb->widgetForAction(a)))
      {
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setProperty("selectiveText", showText && !a->icon().isNull());
      }
  }
  return tb;
}
