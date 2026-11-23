// SPDX-License-Identifier: GPL-3.0-or-later
// Buduje okno Qt z JSON-a wygenerowanego z pliku .dfm (tools/gen_form.py).
// Każda kontrolka dostaje objectName = nazwa z .dfm, pozycję, rozmiar, kotwice
// i wyrównanie 1:1 z oryginału. Logikę okna dopisuje się potem w kodzie,
// odwołując się do kontrolek po nazwach – tak jak w C++Builderze.
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QLineEdit>
#include <QString>
#include <QWidget>

class AnchorHost;

class DfmForm
{
public:
  // jsonPath np. ":/forms/Preferences.json"; root dostaje rozmiar ClientWidth × ClientHeight
  static bool build(QWidget * root, const QString & jsonPath);

  template<class T>
  static T * find(QWidget * root, const QString & name) { return root->findChild<T *>(name); }

  static QString caption(const QString & dfmCaption);   // usuwa znacznik "X" WinSCP
  static QJsonArray treeNodes(QWidget * root, const QString & treeName);

private:
  static void create(const QJsonObject & obj, QWidget * parent, AnchorHost * host);
};

// TFilenameEdit / TDirectoryEdit / TComboEdit: pole z przyciskiem "..."
class BrowseEdit : public QWidget
{
  Q_OBJECT
public:
  explicit BrowseEdit(bool directory, QWidget * parent = nullptr);
  QLineEdit * edit() const { return FEdit; }
  QString text() const { return FEdit->text(); }
  void setText(const QString & t) { FEdit->setText(t); }

private:
  QLineEdit * FEdit;
  bool FDirectory;
};
