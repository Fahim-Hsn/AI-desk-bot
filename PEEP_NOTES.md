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
- ESP-IDF: v6.1.1 (`release/v6.1`, shallow clone) at `C:\esp\esp-idf`,
  tools at `C:\esp\.espressif` (`IDF_TOOLS_PATH` set as user env var).
  Installed with `install.ps1 esp32s3`. GCC 15.2.0, CMake 4.0.3, Ninja 1.12.1, Python env idf6.1_py3.10.
- Load env in each new PowerShell: `. C:\esp\esp-idf\export.ps1`
- Serial: COM23, CH343 USB-UART bridge (VID 1A86 / PID 55D3), board's UART port

## Build commands

```powershell
. C:\esp\esp-idf\export.ps1            # once per new shell
cd C:\kiko\xiaozhi-esp32
python scripts/build.py --list-boards
python scripts/build.py <board-dir> --name <variant>    # e.g. bread-compact-wifi-lcd
idf.py -p COM23 flash monitor          # only after asking
```

Phase 2 (2026-12-13): upstream `bread-compact-wifi-lcd` built clean on IDF v6.1.1
(2254 ninja steps, 0 errors, 0 warnings, ~10 min first build). Outputs in `build/`:
`xiaozhi.bin` 2.6 MB, `generated_assets.bin` 1.2 MB, `merged-binary.bin` 9.6 MB.
Its default variant uses `CONFIG_LCD_ST7789_240X320` (not our 320x480 TFT), wake word
`wn9_hiesp`, language en-US. Compile test only; not flashed.

## Problems + fixes

- `idf.py --version` prints "fatal: No names found" + "Git version unavailable":
  harmless, the shallow clone has no tags; version is read from source (v6.1.1).
