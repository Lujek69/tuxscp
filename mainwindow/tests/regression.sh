#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Pełna regresja na serwerze testowym (testenv/vm-setup*.sh): SFTP, SCP, FTP, FTPS, WebDAV, S3 i tryb skryptowy.
# Hasła są czytane z plików w katalogu CREDS i nie są wypisywane.
#
#   HOST=192.168.0.10 KEY=~/.ssh/klucz_testowy CREDS=~/.config/tuxscp-test mainwindow/tests/regression.sh
#
# CREDS: ftp_password, dav_password, s3_access, s3_secret (jak przy vm-setup-ftp/webdav/s3.sh).
cd "$(dirname "$0")/.." || exit 2
H=${HOST:?podaj HOST serwera testowego}
K=${KEY:?podaj KEY – klucz prywatny użytkownika test}
C=${CREDS:?podaj CREDS – katalog z hasłami testowymi}
q() { python3 -c "import urllib.parse,sys;print(urllib.parse.quote(open(sys.argv[1]).read().strip(),safe=''))" "$1"; }
FP=$(q "$C/ftp_password"); DP=$(q "$C/dav_password"); SA=$(q "$C/s3_access"); SS=$(q "$C/s3_secret")
export QT_QPA_PLATFORM=offscreen
run() { echo "== $1"; shift; timeout 1500 "$@" 2>&1 | tail -1; }
run sftp ./build/transfer_test "sftp://test@$H" /home/test/dane "$K"
run scp ./build/transfer_test "scp://test@$H" /home/test/dane "$K"
run ftp ./build/transfer_test "ftp://test:$FP@$H" /home/test/dane "$K"
run ftps ./build/transfer_test "ftpes://test:$FP@$H" /home/test/dane "$K"
REMOTE_FS_ROOT=/home/test/dav run webdav ./build/transfer_test "dav://test:$DP@$H:8080" /dane "$K"
SSH_USER=test REMOTE_FS_ROOT=/home/test/s3 run s3 ./build/transfer_test "s3plain://$SA:$SS@$H:9000" /testbucket/dane "$K"
echo "== script"; tests/script_test.sh "$PWD/build/tuxscp" "test@$H" "$K" 2>&1 | tail -1
