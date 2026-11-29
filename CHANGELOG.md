# Zmiany

## 0.1.2

- Start programu: pytanie o usunięcie starych folderów tymczasowych i okno logowania nie otwierają się
  już jedno w drugim – wcześniej oba się blokowały i program wyglądał na zawieszony.

## 0.1.1

- **Języki:** wszystkie tłumaczenia WinSCP (51 języków oprócz angielskiego), wybór według języka systemu
  albo w Preferencjach; tłumaczenia Qt dla okien standardowych, układ od prawej do lewej dla arabskiego,
  hebrajskiego i perskiego.
- Układ kolumn paneli: zapisany układ (kolejność, szerokości, widoczność) nie jest już nadpisywany
  domyślnym przy starcie, połączeniu i sortowaniu; jak w WinSCP pokazana kolumna trafia na koniec,
  a ukryta na początek (wcześniej np. „Typ” i „Cel skrótu” pojawiały się przed „Nazwą”).
- Poprawione tłumaczenie menu „Lokalny/Zdalny” w językach, w których ten sam tekst ma inne znaczenie
  w oknie synchronizacji (np. japoński).

## 0.1.0 – pierwsze wydanie

Natywny port WinSCP na Linuksa (Qt 6), z wyglądem i zachowaniem jak w WinSCP.

- **Protokoły:** SFTP, SCP, FTP/FTPS (jawny i niejawny TLS), WebDAV/WebDAVS, Amazon S3 i zgodne.
- **Interfejs:** Commander (dwa panele) i Explorer, karty sesji, karty z dwoma panelami lokalnymi,
  drzewo katalogów, widoki z miniaturami, menu kontekstowe, paski narzędzi, przestrzenie robocze.
- **Logowanie:** okno logowania z zapisanymi stronami (format `WinSCP.ini`), import stron z WinSCP,
  PuTTY, FileZilli i OpenSSH, klucze `.ppk` (v2/v3) i OpenSSH, konwersja `.ppk` ↔ OpenSSH,
  hasło główne, pośrednicy (SOCKS, HTTP, polecenie lokalne), tunel SSH.
- **Transfery:** kolejka w tle, transfery równoległe (wiele połączeń na pozycję, duże pliki w częściach),
  wznawianie (`.filepart`), ustawienia transferu i presety, maski plików, automatyczne ponowne łączenie
  i wykrywanie zawieszonego połączenia.
- **Synchronizacja:** pełna (z listą kontrolną, przenoszeniem, sumą kontrolną), także dwóch katalogów
  lokalnych; utrzymywanie katalogu zdalnego na bieżąco; porównywanie katalogów.
- **Edycja:** edytor wbudowany i zewnętrzne (wykrywane w systemie), odsyłanie zmian na serwer.
- **Tryb skryptowy i konsolowy** zgodny z `winscp.com` (`/script`, `/command`, `/console`, `keepuptodate`).
- **Rozszerzenia** w formacie WinSCP, polecenia własne, „Otwórz w PuTTY” (PuTTY albo terminal z `ssh`).
- **Integracja z pulpitem:** obsługa adresów `sftp://`, `ftp://` itd., ikona na pulpicie, powiadomienia,
  zasobnik systemowy.
- **Języki:** angielski i polski (tłumaczenie WinSCP).

Znane ograniczenia (biblioteka libssh): „Zmień hasło” w menu Sesja jest wyłączone (wygasłe hasło zmienia
się przy logowaniu) i nie ma obsługi urzędów certyfikacji kluczy hosta (SSH host CA).
