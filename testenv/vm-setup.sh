#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Przygotowuje serwer testowy (Debian) dla LinuxSCP: konto "test" logujące się
# kluczem i katalog ~/dane z przypadkami brzegowymi dla menedżera plików.
#
# Uruchamiane jako root na serwerze, klucz publiczny podawany na stdin… albo prościej:
#   ssh root@HOST "PUBKEY='$(cat ~/.ssh/linuxscp_test_ed25519.pub)' bash -s" < testenv/vm-setup.sh
#
# Skrypt jest idempotentny: katalog ~/dane jest za każdym razem tworzony od nowa.
set -euo pipefail

: "${PUBKEY:?Ustaw PUBKEY na klucz publiczny do logowania jako test}"
USER_NAME=test
HOME_DIR=/home/$USER_NAME
DATA=$HOME_DIR/dane

# --- konto ------------------------------------------------------------------
if ! id "$USER_NAME" >/dev/null 2>&1; then
  useradd --create-home --shell /bin/bash --comment "LinuxSCP test" "$USER_NAME"
fi
passwd --lock "$USER_NAME" >/dev/null   # bez hasła – logowanie tylko kluczem
install -d -m 700 -o "$USER_NAME" -g "$USER_NAME" "$HOME_DIR/.ssh"
printf '%s\n' "$PUBKEY" > "$HOME_DIR/.ssh/authorized_keys"
chown "$USER_NAME:$USER_NAME" "$HOME_DIR/.ssh/authorized_keys"
chmod 600 "$HOME_DIR/.ssh/authorized_keys"

# --- dane testowe -------------------------------------------------------------
if [ -d "$DATA" ]; then
  chmod -R u+rwX "$DATA"
  rm -rf "$DATA"
fi
mkdir -p "$DATA"
cd "$DATA"

# Rozmiary (formatowanie B / KB / MB / GB w kolumnie Size i pasku stanu)
: > pusty.txt
printf 'a' > 1_bajt.txt
head -c 1023 /dev/urandom > 1023_bajty.bin
head -c 1024 /dev/urandom > 1_KB.bin
head -c $((5 * 1024 * 1024)) /dev/urandom > 5_MB.bin
head -c $((100 * 1024 * 1024)) /dev/urandom > 100_MB.bin
truncate -s 3G rzadki_3_GB.img          # plik rzadki: duży rozmiar, zero miejsca

# Nazwy plików
printf 'Zażółć gęślą jaźń\n' > 'zażółć gęślą jaźń.txt'
printf 'spacje\n' > 'plik ze spacjami.txt'
printf 'spacja na końcu\n' > 'spacja na końcu .txt'
printf 'emoji\n' > '📁 emoji 🚀.txt'
printf 'znaki\n' > "znaki_specjalne_#%&'()[]{}!@\$;,=+~.txt"
printf 'wiele kropek\n' > 'archiwum.tar.gz.bak'
printf 'bez rozszerzenia\n' > README
printf 'wielkie litery\n' > WIELKIE.TXT
printf 'małe litery\n' > wielkie.txt  # różni się tylko wielkością liter
printf 'myślnik\n' > -zaczyna-sie-od-myslnika.txt
mkdir 'Katalog ze spacjami' 'Ąę katalog'
mkdir -p 'nazwa_'"$(printf 'x%.0s' $(seq 1 200))"

# Pliki i katalogi ukryte
printf 'ukryty\n' > .ukryty.txt
mkdir -p .config/aplikacja && printf 'klucz=wartość\n' > .config/aplikacja/ustawienia.ini

# Dowiązania symboliczne
printf 'cel\n' > cel.txt
ln -s cel.txt link_do_pliku.txt
ln -s 'Katalog ze spacjami' link_do_katalogu
ln -s nie_istnieje.txt link_zerwany.txt
ln -s /etc link_bezwzgledny_etc
ln -s link_petla_b link_petla_a && ln -s link_petla_a link_petla_b

# Uprawnienia
printf 'tylko do odczytu\n' > tylko_odczyt.txt && chmod 444 tylko_odczyt.txt
printf '#!/bin/sh\necho hej\n' > skrypt.sh && chmod 755 skrypt.sh
printf 'sekret\n' > prywatny.txt && chmod 600 prywatny.txt
mkdir brak_dostepu && printf 'x\n' > brak_dostepu/plik.txt && chmod 000 brak_dostepu
mkdir tylko_wejscie && printf 'x\n' > tylko_wejscie/plik.txt && chmod 311 tylko_wejscie
mkdir lepki && chmod 1777 lepki
printf 'cudzy\n' > nalezy_do_roota.txt  # właściciel zmieniony niżej

# Daty (kolumna Changed, sortowanie, synchronizacja)
printf 'stary\n' > stary_2001.txt && touch -d '2001-01-01 12:00:00' stary_2001.txt
printf 'przyszlosc\n' > z_przyszlosci.txt && touch -d '2035-06-15 08:30:00' z_przyszlosci.txt
printf 'epoka\n' > epoka_1970.txt && touch -d '1970-01-02 00:00:00' epoka_1970.txt

# Struktury katalogów
mkdir -p gleboko/a/b/c/d/e/f/g/h && printf 'dno\n' > gleboko/a/b/c/d/e/f/g/h/dno.txt
mkdir pusty_katalog
mkdir duzo_plikow
for i in $(seq -w 1 2000); do printf '%s\n' "$i" > "duzo_plikow/plik_$i.txt"; done
mkdir -p synchronizacja/{lokalny_wzor,zdalny}
for f in a b c; do printf '%s\n' "$f" > "synchronizacja/zdalny/$f.txt"; done

chown -R "$USER_NAME:$USER_NAME" "$DATA"
chown root:root nalezy_do_roota.txt link_bezwzgledny_etc
# chmod 000 ustawione wcześniej przetrwało chown; upewnij się:
chmod 000 brak_dostepu

echo "OK: konto $USER_NAME, dane w $DATA:"
du -sh --apparent-size "$DATA" | cut -f1 | sed 's/^/  rozmiar pozorny: /'
du -sh "$DATA" | cut -f1 | sed 's/^/  na dysku:       /'
echo "  wpisów: $(find "$DATA" -mindepth 1 | wc -l)"
