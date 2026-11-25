#!/bin/bash
# @name &Archive and Download...
# @command bash "%EXTENSION_PATH%" "%WINSCP_PATH%" "!E" "!K" "!/" "!\" "%ArchiveName%" "%Extract%" "%Delete%" !&
# @description Packs the selected remote files into a tar.gz archive on the server and downloads it
# @flag RemoteFiles
# @flag ShowResults
# @flag ApplyToDirectories
# @require winscp 6.0
# @version 1.0
# @homepage https://winscp.net/eng/docs/extension_archive_and_download
# @option - -run group "Archive"
# @option ArchiveName -run textbox "&Archive name:" "archive.tar.gz"
# @option Extract -run checkbox "&Extract the archive locally after download" "" "-extract"
# @option - -config group "Download"
# @option Delete -config checkbox "&Delete the archive from the server" "-delete" "-delete"
#
# LinuxSCP: port rozszerzenia WinSCP "Archive and Download" – archiwum tworzy "tar" na serwerze
# (polecenie "call" trybu skryptowego), pobiera je "get"; bez biblioteki .NET WinSCP.
# SPDX-License-Identifier: GPL-3.0-or-later

LINUXSCP=$1; SESSION=$2; KEY=$3; REMOTE_DIR=$4; LOCAL_DIR=$5; ARCHIVE=$6; EXTRACT=$7; DELETE=$8
shift 8
[ -z "$ARCHIVE" ] && ARCHIVE=archive.tar.gz
OPEN="open \"$SESSION\""
[ -n "$KEY" ] && OPEN="$OPEN -privatekey=\"$KEY\""

# Lista plików dla tar (nazwy w apostrofach, apostrof w nazwie jako '\'')
FILES=""
for NAME in "$@"; do
  NAME=$(basename -- "$NAME")   # !& podaje pełne ścieżki zdalne albo nazwy – tar w katalogu bieżącym
  FILES="$FILES '$(printf '%s' "$NAME" | sed "s/'/'\\\\''/g")'"
done

COMMANDS=("$OPEN" "cd \"$REMOTE_DIR\"" "call tar -czf \"$ARCHIVE\" --$FILES" "lcd \"$LOCAL_DIR\"" "get \"$ARCHIVE\"")
[ "$DELETE" = "-delete" ] && COMMANDS+=("rm \"$ARCHIVE\"")
COMMANDS+=("exit")

echo "Archiving $# item(s) to $REMOTE_DIR/$ARCHIVE and downloading to $LOCAL_DIR..."
"$LINUXSCP" /command "${COMMANDS[@]}" < /dev/null
status=$?
if [ $status -eq 0 ] && [ "$EXTRACT" = "-extract" ]; then
  echo "Extracting $ARCHIVE..."
  (cd "$LOCAL_DIR" && tar -xzf "$ARCHIVE" && rm -f "$ARCHIVE")
  status=$?
fi
[ $status -eq 0 ] && echo "Done." || echo "Failed (exit code $status)."
exit $status
