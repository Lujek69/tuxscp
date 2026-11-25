// SPDX-License-Identifier: GPL-3.0-or-later
// Ładuje res/mainwindow.json (wygenerowany z .dfm przez tools/gen_mainwindow.py)
// i buduje z niego QAction, QMenu i QToolBar.
#pragma once

#include <QHash>
#include <QIcon>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <functional>

class QAction;
class QMenu;
class QToolBar;
class QWidget;

class UiDef : public QObject
{
public:
  explicit UiDef(QObject * parent = nullptr);

  // explorer – menu i paski interfejsu Explorer (sekcja "explorer"), akcje wspólne
  bool load(const QString & path, bool explorer = false);
  // Wybór menu i pasków (Commander/Explorer) w trakcie działania; podmenu wypełniane w kodzie są
  // wtedy zapominane – po zbudowaniu nowego menu trzeba je podłączyć ponownie
  void selectLayout(bool explorer);

  QAction * action(const QString & name) const { return FActions.value(name); }
  const QHash<QString, QAction *> & actions() const { return FActions; }

  QJsonArray menubar() const { return FMenubar; }
  QJsonArray dock(const QString & name) const { return FDocks.value(name).toArray(); }
  // Paski paneli Commandera (Local/RemoteTopDock) – niezależnie od wybranego układu
  QJsonArray commanderDock(const QString & name) const { return FRoot.value("docks").toObject().value(name).toArray(); }

  void fillMenu(QMenu * menu, const QJsonArray & items) const;

  // Fabryka widgetów dla elementów typu "combo" (ścieżka, ustawienia transferu…)
  using ComboFactory = std::function<QWidget *(const QJsonObject & item, QWidget * parent)>;
  QToolBar * makeToolBar(const QJsonObject & def, QWidget * parent, const ComboFactory & combo) const;

  // Podmenu wypełniane w kodzie (puste w .dfm), po nazwie elementu lub akcji – np. "TBXItem26"
  QMenu * runtimeMenu(const QString & name) const { return FRuntimeMenus.value(name); }
  // Pozycja, która jest jednocześnie akcją i podmenu (np. "Pobierz… F5 ▸"): Qt nie pokazuje skrótu
  // przy podmenu, więc dopisujemy go po tabulatorze – wywołać po ustawieniu skrótów
  void updateSubmenuShortcuts() const;

  static QString cleanCaption(QString caption);
  static QIcon imageIcon(int imageIndex);

private:
  QAction * itemAction(const QJsonObject & item) const;
  QString itemText(const QJsonObject & item) const;

  QHash<QString, QAction *> FActions;
  QJsonObject FRoot;
  QJsonArray FMenubar;
  QJsonObject FDocks;
  mutable QHash<QString, QPointer<QMenu>> FRuntimeMenus;
  mutable QList<QPair<QPointer<QMenu>, QAction *>> FActionSubmenus;
};
