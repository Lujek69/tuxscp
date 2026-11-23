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

## Stan

- Okno logowania i okno główne odwzorowują układ z plików `.dfm` WinSCP.
- Panel zdalny działa na razie na lokalnym systemie plików (demo).
  Do zrobienia: rdzeń SFTP/SCP i akcje na plikach.

## Licencja

GNU GPL v3, zob. [LICENSE](LICENSE).
