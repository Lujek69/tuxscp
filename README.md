# TuxSCP

Natywny port [WinSCP](https://winscp.net/) na Linuksa w Qt 6. Celem jest wygląd i zachowanie
praktycznie identyczne z WinSCP: układ Commander i Explorer, kolejka transferów, synchronizacja,
edycja plików, tryb skryptowy zgodny z `winscp.com`, protokoły SFTP, SCP, FTP/FTPS, WebDAV i S3.

> **English:** TuxSCP is a native Linux port of WinSCP built with Qt 6, aiming to look and behave
> practically identically to WinSCP (Commander/Explorer interface, transfer queue, synchronization,
> scripting compatible with `winscp.com`; SFTP, SCP, FTP/FTPS, WebDAV, S3). The user interface is
> available in English and in 51 other languages from the official WinSCP translations. Download the AppImage or `.deb` from
> [Releases](https://github.com/Lujek69/tuxscp/releases).

Projekt jest oparty na kodzie WinSCP (GPL v3), ale nie jest oficjalnym produktem WinSCP.
Ikony WinSCP nie są objęte GPL, więc ich nie używamy – TuxSCP ma własny motyw ikon
(z AdwaitaLegacy jako zapasowym) i własne logo.

Wcześniej projekt nazywał się LinuxSCP. Przy pierwszym uruchomieniu TuxSCP kopiuje konfigurację
z `~/.config/LinuxSCP` (strony, ustawienia, rozszerzenia) do `~/.config/TuxSCP`; stary katalog zostaje.

## Pobieranie

Gotowe paczki są w zakładce **Releases**:

- `TuxSCP-<wersja>-x86_64.AppImage` – działa bez instalacji na większości dystrybucji z glibc ≥ 2.39
  (Ubuntu 24.04, Debian 13, Fedora 40, Linux Mint 22, Arch i nowsze):
  `chmod +x TuxSCP-*.AppImage && ./TuxSCP-*.AppImage`
- `tuxscp_<wersja>_amd64.deb` – Debian 13 / Ubuntu i pochodne: `sudo apt install ./tuxscp_*_amd64.deb`

Sumy kontrolne są w pliku `SHA256SUMS`.

## Języki

Interfejs jest po angielsku i w 51 innych językach z oficjalnych tłumaczeń WinSCP
(`upstream/translations`, m.in. polski, niemiecki, francuski, hiszpański, włoski, czeski, rosyjski,
ukraiński, japoński, chiński, koreański, portugalski). Język wybiera się według ustawień systemu albo
w Preferencje > Środowisko > Języki. Teksty dodane w TuxSCP (opcje specyficzne dla Linuksa, około 160)
są przetłumaczone na polski (`mainwindow/res/i18n/pl_extra.json`); w innych językach są po angielsku –
tłumaczenie można dodać w pliku `mainwindow/res/i18n/<kod>_extra.json` (np. `de_extra.json`).
Niektóre tłumaczenia WinSCP są niepełne (np. arabskie, hebrajskie, łotewskie) – brakujące teksty są
po angielsku.

## Struktura

| Katalog | Zawartość |
|---|---|
| `upstream/` | submoduł z oryginalnym kodem WinSCP (źródło układów `.dfm`, tekstów i logiki) |
| `tools/` | `dfm.py` – parser plików `.dfm`; generatory okien, menu i tłumaczeń |
| `mainwindow/` | program TuxSCP (źródła, zasoby, testy, paczki) |
| `art/` | źródła ikon i logo TuxSCP |
| `testenv/` | skrypty serwera testowego (SSH, FTP, WebDAV, S3, pośrednik) |
| `docs/` | analiza kodu WinSCP i plan portu |

## Budowanie

Źródła z podmodułem WinSCP (potrzebny przy budowaniu – z niego powstają okna i tłumaczenia):

```bash
git clone --recurse-submodules --shallow-submodules https://github.com/Lujek69/tuxscp.git
# albo w istniejącym klonie:
git submodule update --init --depth 1
```

Fedora:

```bash
sudo dnf install gcc-c++ cmake ninja-build python3 qt6-qtbase-devel qt6-qtsvg libssh-devel libcurl-devel \
  openssl-devel adwaita-icon-theme-legacy liberation-sans-fonts
```

Debian 13 / Ubuntu 24.04:

```bash
sudo apt install build-essential cmake ninja-build pkg-config python3 qt6-base-dev qt6-base-dev-tools \
  qt6-svg-plugins libssh-dev libcurl4-openssl-dev libssl-dev adwaita-icon-theme-legacy fonts-liberation
```

Budowanie i uruchomienie:

```bash
cmake -S mainwindow -B mainwindow/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build mainwindow/build
./mainwindow/build/tuxscp
```

Adres strony projektu w oknie „O programie” można zmienić przy konfiguracji
(`-DTUXSCP_HOMEPAGE_URL=…`; pusty ukrywa odnośnik).

## Serwer testowy

FTP/FTPS na tym samym serwerze: `testenv/vm-setup-ftp.sh` (vsftpd, certyfikat
samopodpisany; konto `test` dostaje hasło tylko do FTP – SSH dalej wyłącznie kluczem).
WebDAV: `testenv/vm-setup-webdav.sh` (rclone z Debiana na portach 8080/HTTP i 8443/HTTPS,
katalog `/home/test/dav` z kopią danych testowych).
S3: `testenv/vm-setup-s3.sh` („rclone serve s3” z oficjalnego wydania rclone 1.76 – w Debianie go nie
ma, MinIO nie udostępnia już plików do pobrania; porty 9000/HTTP i 9443/HTTPS, kubełek `testbucket`).


`testenv/vm-setup.sh` przygotowuje serwer Debian do testów: konto `test`
(logowanie tylko kluczem) i katalog `~/dane` z przypadkami brzegowymi:
rozmiary od 0 B do pliku rzadkiego 3 GB, nazwy z polskimi znakami, spacjami
i emoji, dowiązania (zerwane, pętle), różne uprawnienia, stare daty,
2000 plików w jednym katalogu, głębokie zagnieżdżenie.

```bash
ssh-keygen -t ed25519 -N "" -f ~/.ssh/linuxscp_test_ed25519
ssh-copy-id -i ~/.ssh/linuxscp_test_ed25519.pub root@SERWER
ssh -i ~/.ssh/linuxscp_test_ed25519 root@SERWER \
  "PUBKEY='$(cat ~/.ssh/linuxscp_test_ed25519.pub)' bash -s" < testenv/vm-setup.sh
```

Skrypt można uruchamiać wielokrotnie – `~/dane` jest odtwarzany od zera.

## Stan

- Okno logowania i okno główne odwzorowują układ z plików `.dfm` WinSCP.
- Połączenia SFTP (libssh): logowanie kluczem, agentem SSH lub hasłem,
  weryfikacja klucza hosta w `~/.ssh/known_hosts`, przeglądanie katalogów.
- Strony zapisywane w `~/.config/TuxSCP/WinSCP.ini` (format WinSCP).
- Bez sesji oba panele są lokalne.
- Przesyłanie plików i katalogów (Upload/Download, F5) przez kolejkę na osobnym
  połączeniu: okno Copy z `Copy.dfm`, transfer w tle lub z oknem postępu,
  pliki tymczasowe `.filepart`, zachowanie czasu modyfikacji, pytanie
  o nadpisanie, przerwanie, Retry/Skip przy błędach.
- Operacje na plikach w obu panelach, ze skrótami trybu Commander:
  Delete (F8/Del, lokalnie do kosza), Rename w miejscu (F2), Create folder (F7,
  zdalnie z uprawnieniami), Properties (F9: uprawnienia jak w `Rights.dfm`,
  rekurencyjnie, wiele plików naraz, liczenie rozmiaru katalogów).
- Przenoszenie (F6, „Upload/Download and Delete”) i przeciąganie myszą:
  między panelami (kopia, z Shift przeniesienie), w obrębie panelu
  (przeniesienie do katalogu), z menedżera plików na panel zdalny (upload)
  oraz z panelu zdalnego do menedżera plików (pobranie do
  `~/.cache/TuxSCP/drag` albo `DDTemporaryDirectory`, jak WinSCP bez rozszerzenia powłoki).
- Edycja plików (F4) we wbudowanym edytorze z `Editor.dfm` (szukanie, zamiana,
  skok do wiersza, kodowanie, zachowane BOM i CRLF) albo w aplikacji
  skojarzonej (menu „Edit ▾”); pliki z serwera są pobierane do
  `~/.cache/TuxSCP/edit` i odsyłane po każdym zapisie. Shift+F4 – nowy plik.
- Okno Preferences zbudowane w całości z `Preferences.dfm` (wszystkie 24 strony,
  drzewo nawigacji z `Items.NodeData`). Działające strony i opcje:
  - Interfejs: motyw Automatyczny/Jasny/Ciemny (`DarkTheme` jak w WinSCP 6; automatyczny śledzi
    jasny/ciemny tryb systemu na żywo, kolory ciemnego motywu jak DarkOfficeXP w WinSCP);
  - Środowisko: potwierdzenia (także zamknięcie sesji przy wyjściu, okno kopiowania, wznawianie,
    kontynuowanie po błędzie), dźwięk po długiej operacji, miganie na pasku zadań; Okno: ścieżka
    w tytule, zachowanie po zamknięciu ostatniej sesji, przycinanie tytułów kart, cicha utrata
    połączenia; Commander: zamienione panele, profile lokalizacji, kryteria porównania, panel
    lokalny przy przełączaniu kart;
  - Panele: ukryte pliki (też Ctrl+Alt+H), format rozmiarów, sortowanie, cały wiersz, zmiana nazwy,
    akcja podwójnego kliknięcia, własna czcionka, odświeżanie panelu zdalnego co N s, kosz;
    Kolory plików: lista masek z kolorami (okno „Kolor pliku” z `SelectMask.dfm`, paleta jak
    w WinSCP), barwienie obu paneli, zapis `FileColors` w formacie WinSCP;
  - Edytor: lista edytorów (wbudowany, zewnętrzny, aplikacja skojarzona – pierwszy z pasującą maską
    przy F4), okno „Preferencje edytora”; Wewnętrzny: czcionka i kolory, tabulator, zawijanie,
    kodowanie, ostrzeżenie o dużych plikach;
  - Transfer: presety; Przeciągnij i upuść: pobieranie przez katalog tymczasowy z ostrzeżeniem
    o braku miejsca; W tle: transfery w tle, liczba połączeń kolejki, przechowywanie ukończonych,
    bez potwierdzeń, widok kolejki; Wytrwałość: automatyczne ponowne łączenie podczas transferu
    i w bezczynności (z oknem odliczania), limit czasu, `.filepart` i wznawianie;
  - Sieć: zewnętrzny adres IP i zakres portów lokalnych (FTP aktywny); Bezpieczeństwo: hasło główne;
    Dziennik; Polecenia; Języki.
  Opcje bez odpowiednika w Linuksie albo jeszcze nieobsługiwane są widoczne, ale wyszarzone
  (np. rozszerzenie powłoki „fałszywy plik”, integracja z PuTTY, aktualizacje).
- Konfiguracja w `~/.config/TuxSCP/WinSCP.ini` w sekcjach i kluczach WinSCP.
- `tools/gen_form.py` + `DfmForm`: dowolne okno `.dfm` → okno Qt
  (pozycje, kotwice, wyrównania, strony, drzewa, listy).
- Polska wersja językowa z tłumaczenia WinSCP (`upstream/translations/PL.ini`):
  `tools/gen_translation.py` łączy je z angielskimi tekstami z `.dfm`, `.rc`
  i `.pas` w słownik (ok. 3500 par) używany jako zwykły `QTranslator`;
  napisy typowe dla portu są w `mainwindow/res/i18n/pl_extra.json`.
  Język: jak w systemie, zmiana w Preferences > Languages (klucz `LocaleSafe`).
  `tools/check_translation.py` wypisuje nieprzetłumaczone `tr("…")`.
- Skróty trybu Commander z `NonVisual.cpp` (F2–F10, Shift+F5/F6, Alt+F6,
  Ctrl+Alt+F4, Ctrl+O/R/H…) widoczne w menu jak w WinSCP; podmenu „Edytuj”
  z edytorami wykrytymi w systemie (pliki `.desktop`).
- Synchronizacja katalogów (Polecenia > Synchronizuj, Ctrl+S): okna
  z `FullSynchronize.dfm` i `SynchronizeChecklist.dfm`, algorytm przeniesiony
  z `TTerminal::SynchronizeCollect` (tryby Zdalny/Lokalny/Oba, Lustruj pliki,
  Synchronizuj datę modyfikacji, kryteria czasu i rozmiaru, usuwanie,
  tylko istniejące/zaznaczone, suma kontrolna przez SFTP/SCP, ustawienia transferu), lista kontrolna
  z odwracaniem kierunku, „Przenieś” (przeniesienie pliku/katalogu zamiast wysłania i usunięcia),
  „Znajdź kandydata do przeniesienia”, obliczanie rozmiaru katalogów i polecenia własne porównujące
  plik lokalny ze zdalnym (`!^!`). Synchronizacja dwóch katalogów lokalnych (karta lokalna, Lewy/Prawy).
  Porównaj katalogi zaznacza różnice w obu panelach.
- Utrzymuj aktualny katalog zdalny (Ctrl+U): okno z `Synchronize.dfm`,
  obserwowanie katalogu lokalnego (także nowych podkatalogów) i wysyłanie
  zmian/usuwanie na serwerze jak `TSynchronizeController`, dziennik zdarzeń, ustawienia transferu,
  „Synchronizuj przy starcie” (także pytanie), „Kontynuuj mimo błędów”, zapamiętywanie opcji.
- Właściwości plików na SFTP i SCP: zmiana właściciela i grupy (także rekurencyjnie; SCP – `chown`/`chgrp`,
  SFTP – uid/gid, nazwy znane z listingów albo liczby), lista grup z polecenia `groups` („Wyszukaj grupy
  użytkownika”). SCP bez `ls --full-time` (busybox, BSD): zwykły format `ls` z dokładnością do minuty/dnia.
- Protokoły za wspólnym interfejsem `RemoteBackend` (jak `TCustomFileSystem`):
  SFTP (libssh, potok żądań), SCP (stała sesja powłoki ze znacznikiem końca
  polecenia jak `TSCPFileSystem`, `ls`/`stat`/`mv`/`chmod`/`touch`, przesyłanie
  protokołem scp), FTP/FTPS (libcurl: MLSD albo LIST z dokładnością czasu
  do minuty/dnia, MDTM, MFMT, SITE CHMOD; wymaga `libcurl-devel`), WebDAV/WebDAVS
  (libcurl: PROPFIND, PUT z nagłówkiem `X-OC-Mtime`, MOVE, MKCOL; adresy `dav://`, `davs://`),
  Amazon S3 i zgodne (libcurl z podpisem AWS SigV4: kubełki, ListObjectsV2 z ogranicznikiem,
  katalogi jako puste obiekty `katalog/`, czas w `x-amz-meta-mtime`, zmiana nazwy przez kopię;
  adresy `s3://` i `s3plain://`). `TUXSCP_HTTP_DEBUG=1` wypisuje żądania HTTP.
- Logowanie i sesje: klucze PuTTY `.ppk` (wersje 2 i 3, z hasłem – Argon2/AES z OpenSSL), konwersja
  kluczy `.ppk` ↔ OpenSSH (Zaawansowane > Uwierzytelnianie > Narzędzia, z tym samym hasłem; zapis `.ppk` w
  wersji 3 jak PuTTYgen) i uruchomienie PuTTYgen, jeśli jest zainstalowany,
  zapamiętywanie certyfikatów TLS w `[FtpsCertificates]`/`[HttpsCertificates]` z przypięciem klucza
  serwera, okno Zaawansowane ustawienia witryny z `SiteAdvanced.dfm` (wszystkie klucze WinSCP.ini są
  zachowywane; działają: pośrednik SOCKS4/5, HTTP i polecenie lokalne, IPv4/IPv6, limit czasu,
  kompresja, kolejność szyfrów i wymiany kluczy, opcje uwierzytelniania, własny serwer SFTP, FTP
  aktywny/konto/MLSD, zakres TLS i certyfikat klienta, opcje S3; pozostałe pola są wyszarzone),
  import stron z PuTTY, FileZilli, OpenSSH (`~/.ssh/config` z `Include`), innego WinSCP.ini i known_hosts.
- Hasła stron zapisywane w WinSCP.ini w formacie WinSCP (zaciemnione albo – z hasłem głównym –
  AES-256), okno „Zapisz sesję jako stronę”, hasło główne w Preferencjach > Bezpieczeństwo.
  Tunel SSH (strona Tunel): sesja do serwera pośredniego i kanał direct-tcpip, bez lokalnego portu.
- Ustawienia transferu jak w WinSCP: okno „Ustawienia transferu” (z `CopyParams.dfm`), presety
  (Preferencje > Transfer, lista na pasku narzędzi, menu w oknie kopiowania), zapis w
  `[Configuration\Interface\CopyParam]`. Działają: tryb tekstowy/binarny/automatyczny (końce linii
  według EOLType strony, BOM, Ctrl-Z), maska plików (włączanie `|` wykluczanie, katalogi, rozmiar,
  czas), wykluczanie ukrytych plików i pustych katalogów, wielkość liter nazw, uprawnienia przy
  wysyłaniu, czas plików i katalogów, tylko nowsze pliki, limit prędkości, wznawianie
  przerwanych transferów (`.filepart`; SFTP i FTP w obie strony, WebDAV i S3 przy pobieraniu),
  wysyłanie wieloczęściowe S3 (pliki > 64 MB w częściach, co pozwala przekroczyć limit 5 GB pojedynczego PUT).
- Dziennik sesji i dziennik XML w formatach WinSCP (Preferencje > Dziennik, `[Configuration\Logging]`):
  poziomy Ograniczony/Normalny/Debug 1/Debug 2, wzorce nazw (`!S`, `!@`, `!Y`, `!M`, `!D`, `!T`, `!P`),
  dopisywanie albo nadpisywanie, rotacja i limit liczby plików, maskowanie haseł. Zapisuje przebieg
  połączenia SSH (wersje, wymiana kluczy, szyfry, odcisk klucza, uwierzytelnianie; na Debug także
  libssh), polecenia SCP, polecenia i odpowiedzi FTP, żądania HTTP (WebDAV, S3), operacje i transfery;
  połączenie kolejki z przedrostkiem `[Background 1]`. Jak współczesny WinSCP – bez okna dziennika.
- Zakładki katalogów: „Otwórz katalog/zakładkę” (Ctrl+O) i „Profile lokalizacji” (przełączane jak w
  WinSCP, `UseLocationProfiles`), Ctrl+B dodaje bieżący katalog; zakładki strony i wspólne, foldery
  profili, zapis w `[Configuration\Bookmarks\Local|Remote\<użytkownik@host>]` jak w WinSCP.ini.
- Wyszukiwanie plików (Alt+F7, okno „Znajdź”): rekurencyjnie w wątku połączenia, maski jak w WinSCP
  (katalogi `/`, wykluczanie, rozmiar, czas), wykrywanie pętli dowiązań, przerywanie; z wyników:
  Fokus, Edytuj, Pobierz, Usuń, Kopiuj wyniki.
- Okno „Edytuj maskę plików” (maski plików i katalogów, „Wszystkie (nie rekursywnie)”) w ustawieniach
  transferu i w wyszukiwaniu; rozwijana ramka uprawnień przy „Ustaw prawa dostępu” z „Nadaj X katalogom”.
- Konsola „Otwórz terminal” (Ctrl+Shift+T, `Console.dfm`): polecenia w sesji SFTP/SCP (powłoka w osobnym
  kanale tej samej sesji SSH; `cd` zmienia katalog panelu po zamknięciu) i polecenia surowe FTP.
- Polecenia własne jak w WinSCP: Preferencje > Polecenia, okno „Dodaj/Edytuj polecenie własne”
  (`CustomCommand.dfm`), menu Pliki > Własne polecenia plików i Polecenia > Własne polecenia, „Wpisz...”
  (ad hoc), „Ostatnie”, skróty klawiszowe; wzorce `!`, `!&`, `!/`, `!@`, `!U`, `!P`, `!#`, `!N`, `!S`, `!E`,
  `!K`, `!?pytanie?domyślna!`, `` !`polecenie` ``, `!^!`, `!\`; polecenia zdalne na plikach, liście plików
  i rekurencyjnie, lokalne na plikach lokalnych, zdalnych (pobranych do katalogu tymczasowego) albo
  na nazwach zdalnych; wynik w terminalu albo w schowku; zapis w `[Configuration\Interface\CustomCommands]`.
- SCP: własna implementacja protokołu scp (zamiast `ssh_scp` z libssh) – potwierdzenia czytane po
  każdym pliku, pobieranie wielu plików jednym `scp -f`; polecenie powłoki ze strony SCP/Powłoka
  (np. `sudo su -`) obsługuje polecenia, konsolę i przesyłanie (jak w WinSCP), czyszczenie aliasów
  i zmiennych narodowych.
- Automatyczny wybór presetu ustawień transferu według reguł (host, użytkownik, katalog zdalny
  i lokalny) z komunikatem jak w WinSCP; bez pasującej reguły powrót do presetu wybranego ręcznie.
- Kolor strony (przycisk „Kolor” w ustawieniach strony: paleta WinSCP, „Więcej kolorów...”): ikona karty
  sesji i tło obu paneli; skrót na pulpicie do strony (Zarządzaj > Ikona na pulpicie, plik `.desktop`);
  otwieranie zapisanej strony z wiersza poleceń (`tuxscp "Folder/Strona"`).
- Synchronizacja według sumy kontrolnej (SHA-256, SFTP i SCP przez `sha256sum` w powłoce).
- Skróty klawiszowe zakładek wspólnych (przycisk „Skrót...”, Ctrl+0..9 i Ctrl+Shift+Alt+A..Z).
- Strona SCP/Powłoka: także zmienna kodu powrotu, polecenie listy i ignorowanie ostrzeżeń `ls`.
- Tryb skryptowy i konsolowy jak `winscp.com` (bez okien, także bez serwera graficznego):
  `tuxscp /script=plik [/parameter // arg1 …]`, `tuxscp /command "open …" "get …" "exit"`,
  `tuxscp /console`, `/log=`, `/loglevel=`, `/xmllog=`. Polecenia WinSCP: `open` (adres albo zapisana
  strona, `-hostkey`, `-privatekey`, `-password`, `-passive`, `-timeout`, `-rawsettings`, `-explicit`,
  `-implicit`, `-certificate`), `close`, `session`, `exit`, `pwd`, `cd`, `ls`, `lpwd`, `lcd`, `lls`,
  `get`/`put` (maski, nazwa docelowa i maska operacji, `-delete`, `-transfer`, `-filemask`, `-neweronly`,
  `-latest`, `-preservetime`, `-permissions`, `-speed`, `-resume`, `-append` w SFTP), `rm`, `rmdir`, `mkdir`, `mv`, `cp`,
  `chmod`, `ln`, `stat`, `checksum`, `call`/`!`, `synchronize` (`-preview`, `-delete`, `-mirror`,
  `-criteria`, `-filemask`), `keepuptodate` (obserwacja katalogu lokalnego z podkatalogami przez inotify,
  `-delete`, `-filemask`; Ctrl-C kończy skrypt jak w WinSCP), `option` (`batch`, `confirm`, `echo`, `transfer`, `failonnomatch`), `echo`, `help`
  (opisy z WinSCP), `%1%` i `%TIMESTAMP#…%`; w skrypcie `batch abort` i `confirm off`, potem
  interaktywnie (pytania z przyciskami jak w WinSCP, np. „(T)ak, (N)ie, (A)nuluj”), kod wyjścia 1 przy błędzie.
- Wiele sesji w kartach jak w WinSCP: każda karta ma własne połączenie, kolejkę i katalogi paneli;
  „Nowa karta” (okno logowania), zamykanie kart (×, Ctrl+Shift+D), „Duplikuj kartę”, Ctrl+Tab /
  Ctrl+Shift+Tab; utrata połączenia zamyka tylko tę kartę; edytowane pliki odsyłane do swojej sesji.
- Menu Zaznacz jak w WinSCP: zaznacz/odznacz (Ins), zaznacz/odznacz pliki maską (Num+/Num−, okno maski
  z „Zastosuj dla katalogów” i „Wyczyść”), zaznacz wszystko, odwróć (Num*), wyczyść, odnów zaznaczenie
  sprzed ostatniej operacji (Ctrl+Shift+S), pliki z tym samym rozszerzeniem (Alt+Num+/Alt+Num−).
  Filtr panelu (Lokalny/Zdalny > Filtr..., Ctrl+Alt+F): maska dopisana do ścieżki nad panelem
  (kliknięcie otwiera filtr), „N odfiltrowanych” w pasku stanu.
- Panel kolejki jak w WinSCP: wykonaj teraz (dodatkowe połączenie), wstrzymaj/wznów (także
  wszystkie), anuluj, w górę/w dół, usuń zakończone, limit prędkości elementu w trakcie, wyłączenie
  przetwarzania, akcja po opróżnieniu (rozłącz, uśpij, wyłącz komputer), menu kontekstowe, opcje widoku.
- Okna: Informacje o serwerze/protokole (szyfry, odciski klucza hosta i certyfikatu, możliwości,
  wolne miejsce), O programie z licencją, Generuj adres URL/kod sesji (URL, plik skryptu, skrypt powłoki,
  wiersz poleceń), dowiązania symboliczne i twarde (Alt+F6), przestrzenie robocze (zapis i otwieranie).
- Polecenia: kopiuj/wklej pliki przez schowek, ścieżka i lista plików do schowka, oblicz rozmiary
  katalogów, zmiana nazwy i kolor karty, otwarte karty, połącz ponownie, synchronizuj przeglądanie,
  otwórz w kliencie SSH (ssh w emulatorze terminala), pomoc i strony WinSCP.
- Kolumny paneli: wszystkie kolumny WinSCP, sortowanie z menu i paska, pokaż/ukryj kolumny, menu nagłówka;
  układ zapisywany w `DirViewParams` w formacie WinSCP.
- Paski narzędzi: pokaż/ukryj (także pasek klawiszy skrótu), paski stanu, pasek kart, blokada,
  rozmiar ikon 16/24/32, etykiety tekstowe; menu kontekstowe pasków.
- Kopiowanie i przenoszenie między panelami lokalnymi (okno z `CopyLocal.dfm`, w osobnym wątku, z prawami,
  czasami, dowiązaniami i pytaniem o nadpisanie) oraz karty lokalne z dwoma panelami lokalnymi.
- Duplikowanie (Shift+F5) i przenoszenie (Shift+F6) na serwerze: okno z `RemoteTransfer.dfm` z wyborem sesji
  docelowej; SFTP i SCP przez `cp`, WebDAV przez COPY, S3 przez kopię obiektów, FTP i inne sesje przez lokalną
  kopię tymczasową; wklejanie plików zdalnych do panelu zdalnego.
- Komunikaty jak w `MessageDlg` WinSCP: nagłówek większą niebieską czcionką, ikona na jasnym tle, szczegóły
  z serwera w polu pod treścią, przyciski w kolejności WinSCP (Tak, Nie, OK, Anuluj, Tak dla wszystkich, …,
  Pomiń wszystkie), „Nie pytaj mnie więcej”, odliczanie na przycisku (np. Połącz ponownie) i Ctrl+C kopiujące
  treść okna. Dotyczy to pytań o klucz hosta, certyfikat, wznowienie, nadpisanie i błędy transferu.
- Okno łączenia z `Authenticate.dfm`: animacja i dziennik postępu, pytanie o nazwę użytkownika/hasło w tym
  samym oknie („Zapamiętaj hasło dla tej sesji” – hasło trafia do kolejki i ponownego łączenia), baner serwera
  SSH z „Nie pokazuj więcej tego bannera” (skrót w `Configuration\Banners`); zamknięcie okna przerywa łączenie.
- Instalacja klucza publicznego na serwerze (Sesja > Zainstaluj klucz publiczny oraz Zaawansowane ustawienia
  strony > Uwierzytelnianie > Narzędzia, przez tymczasowe połączenie): klucz `.ppk`, `.pub` albo niezaszyfrowany
  klucz OpenSSH, katalog `~/.ssh` z prawami 700, dopisanie linii do `authorized_keys` tylko gdy jej brak, nowy plik
  z prawami 600, ostrzeżenie o złych uprawnieniach i pytanie przy serwerze innym niż OpenSSH. „Wyświetl klucz
  publiczny” pokazuje linię do wklejenia z przyciskiem „Kopiuj klucz”.
- Wygasłe hasło: keyboard-interactive jest próbowane przed metodą „password” (kolejność PuTTY/WinSCP), więc
  PAM może poprosić o zmianę hasła; pytania serwera w oknie łączenia z instrukcją nad polem (sprawdzone na
  OpenSSH z kontem z `chage -d 0`).
  „Zmień hasło” jest wyłączone jak w WinSCP dla OpenSSH i ProFTPD (żądanie zmiany hasła SSH nie jest obsługiwane
  przez libssh).
- Drzewo katalogów nad listą każdego panelu (Lokalny/Zdalny > Drzewo, Ctrl+Alt+T w panelu): gałęzie czytane przy
  rozwinięciu, kliknięcie przechodzi do katalogu, wysokość i widoczność w `DriveView`/`DriveViewHeight` jak w WinSCP.
- Wiersz poleceń pod panelami (Widok > Wiersz poleceń, Ctrl+Shift+M): na panelu zdalnym polecenie w konsoli,
  na lokalnym w powłoce w katalogu panelu („Polecenie $” / „Polecenie >”), osobna historia poleceń zdalnych
  i lokalnych (`Configuration\History`), Ctrl+Enter wstawia nazwy zaznaczonych plików.
- Interfejs Explorer (Preferencje > Interfejs, przełączany od razu jak w WinSCP – sesje i karty zostają): menu
  i paski z `ScpExplorer.dfm`, pasek adresu, jeden panel zdalny z drzewem po lewej; widoczność pasków zapisywana
  osobno dla Commandera i Explorera.
- Widoki listy (Lokalny/Zdalny > Widok, w Explorerze także przycisk cyklu): ikony, małe ikony, lista, szczegóły
  i miniatury obrazów (lokalnie w tle, zdalnie pobierane pliki graficzne do 50 MB, bez blokowania nawigacji);
  ścieżka z drugiego panelu w trybie dwóch paneli lokalnych.
- Pasek poleceń własnych (Widok > Paski narzędzi), lista plików pod kolejką (Widok > Kolejka > Lista plików),
  blokowanie plików na serwerach WebDAV (Pliki > Blokowanie; tokeny współdzielone z połączeniami kolejki).
- Preferencje > Miejsce zapisu: katalog tymczasowy systemowy albo własny, katalogi `scpXXXXX` z nazwą sesji
  i ścieżką zdalną, tryb deterministyczny, czyszczenie pozostawionych katalogów przy starcie (z pytaniem).
- Okno logowania > Narzędzia: eksport/kopia i import/przywracanie konfiguracji, czyszczenie danych programu,
  O programie.
- Rozszerzenia w formacie WinSCP (`*.WinSCPextension.*`): wszystkie dyrektywy, okno opcji (`-run` przed
  wykonaniem, `-config` w Preferencjach > Polecenia > Konfiguruj), skróty, menu i pasek poleceń własnych;
  dodawanie z pliku i usuwanie w Preferencjach. Dołączone przykłady: „Weryfikuj sumę kontrolną” i „Spakuj
  i pobierz” (opis niżej, w części „Rozszerzenia”).
- Preferencje bez wyszarzonych opcji: podsumowanie synchronizacji, potwierdzanie przeciągania i wyjścia po
  zakończeniu, pytanie o osobną sesję powłoki, powiadomienia pulpitu (zamiast dymków zasobnika), stan paneli
  przy przełączaniu kart, wyszukiwanie przyrostowe (początek / dowolna część nazwy / wszystkie kolumny),
  zaznaczanie w stylu Nortona lub Explorera, drzewo po lewej w Commanderze, skróty klawiszowe Explorera,
  skrócony adres w Explorerze, sprawdzanie zmian pliku na serwerze przed zapisem z edytora, kolejka wyłączona
  przy starcie, minimalizacja do zasobnika (gdy środowisko go ma), sesje z zewnątrz w działającym oknie,
  automatyczny zapis przestrzeni roboczej, „Otwórz w PuTTY” (natywny PuTTY z parametrami sesji jak w WinSCP,
  gdy jest zainstalowany – opcjonalnie z hasłem `-pw`; bez PuTTY terminal z `ssh`, albo własne polecenie
  z wzorcami), podpowiedź FTP przy
  odrzuconym SFTP, pytania transferów w tle bez wyskakiwania (pozycja kolejki „Żądanie/Błąd/Monit”, „Pokaż
  pytanie” albo dwuklik; powiadomienie, gdy kolejki nie widać), przestrzeń robocza łącząca tylko pierwszą
  sesję (pozostałe karty po przełączeniu) albo wszystkie, ukrywanie katalogów bez dostępu, własny plik INI, Integracja (ikona na pulpicie, obsługa
  adresów `sftp://` itd. przez `xdg-mime`, `~/.local/bin/tuxscp`). Opcje bez odpowiednika na Linuksie
  (rejestr, „Wyślij do”, klucz rejestru PuTTY, Pageant, urzędy certyfikacji hostów) są wyłączone
  z wyjaśnieniem w podpowiedzi; strona Aktualizacje jest ukryta.
- Transfery równoległe jak w WinSCP (`TParallelOperation`), dla transferów w tle: pliki jednej pozycji kolejki
  (np. katalogu) rozdzielane na kilka połączeń do limitu „Maksymalna liczba transferów” (SFTP, FTP, WebDAV,
  S3; nie SCP) – najpierw katalogi, potem wspólna lista plików, wspólne „Tak/Nie na wszystkie”, połączenia
  pomocnicze ustępują innym czekającym pozycjom; duży pojedynczy plik powyżej progu pobierany przez SFTP
  w częściach (każda innym połączeniem) i łączony lokalnie.
- Zawieszone połączenie SSH (SFTP/SCP) w trakcie transferu: po „Limicie czasu” strony bez danych pytanie
  „Host nie komunikuje już od N sekund. Zaczekać?” jak w WinSCP; z „Auto. połącz sesję, jeśli się zawiesi”
  po zadanym czasie samo „Przerwij” – martwe połączenie jest zrywane, a automatyczne ponowne połączenie
  wznawia transfer (`.filepart`).
- Do zrobienia: docelowo przeniesiony rdzeń WinSCP. Ograniczenia libssh (do czasu rdzenia WinSCP/PuTTY):
  „Zmień hasło” (Sesja) jest wyłączone jak w WinSCP dla OpenSSH/ProFTPD, bo libssh nie wysyła żądania zmiany
  hasła – wygasłe hasło zmienia się przy logowaniu; zaufane urzędy certyfikacji kluczy hosta (SSH host CA) są
  wyłączone, bo libssh 0.11/0.12 nie negocjuje algorytmów `*-cert-v01@openssh.com` (serwer testowy z
  certyfikatem hosta: `testenv/vm-setup-hostca.sh`).

## Rozszerzenia

TuxSCP wczytuje rozszerzenia w formacie WinSCP z dwóch katalogów:
`/usr/share/tuxscp/extensions` (dołączone do programu) i `~/.config/TuxSCP/Extensions` (własne;
tam trafiają też rozszerzenia dodane w Preferencjach > Polecenia > Dodaj > Dodaj rozszerzenie).

Rozszerzenie to dowolny skrypt o nazwie `Nazwa.WinSCPextension.<rozszerzenie>` z nagłówkiem w komentarzach,
np.:

```bash
#!/bin/bash
# @name &Moje rozszerzenie...
# @command bash "%EXTENSION_PATH%" "%WINSCP_PATH%" "!E" "!K" "!/" "!\" "%Tryb%" !&
# @description Co robi rozszerzenie
# @flag RemoteFiles
# @flag ShowResults
# @option Tryb -run dropdownlist "&Tryb:" szybki szybki=Szybki dokladny=Dokładny
```

Polecenie wykonuje się lokalnie (domyślne `@side Local`); z `@flag RemoteFiles` działa na plikach
zaznaczonych w panelu zdalnym. Wzorce jak w poleceniach własnych WinSCP: `!E` – adres bieżącej sesji
z hasłem, `!K` – plik klucza, `!/` – katalog zdalny, `!\` – katalog lokalny, `!&` – lista plików
(pełne ścieżki zdalne). `%WINSCP_PATH%` to program TuxSCP (w AppImage – plik AppImage).

**Przerabianie rozszerzenia z WinSCP dla Windows.** Oficjalne rozszerzenia to skrypty PowerShell, które
ładują `WinSCPnet.dll` i łączą się przez `WinSCP.exe` – na Linuksie nie zadziałają. Nagłówek (dyrektywy
`@…`) zostaje bez zmian; zmienia się ciało skryptu: zamiast obiektów .NET (`Session.Open`,
`Session.GetFiles`, `Session.CalculateFileChecksum` …) wywołuje się tryb skryptowy TuxSCP, zgodny
z `winscp.com`:

```bash
"$TUXSCP" /command "open \"$SESSION\" -privatekey=\"$KEY\"" "cd /katalog" "get plik.txt" "exit"
```

Przykłady w `mainwindow/extensions/` (instalowane do `/usr/share/tuxscp/extensions`):
„Weryfikuj sumę kontrolną” (SHA-256 pliku zdalnego i lokalnego, polecenie `checksum`) oraz „Spakuj
i pobierz” (archiwum `tar.gz` na serwerze przez `call`, pobranie, opcjonalnie rozpakowanie i usunięcie).

## Instalacja

Paczka RPM dla Fedory (zależności – Qt 6, libssh, libcurl, OpenSSL, `adwaita-icon-theme-legacy`,
`liberation-sans-fonts`, `qt6-qtsvg` – dopisuje rpmbuild):

```bash
cmake -S mainwindow -B mainwindow/build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build mainwindow/build-release
(cd mainwindow/build-release && cpack)
sudo dnf install ./mainwindow/build-release/tuxscp-0.1.0-1.fc45.x86_64.rpm
```

Bez paczki (np. do katalogu domowego): `cmake --install mainwindow/build-release --prefix ~/.local`.

Paczki `.deb` i AppImage budowane w kontenerze Debian 13 (podman; obraz z
`packaging/container/Containerfile.debian`), wynik w `mainwindow/packaging/dist/`:

```bash
LINUXDEPLOY_DIR=~/narzedzia/linuxdeploy mainwindow/packaging/build-packages.sh
```

`LINUXDEPLOY_DIR` to katalog z `linuxdeploy-x86_64.AppImage` i `linuxdeploy-plugin-qt-x86_64.AppImage`
(https://github.com/linuxdeploy). AppImage zawiera Qt (także wtyczkę `offscreen` dla trybu skryptowego),
libssh, libcurl, ikony AdwaitaLegacy i czcionkę Liberation Sans; z systemu bierze tylko biblioteki
każdego pulpitu (X11/Wayland, GL, fontconfig, freetype, harfbuzz). Działa na systemach z glibc ≥ 2.39
(Ubuntu 24.04, Debian 13, Fedora 40 i nowsze).
Instalowane są: program `tuxscp`, wpis w menu (`tuxscp.desktop`, także obsługa adresów `sftp://`,
`scp://`, `ftp://`, `ftps://`, `ftpes://`, `dav://`, `davs://`, `s3://`), własna ikona
(`packaging/tuxscp.svg` – ikony WinSCP nie są na licencji GPL) i metadane AppStream.

Test konfiguracji (bez serwera; nie rusza prawdziwych ustawień):

```bash
XDG_CONFIG_HOME=$(mktemp -d) ./mainwindow/build/config_test
```

Test integracyjny przesyłania (na serwerze z `testenv/vm-setup.sh`):

```bash
cmake --build mainwindow/build --target transfer_test
QT_QPA_PLATFORM=offscreen ./mainwindow/build/transfer_test sftp://test@SERWER /home/test/dane ~/.ssh/linuxscp_test_ed25519
```

Dla WebDAV ścieżki ssh w teście są liczone względem katalogu serwera (`REMOTE_FS_ROOT`):

```bash
QT_QPA_PLATFORM=offscreen REMOTE_FS_ROOT=/home/test/dav ./mainwindow/build/transfer_test dav://test:HASŁO@SERWER:8080 /dane ~/.ssh/linuxscp_test_ed25519
SSH_USER=test QT_QPA_PLATFORM=offscreen REMOTE_FS_ROOT=/home/test/s3 ./mainwindow/build/transfer_test s3plain://KLUCZ:SEKRET@SERWER:9000 /testbucket/dane ~/.ssh/linuxscp_test_ed25519
```

Testy bez serwera dla importu stron i klucze `.ppk` (klucze z puttygen na serwerze testowym):

```bash
./mainwindow/build/import_test mainwindow/tests/import
HOME=$(mktemp -d) SSH_AUTH_SOCK= ./mainwindow/build/ppk_test test@SERWER KATALOG_Z_PPK PLIK_Z_HASŁEM
```

Pomiar wielu małych plików (katalog `duzo_plikow`, 2000 plików w obie strony): `SMALL_FILES=1`.

Pełna regresja (wszystkie protokoły i tryb skryptowy; hasła testowe z plików w `CREDS`):

```bash
HOST=SERWER KEY=~/.ssh/klucz_testowy CREDS=~/.config/tuxscp-test mainwindow/tests/regression.sh
```

Test trybu skryptowego (na tym samym serwerze):

```bash
mainwindow/tests/script_test.sh $PWD/mainwindow/build/tuxscp test@SERWER ~/.ssh/linuxscp_test_ed25519
```

Ustawienia zaawansowane w teście przesyłania: `SESSION_OPTIONS="ProxyMethod=2;ProxyHost=…;ProxyPort=…"`
(klucze jak w WinSCP.ini), pośrednik HTTP na serwerze testowym: `testenv/vm-setup-proxy.sh`.

Uruchomienie z adresem sesji (jak w WinSCP):

```bash
./mainwindow/build/tuxscp sftp://test@SERWER/home/test/dane -privatekey=~/.ssh/linuxscp_test_ed25519
```

## Licencja

TuxSCP jest na licencji GNU GPL v3 (zob. [LICENSE](LICENSE)), tak jak WinSCP, na którego kodzie się opiera
(układy okien, teksty i tłumaczenie polskie pochodzą z WinSCP). „WinSCP” jest nazwą projektu WinSCP;
TuxSCP nie jest z nim powiązany.

- Ikony TuxSCP (`mainwindow/res/icons/TuxSCP`, `art/`) i logo zostały przygotowane dla tego projektu
  i są udostępniane na tej samej licencji GPL v3.
- AppImage zawiera ikony AdwaitaLegacy (projekt GNOME, CC BY-SA 3.0 / LGPL v3) jako zapasowy motyw
  i czcionkę Liberation Sans (SIL Open Font License 1.1) oraz biblioteki Qt 6 (LGPL v3), libssh (LGPL v2.1),
  libcurl (licencja curl) i OpenSSL (Apache 2.0) – każda na własnej licencji.
