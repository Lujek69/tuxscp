// SPDX-License-Identifier: GPL-3.0-or-later
// Maski plików WinSCP (core/FileMasks.cpp, TFileMasks):
//   "*.txt; *.html | backup/, *.tmp"  – przed "|" włączane, po "|" wykluczane;
//   rozdzielane ";" albo ","; maska kończąca się "/" dotyczy katalogów, inne – plików;
//   część katalogowa ("logs/*.log", "*/cache/") porównywana ze ścieżką katalogu nadrzędnego,
//   warunki rozmiaru i czasu: "*.iso>1G", "*<=100K", "*>2024-01-01", "*>1D" (zmienione w ostatnim dniu).
// Puste grupy włączające = wszystko włączone; katalog pasuje także, gdy pasuje jego katalog nadrzędny.
#pragma once

#include <QDateTime>
#include <QList>
#include <QRegularExpression>
#include <QString>

class FileMasks
{
public:
  FileMasks() = default;
  explicit FileMasks(const QString & masks);

  bool isEmpty() const { return FText.trimmed().isEmpty(); }
  QString text() const { return FText; }
  bool isValid(QString * error = nullptr) const { if (error) *error = FError; return FError.isEmpty(); }

  // name – nazwa, path – ścieżka katalogu nadrzędnego (z "/"), size/mtime – dla warunków
  bool matches(const QString & name, bool directory, const QString & path, qint64 size, qint64 mtime) const;
  // Jak TFileMasks::DoMatches w TTerminal::FilesFind (bez rekurencji włączania,
  // AllDirsAreImplicitlyIncluded, NoImplicitMatchWithDirExcludeMask): implicit = pasuje tylko
  // niejawnie – katalog przeszukiwany, ale nie zgłaszany jako wynik
  bool matchesFind(const QString & name, bool directory, const QString & path, qint64 size, qint64 mtime,
                   bool & implicit) const;
  // Kolory plików (TCustomScpExplorerForm::DirViewGetItemColor): Matches bez rekurencji
  // włączania, z pominięciem dopasowań niejawnych (pusta lista włączanych i wykluczanych)
  // Maska bez ścieżki (TCustomScpExplorerForm::DirViewMatchMask): zaznaczanie maską i filtr panelu.
  // implicit = pasuje tylko niejawnie (brak masek dla tego rodzaju pozycji)
  bool matchesName(const QString & name, bool directory, qint64 size, qint64 mtime, bool & implicit) const;
  bool matchesColor(const QString & name, bool directory, const QString & path, qint64 size, qint64 mtime) const;
  // Okno "Edytuj maskę": podział na [pliki włączane, pliki wykluczane, katalogi włączane,
  // katalogi wykluczane] (katalogi bez końcowego "/") i złożenie z powrotem (TFileMasks::ComposeMaskStr)
  static void split(const QString & masks, QStringList out[4]);
  static QString compose(const QStringList lists[4]);
  static bool matchesWildcard(const QString & mask, const QString & name);   // *, ?, [..], bez wielkości liter

private:
  enum Boundary { None, Open, Close };
  struct Mask
  {
    QRegularExpression Name, Dir;
    bool AnyName = true, AnyDir = true;
    Boundary LowSize = None, HighSize = None, LowTime = None, HighTime = None;
    qint64 LowSizeValue = 0, HighSizeValue = 0, LowTimeValue = 0, HighTimeValue = 0;
  };
  bool parse(const QString & part, bool include);
  static bool matchesList(const QList<Mask> & masks, const QString & name, bool directory, const QString & path,
                          qint64 size, qint64 mtime, bool recurse);

  QString FText, FError;
  QList<Mask> FMasks[4];   // [katalog?2:0 + (włączane?0:1)]
};
