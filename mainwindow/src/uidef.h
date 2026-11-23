// SPDX-License-Identifier: GPL-3.0-or-later
// Ładuje res/mainwindow.json (wygenerowany z .dfm przez tools/gen_mainwindow.py)
// i buduje z niego QAction, QMenu i QToolBar.
#pragma once

#include <QHash>
#include <QIcon>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <functional>

class QAction;
class QMenu;
class QToolBar;
class QWidget;

class UiDef : public QObject
{
public:
  explicit UiDef(QObject * parent = nullptr);

  bool load(const QString & path);

  QAction * action(const QString & name) const { return FActions.value(name); }
  const QHash<QString, QAction *> & actions() const { return FActions; }

  QJsonArray menubar() const { return FMenubar; }
  QJsonArray dock(const QString & name) const { return FDocks.value(name).toArray(); }

  void fillMenu(QMenu * menu, const QJsonArray & items) const;

  // Fabryka widgetów dla elementów typu "combo" (ścieżka, ustawienia transferu…)
  using ComboFactory = std::function<QWidget *(const QJsonObject & item, QWidget * parent)>;
  QToolBar * makeToolBar(const QJsonObject & def, QWidget * parent, const ComboFactory & combo) const;

  static QString cleanCaption(QString caption);
  static QIcon imageIcon(int imageIndex);

private:
  QAction * itemAction(const QJsonObject & item) const;
  QString itemText(const QJsonObject & item) const;

  QHash<QString, QAction *> FActions;
  QJsonArray FMenubar;
  QJsonObject FDocks;
};
