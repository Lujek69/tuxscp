# Ocena portu WinSCP na Linuksa

Źródło: `upstream/` – shallow clone https://github.com/winscp/winscp
(commit `7e4a66e4`, 2026-11-20). Licencja: GPL v3 (`upstream/license.txt`),
ikony wyłączone z GPL, `dotnet/` na MPL 2.0.

## Rozmiar kodu (linie .c/.cpp/.h/.pas/.cs)

| Katalog | Linie | Do portu? |
|---|---:|---|
| source/core | 76 563 | **tak** – serce (SFTP/SCP/FTP/WebDAV/S3, sesje, kolejka) |
| source/putty | 82 829 | tak – PuTTY ma natywny backend unix (podmienić `windows/`) |
| source/filezilla | 19 446 | trudne – MFC (`afx.h`, `CString`, `CAsyncSocket`), okna i komunikaty Windows |
| source/forms | 55 370 | **nie** – GUI VCL, do napisania od nowa (np. Qt 6) |
| source/packages, components | ~125 000 | nie – komponenty VCL |
| source/windows | 32 637 | częściowo – konfiguracja, integracja z systemem |
| source/console | 1 178 | tak – mały interfejs tekstowy |
| libs/openssl, expat, neon, libs3 | — | użyć systemowych pakietów z Fedory |

## Zależności `source/core` od C++Builder/VCL

- Rozszerzenia kompilatora Borland: `__fastcall` ×5273, `__property` ×613, `__closure` ×45
  → GCC/Clang ich nie znają; `__fastcall` łatwo usunąć makrem, `__property`
  i `__closure` wymagają emulacji (szablony + `std::function`).
- Typy RTL/VCL: `UnicodeString` ×6249, `Exception` ×955, `TStrings`/`TStringList` ×688,
  `TDateTime` ×266 → potrzebna warstwa zgodności.
- WinAPI: rejestr/`HKEY` ×218, gniazda WSA ×60, `HANDLE` ×77,
  sekcje krytyczne ×48, operacje na plikach ~50.
- Biblioteki Delphi RTL: `System.JSON`, `XMLDoc`, `Soap.EncdDecd`, `System.IOUtils`.

## Najważniejsze odkrycie: Far-NetBox

https://github.com/michaellukashov/Far-NetBox (aktywny, ostatni push 2026-07)
to wtyczka do Far Managera zbudowana na **rdzeniu WinSCP kompilowanym MSVC + CMake,
bez C++Buildera**. Jej `src/base/` to gotowa reimplementacja VCL/RTL:
`UnicodeString`, `Classes` (TStrings, TObject…), `Sysutils`, `Property.hpp`
(emulacja `__property`), `System.IOUtils`, `System.SyncObjs`, `Registry`, `XMLDoc`, `System.JSON`.

Wciąż jest tylko na Windows (WinAPI), ale usuwa największą barierę – kompilator Borlanda.
Przeniesienie tej warstwy z MSVC na GCC/Clang + POSIX jest znacznie mniejszym zadaniem
niż pisanie jej od zera.

⚠️ GitHub pokazuje licencję NetBox jako GPL-2.0. Przed użyciem trzeba sprawdzić, czy
to „GPL-2.0 or later” (wtedy zgodna z GPL v3 WinSCP), czy „only”.

## Proponowany plan

1. Sklonować Far-NetBox i porównać jego `src/core` z `upstream/source/core`
   (jak duży jest dryf względem aktualnego WinSCP).
2. Zbudować sam rdzeń (`base` + `core` + PuTTY unix) na Linuksie z CMake + Clang;
   rejestr zastąpić plikiem INI (WinSCP już obsługuje `WinSCP.ini`), WSA → POSIX sockets,
   OpenSSL/expat/neon z systemu.
3. FTP: na start pominąć kod FileZilli (MFC) – SFTP/SCP przez PuTTY.
   Później przenieść albo zastąpić FTP np. libcurl.
4. Konsolowy `winscp` CLI na Linuksie jako pierwszy działający kamień milowy (skrypty WinSCP).
5. GUI w Qt 6 (dwa panele, menedżer sesji, kolejka), z nową nazwą i własnymi ikonami.
