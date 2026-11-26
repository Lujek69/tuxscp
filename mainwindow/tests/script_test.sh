#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Test trybu skryptowego (/command, /script) na serwerze testowym (testenv/vm-setup.sh).
# Użycie: tests/script_test.sh <tuxscp> test@HOST <klucz_prywatny>
set -u
BIN=$1; TARGET=$2; KEY=$3
HOST=${TARGET#*@}
WORK=$(mktemp -d); trap 'rm -rf "$WORK"' EXIT
mkdir -p "$WORK/cfg" "$WORK/local"
export XDG_CONFIG_HOME="$WORK/cfg" TUXSCP_LANG=en
R=/home/test/script_test
FAIL=0
ok() { echo "  ok:   $1"; }
bad() { echo "  FAIL: $1"; FAIL=$((FAIL+1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; echo "$OUT" | sed 's/^/        /' | head -20; fi; }
run() { (cd "$WORK/local" && timeout 120 "$BIN" "$@" < /dev/null 2>&1); }
OPEN="open sftp://$TARGET/ -privatekey=$KEY -hostkey=*"
ssh -i "$KEY" -o BatchMode=yes "$TARGET" "rm -rf $R; mkdir -p $R"

echo "1. Połączenie, katalogi, ls"
OUT=$(run /command "$OPEN" "cd $R" "mkdir sub" "pwd" "ls" "exit"); RC=$?
check "open/cd/mkdir/pwd (rc=$RC)" '[ $RC = 0 ] && echo "$OUT" | grep -q "^Active session: \[1\]" && echo "$OUT" | grep -qx "$R"'
check "ls: katalog sub w formacie WinSCP" 'echo "$OUT" | grep -Eq "^drwx.{6} +0 test +test +[0-9]+ [A-Z][a-z]{2} [ 0-9][0-9] [ 0-9]?[0-9]:[0-9]{2}:[0-9]{2} [0-9]{4} sub$"'

echo "2. put / get z maskami i nazwą docelową"
printf 'a\n' > "$WORK/local/a.txt"; printf 'b\n' > "$WORK/local/b.txt"; printf 'c' > "$WORK/local/c.log"
OUT=$(run /command "$OPEN" "cd $R" "put *.txt" "put c.log sub/" "put a.txt kopia.bak" "ls" "exit"); RC=$?
check "put *.txt, do katalogu i pod nową nazwą (rc=$RC)" '[ $RC = 0 ] && [ "$(ssh -i "$KEY" -o BatchMode=yes "$TARGET" "cd $R && ls -1 . sub | tr \"\n\" \" \"")" = ".: a.txt b.txt kopia.bak sub  sub: c.log " ]'
check "linia postępu" 'echo "$OUT" | grep -Eq "a.txt +\| +2 B \| +[0-9.]+ KB/s \| binary \| 100%"'
mkdir -p "$WORK/local/pobrane"
OUT=$(run /command "$OPEN" "cd $R" "get *.txt pobrane/" "get b.txt pobrane/*.bak" "lcd pobrane" "lls" "exit"); RC=$?
check "get maska i *.bak (rc=$RC)" '[ $RC = 0 ] && [ -f "$WORK/local/pobrane/a.txt" ] && [ "$(cat "$WORK/local/pobrane/b.bak")" = b ]'
check "lls" 'echo "$OUT" | grep -Eq "a.txt$" && echo "$OUT" | grep -Eq "b.bak$"'

ssh -i "$KEY" -o BatchMode=yes "$TARGET" "touch -d 2001-01-01 $R/a.txt; touch -d 2020-01-01 $R/b.txt"
OUT=$(run /command "$OPEN" "cd $R" "get -latest *.txt pobrane/najnowszy.*" "put -nieznany a.txt" "exit"); RC=$?
check "get -latest (najnowszy b.txt pod nową nazwą), nieznany przełącznik" '[ $RC = 1 ] && [ "$(cat "$WORK/local/pobrane/najnowszy.txt")" = b ] && echo "$OUT" | grep -q "Unknown switch '"'"'nieznany'"'"'"'

echo "3. mv, cp, chmod, ln, stat, checksum, call, rm"
OUT=$(run /command "$OPEN" "cd $R" "mv b.txt b2.txt" "cp a.txt sub/" "chmod 600 a.txt" "ln a.txt link.txt" "stat a.txt" "checksum sha-256 a.txt" "call echo wynik" "rm kopia.bak" "exit"); RC=$?
LS=$(ssh -i "$KEY" -o BatchMode=yes "$TARGET" "cd $R && stat -c '%a %n' a.txt; ls -1 . sub | tr '\n' ' '; echo; readlink link.txt")
check "mv/cp/chmod/ln/rm na serwerze (rc=$RC)" '[ $RC = 0 ] && echo "$LS" | grep -q "^600 a.txt" && echo "$LS" | grep -q "b2.txt" && ! echo "$LS" | grep -q "kopia.bak" && echo "$LS" | grep -q "sub: a.txt c.log" && echo "$LS" | grep -q "^a.txt$"'
check "stat" 'echo "$OUT" | grep -Eq "^-rw------- +0 test +test +2 .* a.txt$"'
check "checksum sha-256" 'echo "$OUT" | grep -q "^$(printf "a\n" | sha256sum | cut -c1-64) $R/a.txt$"'
check "call" 'echo "$OUT" | grep -qx "wynik"'

echo "4. Błędy: batch abort przerywa skrypt, continue idzie dalej"
OUT=$(run /command "$OPEN" "cd $R" "rm nie_ma_takiego.txt" "echo po_bledzie" "exit"); RC=$?
check "abort: kod 1, kolejne polecenie nie wykonane" '[ $RC = 1 ] && ! echo "$OUT" | grep -q po_bledzie'
OUT=$(run /command "option batch continue" "$OPEN" "cd $R" "get nie_ma_*.txt" "echo po_bledzie" "exit"); RC=$?
check "continue: kod 1, skrypt idzie dalej, brak pasujących plików" '[ $RC = 1 ] && echo "$OUT" | grep -q po_bledzie && echo "$OUT" | grep -q "No file matching"'
OUT=$(run /command "nieznane" "exit"); RC=$?
check "nieznane polecenie" '[ $RC = 1 ] && echo "$OUT" | grep -q "Unknown command '"'"'nieznane'"'"'"'
# Port przekierowany przez ssh -L: "[127.0.0.1]:PORT" nie ma w known_hosts, więc klucz jest nieznany
FWD=$((20000 + RANDOM % 20000))
ssh -i "$KEY" -o BatchMode=yes -o ExitOnForwardFailure=yes -N -L "$FWD:127.0.0.1:22" "$TARGET" & SSHPID=$!
sleep 2
OUT=$(run /command "open sftp://test@127.0.0.1:$FWD/ -privatekey=$KEY" "exit"); RC=$?
kill $SSHPID 2>/dev/null
check "klucz hosta bez -hostkey w trybie wsadowym: odmowa" '[ $RC = 1 ] && echo "$OUT" | grep -q "Host key wasn.t verified" && ! echo "$OUT" | grep -q "Active session"'

echo "5. synchronize"
mkdir -p "$WORK/local/sync/d"; printf 1 > "$WORK/local/sync/x.txt"; printf 2 > "$WORK/local/sync/d/y.txt"
OUT=$(run /command "$OPEN" "synchronize remote -preview sync $R/sync" "exit"); RC=$?
ssh -i "$KEY" -o BatchMode=yes "$TARGET" "mkdir -p $R/sync; echo stary > $R/sync/zbedny.txt"
OUT=$(run /command "$OPEN" "synchronize remote -preview sync $R/sync" "exit"); RC=$?
check "preview: różnice bez wykonania (rc=$RC)" '[ $RC = 0 ] && echo "$OUT" | grep -q "New local file .*x.txt" && ssh -i "$KEY" -o BatchMode=yes "$TARGET" "[ ! -e $R/sync/x.txt ]"'
OUT=$(run /command "$OPEN" "synchronize remote -delete sync $R/sync" "exit"); RC=$?
check "synchronize remote -delete (rc=$RC)" '[ $RC = 0 ] && ssh -i "$KEY" -o BatchMode=yes "$TARGET" "[ -f $R/sync/x.txt ] && [ -f $R/sync/d/y.txt ] && [ ! -e $R/sync/zbedny.txt ]" && echo "$OUT" | grep -q "zbedny.txt'"'"' deleted"'
OUT=$(run /command "$OPEN" "synchronize remote sync $R/sync" "exit"); RC=$?
check "ponownie: nic do synchronizacji" 'echo "$OUT" | grep -q "Nothing to synchronize."'
printf t > "$WORK/local/sync/pomin.tmp"; printf n > "$WORK/local/sync/nowy.txt"
OUT=$(run /command "$OPEN" "synchronize remote -filemask=|*.tmp sync $R/sync" "exit"); RC=$?
check "synchronize -filemask (rc=$RC)" '[ $RC = 0 ] && ssh -i "$KEY" -o BatchMode=yes "$TARGET" "[ -f $R/sync/nowy.txt ] && [ ! -e $R/sync/pomin.tmp ]"'

echo "5b. keepuptodate (Ctrl-C kończy skrypt)"
mkdir -p "$WORK/local/kut"; printf s > "$WORK/local/kut/stary.txt"
ssh -i "$KEY" -o BatchMode=yes "$TARGET" "mkdir -p $R/kut; echo z > $R/kut/sierota.txt"
(cd "$WORK/local" && timeout 120 "$BIN" /command "$OPEN" "keepuptodate -delete -filemask=|*.tmp kut $R/kut" "echo po_keepuptodate" \
  < /dev/null > "$WORK/kut.log" 2>&1) & KPID=$!
for i in $(seq 50); do grep -q "Watching for changes in" "$WORK/kut.log" 2>/dev/null && break; sleep 0.2; done
printf n > "$WORK/local/kut/nowy.txt"; printf t > "$WORK/local/kut/smieci.tmp"; sleep 2
mkdir -p "$WORK/local/kut/kat/pod"; printf g > "$WORK/local/kut/kat/pod/g.txt"; sleep 2
printf g2 > "$WORK/local/kut/kat/pod/g2.txt"; rm "$WORK/local/kut/stary.txt"; sleep 3
# Ctrl-C prosto do tuxscp: proces w tle ze skryptu dziedziczy ignorowany SIGINT, którego timeout nie przekazuje
pkill -INT -P "$(pgrep -P $KPID -x timeout || echo $KPID)"; wait $KPID; KRC=$?; OUT=$(cat "$WORK/kut.log")
REMOTE=$(ssh -i "$KEY" -o BatchMode=yes "$TARGET" "cd $R/kut && find . -type f | LC_ALL=C sort | tr '\n' ' '")
check "keepuptodate: zmiany na serwerze, maska, -delete" '[ "$REMOTE" = "./kat/pod/g.txt ./kat/pod/g2.txt ./nowy.txt " ]'
check "keepuptodate: Ctrl-C – Terminated by user., kod 1 (rc=$KRC)" '[ $KRC = 1 ] && echo "$OUT" | grep -q "^Watching for changes, press Ctrl-C to abort...$" && echo "$OUT" | grep -q "Change in .* detected." && echo "$OUT" | grep -q "^Terminated by user.$" && ! echo "$OUT" | grep -q po_keepuptodate'

echo "5c. put -append"
printf 'druga\n' > "$WORK/local/dopisz.txt"
ssh -i "$KEY" -o BatchMode=yes "$TARGET" "printf 'pierwsza\n' > $R/dopisz.txt"
OUT=$(run /command "$OPEN" "put -append dopisz.txt $R/" "put -append dopisz.txt $R/nowy_dopisz.txt" "exit"); RC=$?
check "put -append: dopisanie i nowy plik (rc=$RC)" '[ $RC = 0 ] && [ "$(ssh -i "$KEY" -o BatchMode=yes "$TARGET" "cat $R/dopisz.txt $R/nowy_dopisz.txt | tr \"\n\" \" \"")" = "pierwsza druga druga " ]'

echo "6. /script z /parameter, option, help, komentarze"
cat > "$WORK/s.txt" <<SCRIPT
# komentarz
option echo off
$OPEN
cd %1%
option transfer ascii
option
echo "parametr: %2%"
help ls
exit
SCRIPT
OUT=$(run /script="$WORK/s.txt" /parameter // $R "dwa słowa"); RC=$?
check "skrypt z parametrami (rc=$RC)" '[ $RC = 0 ] && echo "$OUT" | grep -q "^parametr: dwa słowa$" && echo "$OUT" | grep -Eq "^transfer +ascii" && echo "$OUT" | grep -q "^ls \[ <directory> \]"'

ssh -i "$KEY" -o BatchMode=yes "$TARGET" "rm -rf $R"
echo
if [ $FAIL = 0 ]; then echo "WSZYSTKO OK (0 błędów)"; else echo "NIEUDANE ($FAIL błędów)"; fi
[ $FAIL = 0 ]
