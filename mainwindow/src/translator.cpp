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

namespace
{
// Tłumaczenia WinSCP (upstream/translations): kod pliku, LCID jak TConfiguration::LocaleSafe,
// język Qt (wybór wg systemu i tłumaczenia Qt) oraz nazwa jak na liście języków WinSCP.
// Esperanto i kabylski nie mają LCID w Windows – wartości własne (0x7E01, 0x7E02).
struct LangDef { const char * Code; int Lcid; QLocale::Language Lang; QLocale::Territory Territory; const char * Name; };
const LangDef Langs[] = {
  {"AF", 1078, QLocale::Afrikaans, QLocale::AnyTerritory, "Afrikaans - Afrikaans"},
  {"AR", 1025, QLocale::Arabic, QLocale::AnyTerritory, "العربية - Arabic"},
  {"BE", 1059, QLocale::Belarusian, QLocale::AnyTerritory, "Беларуская - Belarusian"},
  {"BG", 1026, QLocale::Bulgarian, QLocale::AnyTerritory, "Български - Bulgarian"},
  {"BN", 1093, QLocale::Bangla, QLocale::AnyTerritory, "বাংলা - Bengali"},
  {"CA", 1027, QLocale::Catalan, QLocale::AnyTerritory, "Català - Catalan"},
  {"CH", 1028, QLocale::Chinese, QLocale::Taiwan, "繁體中文 - Chinese (Traditional)"},
  {"CHS", 2052, QLocale::Chinese, QLocale::China, "简体中文 - Chinese (Simplified)"},
  {"CS", 1029, QLocale::Czech, QLocale::AnyTerritory, "Čeština - Czech"},
  {"DA", 1030, QLocale::Danish, QLocale::AnyTerritory, "Dansk - Danish"},
  {"DE", 1031, QLocale::German, QLocale::AnyTerritory, "Deutsch - German"},
  {"EL", 1032, QLocale::Greek, QLocale::AnyTerritory, "Ελληνικά - Greek"},
  {"ES", 1034, QLocale::Spanish, QLocale::AnyTerritory, "Español - Spanish"},
  {"ET", 1061, QLocale::Estonian, QLocale::AnyTerritory, "Eesti - Estonian"},
  {"FA", 1065, QLocale::Persian, QLocale::AnyTerritory, "فارسی - Persian"},
  {"FI", 1035, QLocale::Finnish, QLocale::AnyTerritory, "Suomi - Finnish"},
  {"FP", 1124, QLocale::Filipino, QLocale::AnyTerritory, "Filipino - Filipino"},
  {"FR", 1036, QLocale::French, QLocale::AnyTerritory, "Français - French"},
  {"GL", 1110, QLocale::Galician, QLocale::AnyTerritory, "Galego - Galician"},
  {"HE", 1037, QLocale::Hebrew, QLocale::AnyTerritory, "עברית - Hebrew"},
  {"HR", 1050, QLocale::Croatian, QLocale::AnyTerritory, "Hrvatski - Croatian"},
  {"HU", 1038, QLocale::Hungarian, QLocale::AnyTerritory, "Magyar - Hungarian"},
  {"IN", 1057, QLocale::Indonesian, QLocale::AnyTerritory, "Bahasa Indonesia - Indonesian"},
  {"IS", 1039, QLocale::Icelandic, QLocale::AnyTerritory, "Íslenska - Icelandic"},
  {"IT", 1040, QLocale::Italian, QLocale::AnyTerritory, "Italiano - Italian"},
  {"JP", 1041, QLocale::Japanese, QLocale::AnyTerritory, "日本語 - Japanese"},
  {"KA", 1079, QLocale::Georgian, QLocale::AnyTerritory, "ქართული - Georgian"},
  {"KO", 1042, QLocale::Korean, QLocale::AnyTerritory, "한국어 - Korean"},
  {"LT", 1063, QLocale::Lithuanian, QLocale::AnyTerritory, "Lietuvių - Lithuanian"},
  {"LV", 1062, QLocale::Latvian, QLocale::AnyTerritory, "Latviešu - Latvian"},
  {"MK", 1071, QLocale::Macedonian, QLocale::AnyTerritory, "Македонски - Macedonian"},
  {"MS", 1086, QLocale::Malay, QLocale::AnyTerritory, "Bahasa Melayu - Malay"},
  {"MYA", 1109, QLocale::Burmese, QLocale::AnyTerritory, "မြန်မာ - Burmese"},
  {"NL", 1043, QLocale::Dutch, QLocale::AnyTerritory, "Nederlands - Dutch"},
  {"NO", 1044, QLocale::NorwegianBokmal, QLocale::AnyTerritory, "Norsk - Norwegian"},
  {"PA", 1094, QLocale::Punjabi, QLocale::AnyTerritory, "ਪੰਜਾਬੀ - Punjabi"},
  {"PL", 1045, QLocale::Polish, QLocale::AnyTerritory, "Polski - Polish"},
  {"PT", 1046, QLocale::Portuguese, QLocale::Brazil, "Português (Brasil) - Portuguese (Brazil)"},
  {"PTG", 2070, QLocale::Portuguese, QLocale::Portugal, "Português - Portuguese"},
  {"RO", 1048, QLocale::Romanian, QLocale::AnyTerritory, "Română - Romanian"},
  {"RU", 1049, QLocale::Russian, QLocale::AnyTerritory, "Русский - Russian"},
  {"SK", 1051, QLocale::Slovak, QLocale::AnyTerritory, "Slovenčina - Slovak"},
  {"SL", 1060, QLocale::Slovenian, QLocale::AnyTerritory, "Slovenščina - Slovenian"},
  {"SRL", 2074, QLocale::Serbian, QLocale::AnyTerritory, "Srpski - Serbian (Latin)"},
  {"SV", 1053, QLocale::Swedish, QLocale::AnyTerritory, "Svenska - Swedish"},
  {"TA", 1097, QLocale::Tamil, QLocale::AnyTerritory, "தமிழ் - Tamil"},
  {"TH", 1054, QLocale::Thai, QLocale::AnyTerritory, "ไทย - Thai"},
  {"TR", 1055, QLocale::Turkish, QLocale::AnyTerritory, "Türkçe - Turkish"},
  {"UK", 1058, QLocale::Ukrainian, QLocale::AnyTerritory, "Українська - Ukrainian"},
  {"VI", 1066, QLocale::Vietnamese, QLocale::AnyTerritory, "Tiếng Việt - Vietnamese"},
  {"XXE", 0x7E01, QLocale::Esperanto, QLocale::AnyTerritory, "Esperanto - Esperanto"},
  {"XXK", 0x7E02, QLocale::Kabyle, QLocale::AnyTerritory, "Taqbaylit - Kabyle"},
};

QString dictPath(const LangDef & l) { return ":/i18n/" + QString::fromLatin1(l.Code).toLower() + ".json"; }

const LangDef * findLang(int lcid)
{
  for (const LangDef & l : Langs)
    if (l.Lcid == lcid)
      return &l;
  // Inny wariant regionalny tego samego języka (PRIMARYLANGID), np. 3082 = hiszpański (nowoczesny)
  for (const LangDef & l : Langs)
    if (lcid < 0x7E00 && (l.Lcid & 0x3FF) == (lcid & 0x3FF))
      return &l;
  return nullptr;
}

QLocale localeOf(const LangDef & l)
{
  return QLocale(l.Lang, l.Territory == QLocale::AnyTerritory ? QLocale::AnyTerritory : l.Territory);
}
}

QList<DictTranslator::Language> DictTranslator::languages()
{
  QList<Language> out;
  for (const LangDef & l : Langs)
    if (QFile::exists(dictPath(l)))
      out.append({l.Lcid, QString::fromLatin1(l.Code), QString::fromUtf8(l.Name)});
  return out;
}

// Język systemu -> LCID tłumaczenia (chiński wg pisma/regionu, portugalski wg regionu); brak – angielski
int DictTranslator::systemLcid()
{
  const QLocale sys = QLocale::system();
  if (sys.language() == QLocale::Chinese)
  {
    const bool traditional = sys.script() == QLocale::TraditionalHanScript || sys.territory() == QLocale::Taiwan ||
                             sys.territory() == QLocale::HongKong || sys.territory() == QLocale::Macao;
    return traditional ? 1028 : 2052;
  }
  if (sys.language() == QLocale::Portuguese)
    return sys.territory() == QLocale::Brazil ? 1046 : 2070;
  for (const LangDef & l : Langs)
    if (l.Lang == sys.language() && QFile::exists(dictPath(l)))
      return l.Lcid;
  if (sys.language() == QLocale::NorwegianNynorsk)
    return 1044;
  return 1033;
}

QString DictTranslator::dictionaryFor(int lcid)
{
  const LangDef * l = findLang(lcid);
  return l && QFile::exists(dictPath(*l)) ? dictPath(*l) : QString();
}

void DictTranslator::install(int lcid)
{
  const QString dict = dictionaryFor(lcid);
  const LangDef * lang = findLang(lcid);
  if (dict.isEmpty() || !lang)
    return;
  auto * t = new DictTranslator;
  if (t->loadDictionary(dict))
  {
    // Najpierw tłumaczenia Qt (okna plików, przyciski standardowe), potem słownik WinSCP –
    // ostatnio zainstalowany ma pierwszeństwo
    const QLocale locale = localeOf(*lang);
    auto * qt = new QTranslator(QCoreApplication::instance());
    if (qt->load(locale, "qtbase", "_", QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
      QCoreApplication::installTranslator(qt);
    QCoreApplication::installTranslator(t);
    QLocale::setDefault(locale);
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
