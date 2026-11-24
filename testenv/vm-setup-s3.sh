#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Serwer S3 (HTTP 9000, HTTPS 9443) na serwerze testowym – "rclone serve s3". Rclone z Debiana (1.60)
# go nie ma, więc skrypt pobiera oficjalne wydanie z downloads.rclone.org (sprawdza sumę SHA-256)
# do /opt/rclone-1.76. Obiekty to zwykłe pliki w /home/test/s3/<kubełek>/…, z kopią danych
# testowych w testbucket/dane. Uruchom po testenv/vm-setup.sh i vm-setup-webdav.sh (certyfikat):
#
#   ssh root@HOST "S3_ACCESS='…' S3_SECRET='…' bash -s" < testenv/vm-setup-s3.sh
#   REMOTE_FS_ROOT=/home/test/s3 transfer_test s3://KLUCZ:SEKRET@HOST:9000 /testbucket/dane klucz_ssh
set -euo pipefail
: "${S3_ACCESS:?}" "${S3_SECRET:?}"
VER=v1.76.0
BIN=/opt/rclone-1.76/rclone

if [ ! -x "$BIN" ]; then
  d=$(mktemp -d)
  (cd "$d" && wget -q "https://downloads.rclone.org/$VER/rclone-$VER-linux-amd64.zip" \
                      "https://downloads.rclone.org/$VER/SHA256SUMS" &&
   grep " rclone-$VER-linux-amd64.zip\$" SHA256SUMS | sha256sum -c - >/dev/null &&
   python3 -I -c 'import zipfile,sys; zipfile.ZipFile(sys.argv[1]).extract(sys.argv[2], ".")' \
     "rclone-$VER-linux-amd64.zip" "rclone-$VER-linux-amd64/rclone")
  install -D -m 755 "$d/rclone-$VER-linux-amd64/rclone" "$BIN"
  rm -rf "$d"
fi

install -d -o test -g test /home/test/s3 /home/test/s3/testbucket
rm -rf /home/test/s3/testbucket/dane
cp -a --sparse=always /home/test/dane /home/test/s3/testbucket/dane
umask 077
# Lista w zmiennej środowiskowej rclone to CSV – para "klucz,sekret" musi być w cudzysłowie
printf "RCLONE_AUTH_KEY='\"%s,%s\"'\n" "$S3_ACCESS" "$S3_SECRET" > /etc/linuxscp/s3.env
umask 022

# --etag-hash "": bez liczenia MD5 przy każdym listingu (plik rzadki 3 GB); --dir-cache-time 1s jak WebDAV
common="--copy-links --dir-cache-time 1s --etag-hash="
unit() {   # nazwa, opis, polecenie
  cat > "/etc/systemd/system/$1.service" <<EOF
[Unit]
Description=$2
After=network-online.target

[Service]
User=test
EnvironmentFile=/etc/linuxscp/s3.env
ExecStart=$3
Restart=on-failure

[Install]
WantedBy=multi-user.target
EOF
}
unit linuxscp-s3 "LinuxSCP test S3 (HTTP)" "$BIN serve s3 /home/test/s3 $common --addr :9000"
unit linuxscp-s3s "LinuxSCP test S3 (HTTPS)" \
  "$BIN serve s3 /home/test/s3 $common --addr :9443 --cert /etc/linuxscp/cert.pem --key /etc/linuxscp/key.pem"

systemctl daemon-reload
for s in linuxscp-s3 linuxscp-s3s; do
  systemctl enable -q --now "$s"
  systemctl restart "$s"
done
sleep 2
systemctl is-active linuxscp-s3 linuxscp-s3s
"$BIN" version | head -1
