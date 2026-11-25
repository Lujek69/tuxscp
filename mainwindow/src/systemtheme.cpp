// SPDX-License-Identifier: GPL-3.0-or-later
#include "systemtheme.h"

#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>

namespace {
const char * Service = "org.freedesktop.portal.Desktop";
const char * Path = "/org/freedesktop/portal/desktop";
const char * Interface = "org.freedesktop.portal.Settings";

QVariant unwrap(QVariant v)
{
  while (v.canConvert<QDBusVariant>())
    v = v.value<QDBusVariant>().variant();
  if (v.canConvert<QDBusArgument>())   // stary portal: Read zwraca v w v
  {
    QDBusVariant inner;
    v.value<QDBusArgument>() >> inner;
    v = inner.variant();
  }
  return v;
}
} // namespace

int SystemTheme::portalColorScheme()
{
  QDBusConnection bus = QDBusConnection::sessionBus();
  if (!bus.isConnected())
    return 0;
  for (const char * method : {"ReadOne", "Read"})
  {
    QDBusMessage m = QDBusMessage::createMethodCall(Service, Path, Interface, method);
    m << QStringLiteral("org.freedesktop.appearance") << QStringLiteral("color-scheme");
    const QDBusMessage r = bus.call(m, QDBus::Block, 500);
    if (r.type() == QDBusMessage::ReplyMessage && !r.arguments().isEmpty())
    {
      bool ok = false;
      const uint v = unwrap(r.arguments().first()).toUInt(&ok);
      return ok && v <= 2 ? int(v) : 0;
    }
  }
  return 0;
}

void SystemTheme::watch(std::function<void()> onChange)
{
  auto * w = new SystemTheme;
  w->setParent(qApp);
  w->FOnChange = std::move(onChange);
  QDBusConnection::sessionBus().connect(Service, Path, Interface, "SettingChanged", w,
                                        SLOT(settingChanged(QString, QString, QDBusVariant)));
}

void SystemTheme::settingChanged(const QString & ns, const QString & key, const QDBusVariant &)
{
  if (ns == "org.freedesktop.appearance" && key == "color-scheme" && FOnChange)
    FOnChange();
}
