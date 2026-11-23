// SPDX-License-Identifier: GPL-3.0-or-later
#include "translator.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibraryInfo>
#include <QLocale>

bool DictTranslator::loadDictionary(const QString & path)
{
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return false;
  const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
  FMap.reserve(o.size());
  for (auto it = o.begin(); it != o.end(); ++it)
    FMap.insert(it.key(), it.value().toString());
  return !FMap.isEmpty();
}

QString DictTranslator::translate(const char *, const char * sourceText, const char *, int) const
{
  if (!sourceText)
    return {};
  const QString src = QString::fromUtf8(sourceText);
  auto it = FMap.constFind(src);
  if (it != FMap.constEnd())
    return it.value();
  return {};   // pusty = Qt użyje tekstu źródłowego
}

// LCID jak w WinSCP (TConfiguration::LocaleSafe): 1045 = polski, 1033 = angielski
int DictTranslator::systemLcid()
{
  return QLocale::system().language() == QLocale::Polish ? 1045 : 1033;
}

QString DictTranslator::dictionaryFor(int lcid)
{
  switch (lcid & 0x3FF)   // język główny (PRIMARYLANGID)
  {
    case 0x15: return ":/i18n/pl.json";
    default: return {};
  }
}

void DictTranslator::install(int lcid)
{
  const QString dict = dictionaryFor(lcid);
  if (dict.isEmpty())
    return;
  auto * t = new DictTranslator;
  if (t->loadDictionary(dict))
  {
    // Najpierw tłumaczenia Qt (okna plików, przyciski standardowe), potem słownik WinSCP –
    // ostatnio zainstalowany ma pierwszeństwo
    auto * qt = new QTranslator(QCoreApplication::instance());
    if (qt->load(QLocale(QLocale::Polish), "qtbase", "_", QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
      QCoreApplication::installTranslator(qt);
    QCoreApplication::installTranslator(t);
    QLocale::setDefault(QLocale(QLocale::Polish));
  }
  else
    delete t;
}

QString trText(const QString & english)
{
  if (english.isEmpty())
    return english;
  const QByteArray utf8 = english.toUtf8();
  return QCoreApplication::translate("WinSCP", utf8.constData());
}
