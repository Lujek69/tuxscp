#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Serwery WebDAV (HTTP 8080, HTTPS 8443) na serwerze testowym – przez rclone z repozytorium Debiana.
# Działają jako użytkownik "test" na katalogu /home/test/dav (z kopią danych testowych w dav/dane).
# Uruchom po testenv/vm-setup.sh:
#
#   ssh root@HOST "DAV_PASSWORD='…' bash -s" < testenv/vm-setup-webdav.sh
#   REMOTE_FS_ROOT=/home/test/dav transfer_test dav://test:HASŁO@HOST:8080 /dane klucz
set -euo pipefail
: "${DAV_PASSWORD:?}"

export DEBIAN_FRONTEND=noninteractive
apt-get install -y -q rclone openssl >/dev/null

install -d -o test -g test /home/test/dav
rm -rf /home/test/dav/dane
cp -a --sparse=always /home/test/dane /home/test/dav/dane
install -d -m 750 -o root -g test /etc/linuxscp
if [ ! -f /etc/linuxscp/cert.pem ]; then
  openssl req -x509 -nodes -newkey rsa:2048 -days 3650 -subj "/CN=linuxscp-test-vm" \
    -keyout /etc/linuxscp/key.pem -out /etc/linuxscp/cert.pem 2>/dev/null
  chgrp test /etc/linuxscp/key.pem /etc/linuxscp/cert.pem
  chmod 640 /etc/linuxscp/key.pem
fi
# Hasła w plikach środowiska dostępnych tylko dla roota (nie w wierszu poleceń ps)
umask 077
printf 'RCLONE_USER=test\nRCLONE_PASS=%s\n' "$DAV_PASSWORD" > /etc/linuxscp/webdav.env
umask 022

unit() {   # nazwa, opis, polecenie
  cat > "/etc/systemd/system/$1.service" <<EOF
[Unit]
Description=$2
After=network-online.target

[Service]
User=test
EnvironmentFile=/etc/linuxscp/webdav.env
ExecStart=$3
Restart=on-failure

[Install]
WantedBy=multi-user.target
EOF
}
unit linuxscp-webdav "LinuxSCP test WebDAV (HTTP)" \
  "/usr/bin/rclone serve webdav /home/test/dav --copy-links --dir-cache-time 1s --addr :8080"
unit linuxscp-webdavs "LinuxSCP test WebDAV (HTTPS)" \
  "/usr/bin/rclone serve webdav /home/test/dav --copy-links --dir-cache-time 1s --addr :8443 --cert /etc/linuxscp/cert.pem --key /etc/linuxscp/key.pem"

systemctl daemon-reload
for s in linuxscp-webdav linuxscp-webdavs; do
  systemctl enable -q --now "$s"
  systemctl restart "$s"
done
sleep 2
systemctl is-active linuxscp-webdav linuxscp-webdavs
rclone version | head -1
