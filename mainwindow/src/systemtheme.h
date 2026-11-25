// SPDX-License-Identifier: GPL-3.0-or-later
// Jasny/ciemny tryb systemu z portalu XDG (org.freedesktop.appearance color-scheme) – niezależnie
// od wersji Qt i wtyczki motywu platformy (np. Qt 6.8 w AppImage nie odczytuje go na GNOME).
#pragma once

#include <QDBusVariant>
#include <QObject>
#include <functional>

class SystemTheme : public QObject
{
  Q_OBJECT
public:
  // 0 = brak preferencji / portal niedostępny, 1 = ciemny, 2 = jasny
  static int portalColorScheme();
  // Wywołuje onChange przy każdej zmianie color-scheme w portalu
  static void watch(std::function<void()> onChange);

private slots:
  void settingChanged(const QString & ns, const QString & key, const QDBusVariant & value);

private:
  std::function<void()> FOnChange;
};
