// SPDX-License-Identifier: GPL-3.0-or-later
#include "uidef.h"
#include "translator.h"

#include <QAction>
#include <QActionGroup>
#include <QComboBox>
#include <QFile>
#include <QJsonDocument>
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

// ImageIndex z GlyphsModule.ExplorerImages -> ikona z motywu (AdwaitaLegacy/hicolor).
QIcon UiDef::imageIcon(int i)
{
  static const QHash<int, const char *> map = {
    {2, "edit-delete"}, {3, "insert-text"}, {4, "document-properties"}, {5, "folder-new"},
    {6, "go-previous"}, {7, "go-next"}, {11, "format-justify-fill"}, {12, "go-up"},
    {13, "go-top"}, {14, "go-top"}, {15, "go-home"}, {16, "view-refresh"},
    {17, "dialog-information"}, {18, "folder-open"}, {19, "list-add"}, {20, "list-remove"},
    {21, "edit-select-all"}, {22, "edit-select-all"}, {23, "edit-clear"}, {25, "network-server"},
    {26, "window-close"}, {27, "folder-remote"}, {28, "preferences-system"}, {29, "folder"},
    {30, "drive-harddisk"}, {31, "view-sort-ascending"}, {32, "view-sort-ascending"},
    {33, "view-sort-ascending"}, {34, "view-sort-ascending"}, {35, "view-sort-ascending"},
    {36, "view-sort-ascending"}, {37, "view-sort-ascending"}, {38, "view-sort-ascending"},
    {39, "view-sort-ascending"}, {42, "applications-internet"}, {43, "document-save"},
    {52, "edit-find-replace"}, {53, "appointment-soon"}, {54, "bookmark-new"},
    {55, "utilities-terminal"}, {56, "system-file-manager"}, {57, "accessories-text-editor"},
    {58, "document-open"}, {59, "network-transmit-receive"}, {60, "insert-link"},
    {61, "system-log-out"}, {62, "window-new"}, {63, "system-software-update"},
    {64, "utilities-terminal"}, {65, "help-about"}, {66, "media-playlist-repeat"},
    {67, "dialog-question"}, {68, "dialog-error"}, {69, "dialog-password"},
    {70, "media-playback-start"}, {71, "process-stop"}, {72, "go-up"}, {73, "go-down"},
    {74, "network-transmit"}, {75, "edit-paste"}, {76, "view-restore"}, {77, "document-new"},
    {78, "edit-copy"}, {79, "help-contents"}, {82, "insert-link"}, {83, "media-playback-pause"},
    {84, "media-playback-pause"}, {85, "media-playback-start"}, {86, "edit-undo"},
    {87, "network-offline"}, {88, "document-send"}, {89, "emblem-downloads"},
    {91, "window-new"}, {92, "edit-find"}, {93, "system-shutdown"}, {94, "appointment-soon"},
    {95, "system-search"}, {96, "media-playback-start"}, {97, "edit-cut"}, {98, "edit-cut"},
    {99, "edit-clear-all"}, {100, "edit-cut"}, {101, "preferences-desktop"},
    {102, "document-save-as"}, {105, "system-shutdown"}, {106, "process-stop"},
    {107, "emblem-downloads"}, {108, "document-send"}, {110, "dialog-information"},
    {111, "edit-copy"}, {115, "tab-new"}, {116, "network-offline"},
  };
  const char * name = map.value(i);
  return name ? QIcon::fromTheme(QString::fromLatin1(name)) : QIcon();
}

bool UiDef::load(const QString & path)
{
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return false;
  const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
  FMenubar = root.value("menubar").toArray();
  FDocks = root.value("docks").toObject();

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

void UiDef::updateSubmenuShortcuts() const
{
  for (const auto & [sub, a] : FActionSubmenus)
  {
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
      b->setIconSize(QSize(16, 16));
      tb->addWidget(b);
      continue;
    }

    QAction * a = itemAction(item);
    tb->addAction(a);
    if (showText || a->icon().isNull())
      if (auto * b = qobject_cast<QToolButton *>(tb->widgetForAction(a)))
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  }
  return tb;
}
