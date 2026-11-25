// SPDX-License-Identifier: GPL-3.0-or-later
// Okno komunikatu jak w WinSCP (TMessageForm, MessageDlg.cpp): nagłówek ("**nagłówek**" na początku
// tekstu) większą niebieską czcionką, treść, ikona, szczegóły w polu tekstowym pod spodem, przyciski
// w kolejności WinSCP, "Nie pytaj mnie więcej", odliczanie na przycisku i Ctrl+C kopiujące całe okno.
#pragma once

#include <QList>
#include <functional>
#include <QString>

class QWidget;

namespace MessageDlg
{
  enum Type { Warning, Error, Information, Confirmation };   // TMsgDlgType (mtWarning…mtConfirmation)

  // Przyciski (TQueryType qa*) – w tej kolejności w oknie
  enum Answer : unsigned
  {
    Yes = 0x1, No = 0x4, OK = 0x8, Cancel = 0x10, YesToAll = 0x20, NoToAll = 0x40, Abort = 0x80, Retry = 0x100,
    Ignore = 0x200, Skip = 0x400, All = 0x800, Help = 0x1000,
  };

  // TQueryButtonAlias: własny podpis przycisku; OnClick – przycisk nie zamyka okna (np. "Kopiuj klucz")
  struct Alias { unsigned Button; QString Caption; std::function<void()> OnClick = {}; };

  struct Params   // TMessageParams
  {
    QString MoreMessages;          // szczegóły (np. odpowiedź serwera) w polu pod treścią
    QList<Alias> Aliases;
    bool NeverAskAgainCheck = false;   // mpNeverAskAgainCheck: pole "Nie pytaj mnie więcej"
    QString NeverAskAgainCaption;      // inny podpis pola (np. "Nie pokazuj więcej")
    bool * NeverAskAgain = nullptr;    // wynik pola (true = zaznaczone)
    bool NeverAskAgainChecked = false; // stan początkowy pola
    int Timeout = 0;                   // sekundy; po upływie – TimeoutAnswer
    unsigned TimeoutAnswer = 0;
    unsigned DefaultAnswer = 0;        // domyślny przycisk (0 – Tak/OK/Ponów jak w WinSCP)
    QString Caption;                   // inny tytuł okna niż Ostrzeżenie/Błąd/Informacja/Potwierdzenie
  };

  // Zwraca wybrany przycisk (Answer); zamknięcie okna = przycisk anulowania
  unsigned show(QWidget * parent, const QString & message, Type type, unsigned answers, const Params & params = {});

  // Skróty (jak MessageDialog / SimpleErrorDialog w WinSCP)
  void error(QWidget * parent, const QString & message, const QString & moreMessages = QString());
  void operationError(QWidget * parent, const QString & error);   // pierwszy akapit + szczegóły w polu
  void warning(QWidget * parent, const QString & message);
  void information(QWidget * parent, const QString & message);
  bool confirm(QWidget * parent, const QString & message, unsigned answers = Yes | No);   // true = Tak/OK

  QString mainInstruction(const QString & text);   // "**tekst**" – znacznik nagłówka (MainInstructions)
}
