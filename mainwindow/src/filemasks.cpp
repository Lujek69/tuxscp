// SPDX-License-Identifier: GPL-3.0-or-later
#include "filemasks.h"

#include <QCoreApplication>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("RemoteWorker", s); }

QRegularExpression wildcard(QString mask)
{
  if (mask == "*.*")   // WinSCP: "*.*" to także pliki bez kropki
    mask = "*";
  QString re;
  for (int i = 0; i < mask.size(); ++i)
  {
    const QChar c = mask[i];
    if (c == '*') re += ".*";
    else if (c == '?') re += '.';
    else if (c == '[')
    {
      const int end = int(mask.indexOf(']', i + 1));
      if (end < 0) { re += "\\["; continue; }
      QString set = mask.mid(i + 1, end - i - 1);
      if (set.startsWith('!')) set[0] = '^';
      re += '[' + set + ']';
      i = end;
    }
    else re += QRegularExpression::escape(QString(c));
  }
  return QRegularExpression(QRegularExpression::anchoredPattern(re), QRegularExpression::CaseInsensitiveOption);
}

bool parseSize(const QString & s, qint64 & out)
{
  static const QRegularExpression re(R"(^(\d+)\s*([KMGkmg]?)$)");
  const auto m = re.match(s.trimmed());
  if (!m.hasMatch()) return false;
  out = m.captured(1).toLongLong();
  const QChar u = m.captured(2).isEmpty() ? QChar() : m.captured(2)[0].toUpper();
  if (u == 'G') out *= 1024LL * 1024 * 1024;
  else if (u == 'M') out *= 1024LL * 1024;
  else if (u == 'K') out *= 1024;
  return true;
}

// "2024-01-01", "2024-01-01 10:00[:00]" albo względnie (TryRelativeStrToDateTime): "1D", "2H", "30N",
// "10S", "1Y", "1M"(miesiąc), z "S" na końcu = od początku jednostki ("1DS"), "today", "yesterday"
bool parseTime(QString s, qint64 & out)
{
  s = s.trimmed();
  for (const char * f : {"yyyy-MM-dd", "yyyy-MM-dd HH:mm", "yyyy-MM-dd HH:mm:ss"})
  {
    const QDateTime t = QDateTime::fromString(s, QString::fromLatin1(f));
    if (t.isValid()) { out = t.toSecsSinceEpoch(); return true; }
  }
  if (s.compare("today", Qt::CaseInsensitive) == 0) s = "0DS";
  else if (s.compare("yesterday", Qt::CaseInsensitive) == 0) s = "1DS";
  static const QRegularExpression re(R"(^(\d+)\s*([YMDHNS])(S?)$)", QRegularExpression::CaseInsensitiveOption);
  const auto m = re.match(s);
  if (!m.hasMatch()) return false;
  const int n = m.captured(1).toInt();
  const QChar unit = m.captured(2)[0].toUpper();
  const bool start = !m.captured(3).isEmpty();
  QDateTime t = QDateTime::currentDateTime();
  switch (unit.toLatin1())
  {
    case 'Y': t = t.addYears(-n); if (start) t = QDateTime(QDate(t.date().year(), 1, 1), QTime(0, 0)); break;
    case 'M': t = t.addMonths(-n); if (start) t = QDateTime(QDate(t.date().year(), t.date().month(), 1), QTime(0, 0)); break;
    case 'D': t = t.addDays(-n); if (start) t = QDateTime(t.date(), QTime(0, 0)); break;
    case 'H': t = t.addSecs(-3600LL * n); if (start) t = QDateTime(t.date(), QTime(t.time().hour(), 0)); break;
    case 'N': t = t.addSecs(-60LL * n); if (start) t = QDateTime(t.date(), QTime(t.time().hour(), t.time().minute())); break;
    default: t = t.addSecs(-n); break;
  }
  out = t.toSecsSinceEpoch();
  return true;
}

} // namespace

bool FileMasks::matchesWildcard(const QString & mask, const QString & name)
{
  return wildcard(mask).match(name).hasMatch();
}

FileMasks::FileMasks(const QString & masks) : FText(masks)
{
  // "|" (poza nawiasami []) dzieli maski włączane i wykluczane
  bool include = true;
  QString part;
  int bracket = 0;
  auto flush = [&] {
    if (!part.trimmed().isEmpty() && !parse(part.trimmed(), include) && FError.isEmpty())
      FError = tr("Mask is invalid near '%1'.").arg(part.trimmed());
    part.clear();
  };
  for (const QChar c : masks)
  {
    if (c == '[') ++bracket;
    else if (c == ']' && bracket > 0) --bracket;
    if (bracket == 0 && (c == ';' || c == ','))
      flush();
    else if (bracket == 0 && c == '|')
    {
      flush();
      if (!include && FError.isEmpty())
        FError = tr("Mask is invalid near '%1'.").arg("|");
      include = false;
    }
    else
      part += c;
  }
  flush();
}

bool FileMasks::parse(const QString & str, bool include)
{
  Mask m;
  // Podział na wzorzec i warunki "<", ">", "<=", ">="
  int i = 0;
  while (i < str.size() && str[i] != '<' && str[i] != '>') ++i;
  QString pattern = str.left(i).trimmed();
  bool directory = false;
  while (i < str.size())
  {
    const bool low = str[i] == '>';
    ++i;
    Boundary b = Open;
    if (i < str.size() && str[i] == '=') { b = Close; ++i; }
    int j = i;
    while (j < str.size() && str[j] != '<' && str[j] != '>') ++j;
    const QString value = str.mid(i, j - i).trimmed();
    i = j;
    qint64 v = 0;
    bool numeric = false;
    value.toLongLong(&numeric);
    if (!numeric && parseTime(value, v))
    {
      (low ? m.LowTime : m.HighTime) = b;
      (low ? m.LowTimeValue : m.HighTimeValue) = v;
    }
    else if (parseSize(value, v))
    {
      (low ? m.LowSize : m.HighSize) = b;
      (low ? m.LowSizeValue : m.HighSizeValue) = v;
    }
    else
      return false;
  }
  if (pattern.endsWith('/') || pattern.endsWith('\\'))
  {
    directory = true;
    while (pattern.endsWith('/') || pattern.endsWith('\\')) pattern.chop(1);
  }
  pattern.replace('\\', '/');
  const int slash = int(pattern.lastIndexOf('/'));
  if (slash >= 0)
  {
    QString dir = pattern.left(slash);
    if (dir.isEmpty()) dir = "/";
    if (dir.startsWith("./")) dir = "*/" + dir.mid(2);   // względem katalogu startowego – uproszczenie
    m.Dir = wildcard(dir);
    m.AnyDir = false;
    pattern = pattern.mid(slash + 1);
  }
  if (!pattern.isEmpty() && pattern != "*" && pattern != "*.*")
  {
    m.Name = wildcard(pattern);
    m.AnyName = false;
  }
  if (directory && (m.LowSize != None || m.HighSize != None || m.LowTime != None || m.HighTime != None))
    return false;
  FMasks[(directory ? 2 : 0) + (include ? 0 : 1)].append(m);
  return true;
}

bool FileMasks::matchesList(const QList<Mask> & masks, const QString & name, bool directory, const QString & path,
                            qint64 size, qint64 mtime, bool recurse)
{
  for (const Mask & m : masks)
  {
    if (!m.AnyDir && !m.Dir.match(path).hasMatch()) continue;
    if (!m.AnyName && !m.Name.match(name).hasMatch()) continue;
    auto check = [](Boundary b, qint64 value, qint64 bound, bool low) {
      if (b == None) return true;
      if (low) return b == Open ? value > bound : value >= bound;
      return b == Open ? value < bound : value <= bound;
    };
    if (check(m.LowSize, size, m.LowSizeValue, true) && check(m.HighSize, size, m.HighSizeValue, false) &&
        check(m.LowTime, mtime, m.LowTimeValue, true) && check(m.HighTime, mtime, m.HighTimeValue, false))
      return true;
  }
  // Katalog pasuje, gdy pasuje któryś z jego katalogów nadrzędnych (MatchesMasks z Recurse)
  if (directory && recurse && path != "/" && !path.isEmpty())
  {
    const int slash = int(path.lastIndexOf('/'));
    const QString parentName = path.mid(slash + 1);
    const QString parentPath = slash <= 0 ? QStringLiteral("/") : path.left(slash);
    return matchesList(masks, parentName, true, parentPath, size, mtime, recurse);
  }
  return false;
}

bool FileMasks::matches(const QString & name, bool directory, const QString & path, qint64 size, qint64 mtime) const
{
  const int base = directory ? 2 : 0;
  const QList<Mask> & inc = FMasks[base];
  const QList<Mask> & exc = FMasks[base + 1];
  const bool included = inc.isEmpty() || matchesList(inc, name, directory, path, size, mtime, true);
  return included && !matchesList(exc, name, directory, path, size, mtime, false);
}

bool FileMasks::matchesFind(const QString & name, bool directory, const QString & path, qint64 size, qint64 mtime,
                            bool & implicit) const
{
  const int base = directory ? 2 : 0;
  const QList<Mask> & inc = FMasks[base];
  const QList<Mask> & exc = FMasks[base + 1];
  const bool implicitInclude = directory || inc.isEmpty();
  const bool explicitInclude = matchesList(inc, name, directory, path, size, mtime, false);
  const bool result = (implicitInclude || explicitInclude) && !matchesList(exc, name, directory, path, size, mtime, false);
  implicit = result && implicitInclude && !explicitInclude && (directory || exc.isEmpty());
  return result;
}

bool FileMasks::matchesName(const QString & name, bool directory, qint64 size, qint64 mtime, bool & implicit) const
{
  const int base = directory ? 2 : 0;
  const QList<Mask> & inc = FMasks[base];
  const QList<Mask> & exc = FMasks[base + 1];
  const bool explicitInclude = matchesList(inc, name, directory, QString(), size, mtime, false);
  const bool result = (inc.isEmpty() || explicitInclude) && !matchesList(exc, name, directory, QString(), size, mtime, false);
  implicit = result && inc.isEmpty() && !explicitInclude && exc.isEmpty();
  return result;
}

bool FileMasks::matchesColor(const QString & name, bool directory, const QString & path, qint64 size, qint64 mtime) const
{
  const int base = directory ? 2 : 0;
  const QList<Mask> & inc = FMasks[base];
  const QList<Mask> & exc = FMasks[base + 1];
  if (inc.isEmpty() && exc.isEmpty())
    return false;   // dopasowanie wyłącznie niejawne
  return (inc.isEmpty() || matchesList(inc, name, directory, path, size, mtime, false)) &&
         !matchesList(exc, name, directory, path, size, mtime, false);
}

void FileMasks::split(const QString & masks, QStringList out[4])
{
  for (int i = 0; i < 4; ++i)
    out[i].clear();
  bool include = true;
  QString part;
  int bracket = 0;
  auto flush = [&] {
    QString m = part.trimmed();
    part.clear();
    if (m.isEmpty())
      return;
    int cond = 0;
    while (cond < m.size() && m[cond] != '<' && m[cond] != '>') ++cond;
    bool directory = cond > 0 && m[cond - 1] == '/';
    if (directory)
    {
      int end = cond;
      while (end > 1 && m[end - 1] == '/') --end;
      m.remove(end, cond - end);
    }
    out[(directory ? 2 : 0) + (include ? 0 : 1)] << m;
  };
  for (const QChar c : masks)
  {
    if (c == '[') ++bracket;
    else if (c == ']' && bracket > 0) --bracket;
    if (bracket == 0 && (c == ';' || c == ','))
      flush();
    else if (bracket == 0 && c == '|')
    {
      flush();
      include = false;
    }
    else
      part += c;
  }
  flush();
}

QString FileMasks::compose(const QStringList lists[4])
{
  auto join = [&](int file, int dir) {
    QStringList all;
    for (const QString & m : lists[file])
    {
      QString t = m.trimmed();
      while (t.endsWith('/') && t.size() > 1) t.chop(1);
      if (!t.isEmpty()) all << t;
    }
    for (const QString & m : lists[dir])
    {
      const QString t = m.trimmed();
      if (!t.isEmpty()) all << (t.endsWith('/') ? t : t + '/');
    }
    return all.join("; ");
  };
  QString result = join(0, 2);
  const QString exclude = join(1, 3);
  if (!exclude.isEmpty())
    result += (result.isEmpty() ? QString() : QStringLiteral(" ")) + "| " + exclude;
  return result;
}
