# PEEP / KiKO Notes

Working log for the KiKO desk bot built on Xiaozhi ESP32 firmware (branch `peep-dev`).

## Decisions

- Repo lives at `C:\kiko\xiaozhi-esp32` (no spaces in path). The original workspace
  `C:\Users\Fahim Hossain\Desktop\projects\Desk Bot` contains spaces, which break the
  ESP-IDF build on Windows.
- Upstream: https://github.com/78/xiaozhi-esp32, forked from `main` at `458be77d`
  (latest tag v2.6.0, 2026-12-13).
- Required SDK (from README/AGENTS.md): ESP-IDF >= v6.0.1, recommended branch
  `release/v6.1` (not the `v6.1` tag). IDF 5.x unsupported.
- Own board will be `peep` (copy of `bread-compact-wifi-lcd`); upstream board folders
  are never modified.
- AGENTS.md says not to hand-edit generated `sdkconfig*` files; board config goes
  through `config.json` -> `scripts/build.py` -> `Kconfig.projbuild` -> `CMakeLists.txt`.

## Pin map (ESP32-S3 N16R8)

| Function              | GPIO |
|-----------------------|------|
| Mic INMP441 WS        | 4    |
| Mic SCK               | 5    |
| Mic SD                | 6    |
| Amp MAX98357A DIN     | 7    |
| Amp BCLK              | 15   |
| Amp LRC               | 16   |
| LCD MOSI              | 47   |
| LCD SCLK              | 21   |
| LCD DC                | 40   |
| LCD RST               | 45   |
| LCD CS                | 41   |
| LCD BL                | 42   |
| Servo signal          | 38   |
| Built-in LED          | 48   |
| BOOT button           | 0    |
| (later) camera UART   | TBD (GPIO40 taken by LCD DC) |

## Environment (Phase 0, 2026-12-13)

- Windows 11, git 2.53.0, Python 3.10.11
- ESP-IDF: not installed yet
- Serial: board not detected yet (only COM1 = motherboard port)

## Build commands

TBD (Phase 2)

## Problems + fixes

- (none yet)
