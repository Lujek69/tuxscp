#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Serwer FTP/FTPS (vsftpd) na serwerze testowym dla LinuxSCP.
# Konto "test" dostaje hasło tylko do FTP – logowanie hasłem przez SSH zostaje wyłączone.
#
#   ssh root@HOST "FTP_PASSWORD='…' bash -s" < testenv/vm-setup-ftp.sh
set -euo pipefail
: "${FTP_PASSWORD:?Ustaw FTP_PASSWORD}"

export DEBIAN_FRONTEND=noninteractive
apt-get install -y -q vsftpd openssl >/dev/null

echo "test:${FTP_PASSWORD}" | chpasswd

# SSH: konto test tylko z kluczem (hasło służy wyłącznie do FTP)
cat > /etc/ssh/sshd_config.d/linuxscp-test.conf <<'EOF'
Match User test
    PasswordAuthentication no
    KbdInteractiveAuthentication no
EOF
systemctl reload ssh

# Certyfikat do FTPS (samopodpisany – program zapyta o jego akceptację, jak WinSCP)
if [ ! -f /etc/ssl/private/vsftpd.pem ]; then
  openssl req -x509 -nodes -newkey rsa:2048 -days 3650 -subj "/CN=linuxscp-test-vm" \
    -keyout /etc/ssl/private/vsftpd.pem -out /etc/ssl/private/vsftpd.pem 2>/dev/null
  chmod 600 /etc/ssl/private/vsftpd.pem
fi

cat > /etc/vsftpd.conf <<'EOF'
listen=YES
listen_ipv6=NO
anonymous_enable=NO
local_enable=YES
write_enable=YES
local_umask=022
dirmessage_enable=NO
use_localtime=NO
mdtm_write=YES
xferlog_enable=YES
connect_from_port_20=NO
pasv_enable=YES
pasv_min_port=40000
pasv_max_port=40100
secure_chroot_dir=/var/run/vsftpd/empty
pam_service_name=vsftpd
# FTPS jawne (AUTH TLS), ale bez wymuszania – testujemy oba warianty
ssl_enable=YES
rsa_cert_file=/etc/ssl/private/vsftpd.pem
rsa_private_key_file=/etc/ssl/private/vsftpd.pem
allow_anon_ssl=NO
force_local_data_ssl=NO
force_local_logins_ssl=NO
ssl_tlsv1=NO
ssl_sslv2=NO
ssl_sslv3=NO
require_ssl_reuse=NO
EOF
mkdir -p /var/run/vsftpd/empty
systemctl restart vsftpd
systemctl is-active vsftpd
