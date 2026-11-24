#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Pośrednik HTTP (CONNECT) na serwerze testowym: tinyproxy z Debiana na porcie 8888, z logowaniem
# (BasicAuth) i bez ograniczenia portów CONNECT – do testów strony "Proxy" w Zaawansowanych
# ustawieniach witryny. SOCKS5 do testów daje "ssh -D" bez instalowania czegokolwiek.
#
#   ssh root@HOST "PROXY_PASSWORD='…' bash -s" < testenv/vm-setup-proxy.sh
#   SESSION_OPTIONS="ProxyMethod=3;ProxyHost=HOST;ProxyPort=8888;ProxyUsername=test" PROXY_PASSWORD=… transfer_test …
set -euo pipefail
: "${PROXY_PASSWORD:?}"
export DEBIAN_FRONTEND=noninteractive
apt-get install -y -q tinyproxy >/dev/null
umask 027
cat > /etc/tinyproxy/tinyproxy.conf <<EOF
User tinyproxy
Group tinyproxy
Port 8888
Timeout 600
LogFile "/var/log/tinyproxy/tinyproxy.log"
LogLevel Info
MaxClients 100
Allow 127.0.0.1
Allow 192.168.0.0/16
BasicAuth test $PROXY_PASSWORD
ViaProxyName "tinyproxy"
EOF
chgrp tinyproxy /etc/tinyproxy/tinyproxy.conf
systemctl restart tinyproxy
sleep 1
systemctl is-active tinyproxy
