#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Certyfikat klucza hosta (SSH host CA) na serwerze testowym: osobny sshd na porcie 2222 z kluczem
# ed25519 podpisanym przez testowy urząd certyfikacji. Główny sshd (port 22) zostaje bez zmian.
# Na razie nieużywane: libssh (0.11/0.12) nie negocjuje algorytmów *-cert-v01@openssh.com, więc TuxSCP
# nie może sprawdzać certyfikatów hosta – usługa przygotowana pod przyszły rdzeń WinSCP (PuTTY je obsługuje).
# Usługa jest domyślnie wyłączona po testach: systemctl start linuxscp-sshd-hostca
# Klucz publiczny CA do testów (Preferencje > Bezpieczeństwo > Zaufane urzędy certyfikacji):
#
#   ssh root@HOST "bash -s" < testenv/vm-setup-hostca.sh
#   ssh root@HOST cat /etc/linuxscp/hostca/host_ca.pub > ~/.config/linuxscp-test/host_ca.pub
set -euo pipefail
D=/etc/linuxscp/hostca
mkdir -p "$D"
chmod 700 "$D"
[ -f "$D/host_ca" ] || ssh-keygen -q -t ed25519 -N '' -C 'TuxSCP test host CA' -f "$D/host_ca"
[ -f "$D/ssh_host_ed25519_key" ] || ssh-keygen -q -t ed25519 -N '' -f "$D/ssh_host_ed25519_key"
# Zasady (principals): adresy i nazwa hosta; ważność 5 lat
PRINCIPALS="$(hostname),$(hostname -I | tr ' ' '\n' | grep -v '^$' | paste -sd,)"
ssh-keygen -q -s "$D/host_ca" -h -I "tuxscp-test-host" -n "$PRINCIPALS" -V -1d:+1825d "$D/ssh_host_ed25519_key.pub"
cat > "$D/sshd_config" <<EOF
Port 2222
HostKey $D/ssh_host_ed25519_key
HostCertificate $D/ssh_host_ed25519_key-cert.pub
PubkeyAuthentication yes
PasswordAuthentication no
KbdInteractiveAuthentication no
Subsystem sftp /usr/lib/openssh/sftp-server
PidFile /run/linuxscp-sshd-hostca.pid
EOF
cat > /etc/systemd/system/linuxscp-sshd-hostca.service <<EOF
[Unit]
Description=sshd z certyfikatem hosta (testy TuxSCP)
After=network.target

[Service]
ExecStartPre=/usr/sbin/sshd -t -f $D/sshd_config
ExecStart=/usr/sbin/sshd -D -f $D/sshd_config
Restart=on-failure

[Install]
WantedBy=multi-user.target
EOF
mkdir -p /run/sshd
systemctl daemon-reload
systemctl enable --now linuxscp-sshd-hostca >/dev/null
systemctl restart linuxscp-sshd-hostca
systemctl is-active linuxscp-sshd-hostca
echo "principals: $PRINCIPALS"
