// SPDX-License-Identifier: GPL-3.0-or-later
// Połączenie TCP dla SSH (gniazdo przekazywane do libssh): rodzina adresów (AddressFamily),
// limit czasu (Timeout) i pośrednik (ProxyMethod: SOCKS4/4a, SOCKS5, HTTP CONNECT) – jak
// ustawienia strony "Połączenie" i "Proxy" w WinSCP.
#pragma once

#include "sessiondata.h"

#include <QString>

struct ProxySettings
{
  enum Method { None = 0, Socks4 = 1, Socks5 = 2, Http = 3, Telnet = 4, Command = 5 };
  int Method = None;
  QString Host, User, Password, LocalCommand;   // LocalCommand: polecenie (Telnet albo lokalne)
  int Port = 80;
  int Dns = 2;              // TAutoSwitch: 0 = DNS na pośredniku, 1 = lokalnie, 2 = auto (na pośredniku)
  bool Localhost = false;   // także dla połączeń z localhost

  static ProxySettings fromSession(const SessionData & d);
  bool appliesTo(const QString & host) const;
  // Polecenie lokalne z podstawionymi %host, %port, %user, %pass, %proxyhost, %proxyport, %%
  QString expandCommand(const QString & host, int port) const;
  // Adres dla CURLOPT_PROXY ("socks5h://host:port" itd.), pusty = bez pośrednika
  QString curlUrl() const;
};

namespace Net
{
  // 0 = auto, 1 = IPv4, 2 = IPv6 (TAddressFamily). Zwraca gniazdo albo -1 i komunikat jak w WinSCP.
  int connect(const QString & host, int port, int family, int timeoutSec, const ProxySettings & proxy, QString & error);
}
