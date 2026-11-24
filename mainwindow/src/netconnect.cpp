// SPDX-License-Identifier: GPL-3.0-or-later
#include "netconnect.h"

#include <QCoreApplication>
#include <QUrl>

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("RemoteWorker", s); }

bool isLocal(const QString & host)
{
  return host.compare("localhost", Qt::CaseInsensitive) == 0 || host.startsWith("127.") || host == "::1";
}

int tcpConnect(const QString & host, int port, int family, int timeoutSec, QString & error)
{
  addrinfo hints = {};
  hints.ai_family = family == 1 ? AF_INET : family == 2 ? AF_INET6 : AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo * res = nullptr;
  const QByteArray h = host.toUtf8(), p = QByteArray::number(port);
  if (getaddrinfo(h.constData(), p.constData(), &hints, &res) != 0 || !res)
  {
    error = tr("Host \"%1\" does not exist.").arg(host);
    return -1;
  }
  int lastErrno = 0, fd = -1;
  for (addrinfo * a = res; a && fd < 0; a = a->ai_next)
  {
    fd = ::socket(a->ai_family, a->ai_socktype | SOCK_CLOEXEC, a->ai_protocol);
    if (fd < 0) { lastErrno = errno; continue; }
    const int flags = fcntl(fd, F_GETFL);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    int rc = ::connect(fd, a->ai_addr, a->ai_addrlen);
    if (rc < 0 && errno == EINPROGRESS)
    {
      pollfd pfd = {fd, POLLOUT, 0};
      rc = ::poll(&pfd, 1, timeoutSec * 1000);
      if (rc == 0) { lastErrno = ETIMEDOUT; rc = -1; }
      else if (rc > 0)
      {
        int soErr = 0;
        socklen_t len = sizeof soErr;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &soErr, &len);
        if (soErr) { lastErrno = soErr; rc = -1; } else rc = 0;
      }
      else lastErrno = errno;
    }
    else if (rc < 0)
      lastErrno = errno;
    if (rc < 0) { ::close(fd); fd = -1; continue; }
    fcntl(fd, F_SETFL, flags);   // libssh przełącza tryb sam
    const int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
  }
  freeaddrinfo(res);
  if (fd < 0)
  {
    if (lastErrno == ECONNREFUSED) error = tr("Network error: Connection to \"%1\" refused.").arg(host);
    else if (lastErrno == ETIMEDOUT) error = tr("Network error: Connection to \"%1\" timed out.").arg(host);
    else if (lastErrno == EHOSTUNREACH || lastErrno == ENETUNREACH) error = tr("Network error: No route to host \"%1\".").arg(host);
    else error = QString::fromLocal8Bit(strerror(lastErrno));
  }
  return fd;
}

bool sendAll(int fd, const QByteArray & data)
{
  qsizetype done = 0;
  while (done < data.size())
  {
    const ssize_t n = ::send(fd, data.constData() + done, size_t(data.size() - done), MSG_NOSIGNAL);
    if (n <= 0) return false;
    done += n;
  }
  return true;
}

bool recvExact(int fd, QByteArray & out, int n)
{
  out.resize(n);
  int done = 0;
  while (done < n)
  {
    const ssize_t r = ::recv(fd, out.data() + done, size_t(n - done), 0);
    if (r <= 0) return false;
    done += int(r);
  }
  return true;
}

// Adres IPv4 do SOCKS4 (bez DNS na pośredniku)
bool resolve4(const QString & host, in_addr & out)
{
  addrinfo hints = {};
  hints.ai_family = AF_INET;
  addrinfo * res = nullptr;
  if (getaddrinfo(host.toUtf8().constData(), nullptr, &hints, &res) != 0 || !res) return false;
  out = reinterpret_cast<sockaddr_in *>(res->ai_addr)->sin_addr;
  freeaddrinfo(res);
  return true;
}

QString proxyError(const QString & detail) { return tr("Proxy error: %1").arg(detail); }

bool socks4(int fd, const ProxySettings & p, const QString & host, int port, QString & error)
{
  QByteArray req("\x04\x01", 2);
  req.append(char(port >> 8)).append(char(port & 0xff));
  const bool remoteDns = p.Dns != 1;
  in_addr a = {};
  if (!remoteDns && !resolve4(host, a))
  {
    error = tr("Host \"%1\" does not exist.").arg(host);
    return false;
  }
  if (remoteDns) req.append("\0\0\0\x01", 4);   // SOCKS4a
  else req.append(reinterpret_cast<const char *>(&a.s_addr), 4);
  req.append(p.User.toUtf8()).append('\0');
  if (remoteDns) req.append(host.toUtf8()).append('\0');
  QByteArray resp;
  if (!sendAll(fd, req) || !recvExact(fd, resp, 8))
  {
    error = proxyError(tr("Connection closed by proxy."));
    return false;
  }
  if (uchar(resp[1]) != 0x5A)
  {
    error = proxyError(QString("SOCKS4 %1").arg(uchar(resp[1])));
    return false;
  }
  return true;
}

bool socks5(int fd, const ProxySettings & p, const QString & host, int port, QString & error)
{
  const bool auth = !p.User.isEmpty();
  QByteArray req = auth ? QByteArray("\x05\x02\x00\x02", 4) : QByteArray("\x05\x01\x00", 3);
  QByteArray resp;
  if (!sendAll(fd, req) || !recvExact(fd, resp, 2) || resp[0] != 5)
  {
    error = proxyError(tr("Connection closed by proxy."));
    return false;
  }
  if (uchar(resp[1]) == 0x02)
  {
    const QByteArray u = p.User.toUtf8(), w = p.Password.toUtf8();
    QByteArray a("\x01", 1);
    a.append(char(u.size())).append(u).append(char(w.size())).append(w);
    if (!sendAll(fd, a) || !recvExact(fd, resp, 2) || resp[1] != 0)
    {
      error = tr("Proxy authentication failed.");
      return false;
    }
  }
  else if (uchar(resp[1]) != 0x00)
  {
    error = proxyError(tr("Access denied."));
    return false;
  }
  req = QByteArray("\x05\x01\x00", 3);
  if (p.Dns != 1)
  {
    const QByteArray h = host.toUtf8();
    req.append('\x03').append(char(h.size())).append(h);
  }
  else
  {
    addrinfo hints = {};
    addrinfo * res = nullptr;
    if (getaddrinfo(host.toUtf8().constData(), nullptr, &hints, &res) != 0 || !res)
    {
      error = tr("Host \"%1\" does not exist.").arg(host);
      return false;
    }
    if (res->ai_family == AF_INET6)
      req.append('\x04').append(reinterpret_cast<const char *>(&reinterpret_cast<sockaddr_in6 *>(res->ai_addr)->sin6_addr), 16);
    else
      req.append('\x01').append(reinterpret_cast<const char *>(&reinterpret_cast<sockaddr_in *>(res->ai_addr)->sin_addr), 4);
    freeaddrinfo(res);
  }
  req.append(char(port >> 8)).append(char(port & 0xff));
  if (!sendAll(fd, req) || !recvExact(fd, resp, 4) || resp[0] != 5)
  {
    error = proxyError(tr("Connection closed by proxy."));
    return false;
  }
  if (resp[1] != 0)
  {
    static const char * const reasons[] = {"", "general SOCKS server failure", "connection not allowed by ruleset",
                                           "network unreachable", "host unreachable", "connection refused",
                                           "TTL expired", "command not supported", "address type not supported"};
    const int code = uchar(resp[1]);
    error = proxyError(QString("SOCKS5: %1").arg(code < 9 ? reasons[code] : "error"));
    return false;
  }
  // Reszta odpowiedzi: adres powiązania i port
  QByteArray rest;
  const int atyp = uchar(resp[3]);
  int len = atyp == 1 ? 4 : atyp == 4 ? 16 : 0;
  if (atyp == 3)
  {
    if (!recvExact(fd, rest, 1)) return false;
    len = uchar(rest[0]);
  }
  return recvExact(fd, rest, len + 2);
}

bool httpConnect(int fd, const ProxySettings & p, const QString & host, int port, QString & error)
{
  const QByteArray target = (host.contains(':') ? '[' + host.toUtf8() + ']' : host.toUtf8()) + ':' + QByteArray::number(port);
  QByteArray req = "CONNECT " + target + " HTTP/1.1\r\nHost: " + target + "\r\n";
  if (!p.User.isEmpty())
    req += "Proxy-Authorization: Basic " + (p.User + ':' + p.Password).toUtf8().toBase64() + "\r\n";
  req += "\r\n";
  if (!sendAll(fd, req))
  {
    error = proxyError(tr("Connection closed by proxy."));
    return false;
  }
  QByteArray resp;
  char c;
  while (!resp.endsWith("\r\n\r\n") && resp.size() < 16384)
  {
    if (::recv(fd, &c, 1, 0) != 1)
    {
      error = proxyError(tr("Connection closed by proxy."));
      return false;
    }
    resp.append(c);
  }
  const QByteArray status = resp.left(resp.indexOf("\r\n"));
  const QByteArray code = status.split(' ').value(1);
  if (code == "407" || code == "401")
  {
    error = tr("Proxy authentication failed.") + "\n" + QString::fromLatin1(status);
    return false;
  }
  if (code != "200")
  {
    error = proxyError(QString::fromLatin1(status));
    return false;
  }
  return true;
}

} // namespace

ProxySettings ProxySettings::fromSession(const SessionData & d)
{
  ProxySettings p;
  p.Method = d.optionInt("ProxyMethod", None);
  p.Host = d.option("ProxyHost");
  p.Port = d.optionInt("ProxyPort", 80);
  p.User = d.option("ProxyUsername");
  p.Password = d.ProxyPassword;
  p.LocalCommand = d.option("ProxyTelnetCommand", "connect %host %port\\n");
  p.Dns = (d.optionInt("ProxyDNS", 1) + 1) % 3;   // zapis (wartość + 2) % 3
  p.Localhost = d.optionBool("ProxyLocalhost", false);
  return p;
}

bool ProxySettings::appliesTo(const QString & host) const
{
  return Method != None && (Localhost || !isLocal(host));
}

QString ProxySettings::expandCommand(const QString & host, int port) const
{
  QString out;
  for (int i = 0; i < LocalCommand.size(); ++i)
  {
    if (LocalCommand[i] != QLatin1Char('%')) { out += LocalCommand[i]; continue; }
    const QStringView rest = QStringView(LocalCommand).mid(i + 1);
    auto take = [&](const char * name, const QString & value) {
      if (!rest.startsWith(QLatin1String(name), Qt::CaseInsensitive)) return false;
      out += value;
      i += int(qstrlen(name));
      return true;
    };
    if (take("%", "%") || take("proxyhost", Host) || take("proxyport", QString::number(Port)) ||
        take("host", host) || take("port", QString::number(port)) || take("user", User) || take("pass", Password))
      continue;
    out += '%';
  }
  return out;
}

QString ProxySettings::curlUrl() const
{
  const char * scheme = nullptr;
  switch (Method)
  {
    case Socks4: scheme = Dns == 1 ? "socks4" : "socks4a"; break;
    case Socks5: scheme = Dns == 1 ? "socks5" : "socks5h"; break;
    case Http: scheme = "http"; break;
    default: return {};
  }
  QUrl u;
  u.setScheme(QString::fromLatin1(scheme));
  u.setHost(Host);
  u.setPort(Port);
  if (!User.isEmpty())
  {
    u.setUserName(User);
    u.setPassword(Password);
  }
  return u.toString(QUrl::FullyEncoded);
}

int Net::connect(const QString & host, int port, int family, int timeoutSec, const ProxySettings & proxy, QString & error)
{
  const bool viaProxy = proxy.appliesTo(host) &&
                        (proxy.Method == ProxySettings::Socks4 || proxy.Method == ProxySettings::Socks5 ||
                         proxy.Method == ProxySettings::Http);
  if (!viaProxy)
    return tcpConnect(host, port, family, timeoutSec, error);
  const int fd = tcpConnect(proxy.Host, proxy.Port, family, timeoutSec, error);
  if (fd < 0)
    return -1;
  timeval tv = {timeoutSec, 0};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
  const bool ok = proxy.Method == ProxySettings::Socks4 ? socks4(fd, proxy, host, port, error)
                  : proxy.Method == ProxySettings::Socks5 ? socks5(fd, proxy, host, port, error)
                                                          : httpConnect(fd, proxy, host, port, error);
  tv = {0, 0};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
  if (!ok)
  {
    ::close(fd);
    return -1;
  }
  return fd;
}
