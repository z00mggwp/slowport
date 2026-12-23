> **Note:** This project is no longer actively developed. The code and releases stay available.

# slowport

[![CI](https://github.com/z00mggwp/slowport/actions/workflows/ci.yml/badge.svg)](https://github.com/z00mggwp/slowport/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/z00mggwp/slowport)](https://github.com/z00mggwp/slowport/releases/latest)

**Is your fast USB disk running at a tenth of its speed? Windows does not tell you. slowport does, and it says what to change.**

[Türkçe](README.tr.md) · [Download](https://github.com/z00mggwp/slowport/releases/latest/download/slowport.exe) (one small file, Windows 10 and 11)

![A portable SSD runs at 480 Mbit/s of 5 Gbit/s because of its cable, and a backup disk because of the socket](docs/window.png)

A USB 3 disk works in every socket and with every cable, but not always as a USB 3 disk. Behind an old hub, in the wrong socket or on a charging cable it falls back to USB 2, and copying takes ten times as long. Nothing on the screen says so.

slowport compares what each device **can** do with what it **does**, and finds the brake:

| It says | What is wrong |
| --- | --- |
| This socket is the brake | The socket only does USB 2 |
| The hub is the brake | The hub between them only does USB 2 |
| The hub itself runs too slowly | A fast hub is in a slow socket or on a slow cable |
| Try another cable | Socket and device are fast, so it is the cable or the plug |

Plug something in or out, and the window changes by itself. Turn on *Start with Windows and warn me* to get a message as soon as you plug in something that runs too slowly.

No installation, no administrator, no driver, no internet. It only reads.

With [Scoop](https://scoop.sh):

```
scoop bucket add z00 https://github.com/z00mggwp/scoop-bucket
scoop install z00/slowport
```

## In the terminal

```
slowport --list   print what is slow; the exit code is 1 if something runs at a tenth of its speed
slowport --json   everything, as JSON
```

## What it cannot do

- **It shows the speed of the connection, not of the disk.** A cheap USB stick on a 5 Gbit/s connection can still be slow.
- It does not read the chip inside USB-C cables. Windows keeps that to itself on most computers. It finds a bad cable by what is left when socket and device are fine, so a dirty plug looks the same.
- 20 and 40 Gbit/s are shown as 10. USB4 and Thunderbolt devices that are not USB devices for Windows are missing.
- Some devices keep quiet about what they can do. slowport believes them.

**This is a first version.** The rules are tested with recorded answers and invented set-ups, and reading was tried on a real computer with USB 2 hubs. There was no USB 3 computer to try it on, so if it is wrong about yours, please [open an issue](https://github.com/z00mggwp/slowport/issues) with the output of `slowport --json`.

## Build

Visual Studio 2022 with C++ and CMake. There are no other dependencies.

```
cmake -B build -A x64
cmake --build build --config Release
build\Release\tests.exe
```

[MIT](LICENSE) · [Contributing](CONTRIBUTING.md) · [Changes](CHANGELOG.md)
