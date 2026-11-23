# LinuxSCP (nazwa robocza)

Natywny port WinSCP na Linuksa w Qt 6. Celem jest wygląd i zachowanie
praktycznie identyczne z WinSCP.

Projekt jest oparty na kodzie [WinSCP](https://winscp.net/) (GPL v3).
Nie jest oficjalnym produktem WinSCP. Ikony WinSCP nie są objęte GPL,
więc ich nie używamy (zamiast nich jest motyw AdwaitaLegacy).

## Struktura

| Katalog | Zawartość |
|---|---|
| `upstream/` | submoduł z oryginalnym kodem WinSCP (źródło układów `.dfm` i logiki) |
| `tools/` | `dfm.py` – parser plików `.dfm`; `gen_mainwindow.py` – generator menu i pasków |
| `mainwindow/` | okno główne w układzie Commander (dwa panele, kolejka, pasek stanu) |
| `proto-login/` | prototyp okna logowania |
| `OCENA_PORTU.md` | analiza kodu WinSCP i plan portu |

## Budowanie (Fedora)

```bash
sudo dnf install gcc-c++ cmake ninja-build qt6-qtbase-devel python3
git submodule update --init --depth 1
cmake -S mainwindow -B mainwindow/build -G Ninja
cmake --build mainwindow/build
./mainwindow/build/linuxscp
```

Okno logowania buduje się tak samo z katalogu `proto-login`.

## Serwer testowy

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
- Panel zdalny działa na razie na lokalnym systemie plików (demo).
  Do zrobienia: rdzeń SFTP/SCP i akcje na plikach.

## Licencja

GNU GPL v3, zob. [LICENSE](LICENSE).
