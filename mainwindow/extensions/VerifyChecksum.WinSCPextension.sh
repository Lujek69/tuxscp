#!/bin/bash
# @name &Verify Checksum
# @command bash "%EXTENSION_PATH%" "%WINSCP_PATH%" "!E" "!K" "!/" "!\" !&
# @description Compares SHA-256 checksum of the remote file(s) with local file(s) of the same name
# @flag RemoteFiles
# @flag ShowResults
# @require winscp 6.0
# @version 1.0
# @homepage https://winscp.net/eng/docs/extension_verify_file_checksum
#
# LinuxSCP: port rozszerzenia WinSCP "Verify checksum" – zamiast biblioteki .NET (WinSCPnet.dll) tryb
# skryptowy LinuxSCP (linuxscp /command, jak winscp.com) i sha256sum po stronie lokalnej.
# SPDX-License-Identifier: GPL-3.0-or-later

LINUXSCP=$1; SESSION=$2; KEY=$3; REMOTE_DIR=$4; LOCAL_DIR=$5
shift 5
OPEN="open \"$SESSION\""
[ -n "$KEY" ] && OPEN="$OPEN -privatekey=\"$KEY\""

status=0
for NAME in "$@"; do
  # !& podaje pełne ścieżki zdalne albo nazwy względem bieżącego katalogu
  case "$NAME" in
    /*) REMOTE="$NAME" ;;
    *) REMOTE="${REMOTE_DIR%/}/$NAME" ;;
  esac
  LOCAL="${LOCAL_DIR%/}/$(basename -- "$REMOTE")"
  echo "$REMOTE"
  if [ ! -f "$LOCAL" ]; then
    echo "  Local file \"$LOCAL\" does not exist."
    status=1
    continue
  fi
  LOCAL_SUM=$(sha256sum -- "$LOCAL" | cut -d' ' -f1)
  OUT=$("$LINUXSCP" /command "$OPEN" "checksum sha-256 \"$REMOTE\"" "exit" < /dev/null 2>&1)
  REMOTE_SUM=$(printf '%s\n' "$OUT" | grep -Eio '\b[0-9a-f]{64}\b' | tail -1 | tr 'A-F' 'a-f')
  echo "  Local:  $LOCAL_SUM"
  if [ -z "$REMOTE_SUM" ]; then
    echo "  Cannot calculate checksum of remote file:"
    printf '%s\n' "$OUT" | sed 's/^/    /'
    status=1
  elif [ "$REMOTE_SUM" = "$LOCAL_SUM" ]; then
    echo "  Remote: $REMOTE_SUM"
    echo "  Checksums match."
  else
    echo "  Remote: $REMOTE_SUM"
    echo "  Checksums DO NOT match!"
    status=1
  fi
done
exit $status
