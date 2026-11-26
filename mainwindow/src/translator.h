// SPDX-License-Identifier: GPL-3.0-or-later
// Tłumaczenia z plików WinSCP (upstream/translations/XX.ini) – słownik angielski -> język
// zbudowany przez tools/gen_translation.py i podpięty jako zwykły QTranslator,
// więc działa dla tr() w kodzie, okien z .dfm i akcji menu.
#pragma once

#include <QHash>
#include <QTranslator>

class DictTranslator : public QTranslator
{
public:
  bool loadDictionary(const QString & path);
  bool isEmpty() const override { return FMap.isEmpty(); }
  QString translate(const char * context, const char * sourceText, const char * disambiguation = nullptr,
                    int n = -1) const override;

  // Języki jak w WinSCP: LCID (LocaleSafe) -> plik słownika
  struct Language { int Lcid; QString Code; QString Name; };   // Name: "Deutsch - German"
  static QList<Language> languages();   // dostępne tłumaczenia (bez angielskiego)
  static int systemLcid();
  static QString dictionaryFor(int lcid);   // pusta = angielski (bez tłumaczenia)
  static void install(int lcid);

private:
  QHash<QString, QString> FMap;
};

// Tłumaczenie napisu pochodzącego z danych (.dfm, mainwindow.json), nie z tr() w kodzie
QString trText(const QString & english);
