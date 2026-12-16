# KiKo Development Notes

Working log for KiKo, the AI desk bot built on the XiaoZhi ESP32 firmware.
Branch `main` of https://github.com/Fahim-Hsn/AI-desk-bot. Decisions, pin map,
build commands, problems and fixes are recorded here as the project moves through
its phases.

## Decisions

- Repo lives at `C:\kiko\xiaozhi-esp32`. The path must contain no spaces: the original
  workspace folder had spaces in its path, and spaces break the ESP-IDF build on Windows.
- Upstream: https://github.com/78/xiaozhi-esp32, forked from `main` at `458be77d`
  (latest tag v2.6.0, 2026-12-13). Remote `upstream` points there; local branch
  `upstream-main` tracks `upstream/main`.
- Required SDK (from README/AGENTS.md): ESP-IDF >= v6.0.1, recommended branch
  `release/v6.1` (not the `v6.1` tag). IDF 5.x unsupported.
- Own board will be `kiko` (copy of `bread-compact-wifi-lcd`); upstream board folders
  are never modified, so upstream can be merged later.
- AGENTS.md says not to hand-edit generated `sdkconfig*` files; board config goes
  through `config.json` -> `scripts/build.py` -> `Kconfig.projbuild` -> `CMakeLists.txt`.
- The upstream README was moved to `README_xiaozhi.md`; `README.md` is the KiKo README.

## Hardware

- ESP32-S3 N16R8 dev board (16 MB flash, 8 MB octal PSRAM)
- INMP441 I2S MEMS microphone (L/R = GND, VDD = 3.3 V)
- MAX98357A I2S class-D amplifier (VIN = 5 V) + 4 ohm 3 W speaker
- 3.5" 480x320 SPI TFT, ILI9488 controller, 4-wire SPI, no touch
- SG90/MG90S servo on a separate 5 V supply, common GND
- Planned: second ESP32-S3 camera module linked over UART

## Pin map (ESP32-S3 N16R8)

Identical to upstream `bread-compact-wifi-lcd` for audio and display.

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

## ILI9488 display (research for Phase 3)

- The repo has no ILI9488 driver; `bread-compact-wifi-lcd` only offers ST7789, ST7796,
  ILI9341, GC9A01 and similar profiles.
- Candidate driver: `atanisoft/esp_lcd_ili9488` v1.1.1 from the ESP Component Registry
  (`idf: >=4.4.2`, has explicit IDF v6 code paths for `rgb_ele_order`).
- Over SPI the ILI9488 accepts only 18-bit color (RGB666). The driver takes
  `bits_per_pixel = 18` and converts LVGL's RGB565 to RGB666 in `draw_bitmap`, using a
  DMA buffer of `buffer_size * 3` bytes. Signature:
  `esp_lcd_new_panel_ili9488(io, &panel_config, buffer_size_in_pixels, &panel)`.
- `buffer_size` must be at least the largest LVGL flush. XiaoZhi's `SpiLcdDisplay` uses an
  LVGL buffer of `width * 20` pixels (320 * 20 = 6400 px, about 19 KB DMA RAM for the
  conversion buffer).
- Confirmed in the driver source: `draw_bitmap` reads pixels as native little-endian
  RGB565 (`& 0xF800` = red), but `SpiLcdDisplay` sets LVGL `swap_bytes = 1`, so pixels
  arrive byte-swapped. Fixed inside the kiko board with a small wrapper panel
  (`ByteSwapPanel` in `kiko_board.cc`) that swaps bytes back before forwarding, so no
  shared display code is changed.
- Driver defaults: MADCTL = `MX | BGR` (same as TFT_eSPI rotation 0);
  `esp_lcd_panel_mirror(false, false)` keeps MX set, i.e. normal portrait.
- SPI traffic is 1.5x that of a 16-bit panel; start with a conservative pixel clock
  (20 MHz) and raise it once the image is stable.

## kiko board (Phase 3)

- Files: `main/boards/kiko/{config.h,config.json,kiko_board.cc}`; registered via
  `BOARD_TYPE_KIKO` in `main/Kconfig.projbuild`, a `BOARD_DIR "kiko"` branch in
  `main/CMakeLists.txt` (20 px fonts, 64 px emoji) and `atanisoft/esp_lcd_ili9488 ^1.1.1`
  in `main/idf_component.yml`, limited to this board with `$CONFIG{BOARD_TYPE_KIKO}`.
- Display: 320x480 portrait, BGR, no inversion, 18 bpp, 20 MHz, conversion buffer
  `DISPLAY_HEIGHT * 20` = 9600 px (about 28 KB DMA RAM).
- Dropped the upstream GPIO18 test lamp MCP tool (no lamp on KiKo). `SERVO_GPIO` = 38
  is defined for Phase 4.
- Build 2026-12-13: `python scripts/build.py kiko --name kiko`, 0 errors, 0 warnings.
  `xiaozhi.bin` 2.7 MB, `generated_assets.bin` 1.7 MB, `merged-binary.bin` 10.1 MB.
  Not flashed yet.
- Tunables if the first image is wrong: colors swapped red/blue -> `DISPLAY_RGB_ORDER`;
  colors inverted -> `DISPLAY_INVERT_COLOR`; mirrored -> `DISPLAY_MIRROR_X`;
  noise or garbage -> lower `DISPLAY_SPI_PCLK_HZ`.

## Architecture map (Phase 1)

- Entry: `main/main.cc` `app_main()` -> NVS init -> `Application::Initialize()` -> `Application::Run()`.
- Main loop: `Application::Run()` (`main/application.cc`) waits on a FreeRTOS event group
  (`MAIN_EVENT_*` bits in `application.h`) and dispatches to `Handle*Event()`. Other tasks
  never touch state directly; they set a bit or call `Application::Schedule(callback)`.
- State machine: `main/device_state.h` (Starting, WifiConfiguring, Activating, Upgrading,
  Idle, Connecting, Listening, Speaking, Notifying, ...); legal transitions in
  `DeviceStateMachine::IsValidTransition()`. `HandleStateChangedEvent()` updates display,
  LED and turns wake word / voice processing on or off per state.
- Audio: `main/audio/audio_service.*`. Tasks: `AudioInputTask` (codec -> engine),
  `OpusCodecTask` (encode uplink, decode downlink), `AudioOutputTask` (PCM -> codec).
  ESP32-S3 uses `AfeAudioEngine` (ESP-SR AFE: AEC + VAD + WakeNet). Our I2S mic/amp use
  `NoAudioCodecSimplex` (no codec chip).
- Protocol: `main/protocols/protocol.h` interface; `WebsocketProtocol` or `MqttProtocol`
  (MQTT JSON control + AES-CTR encrypted UDP audio). Chosen in `InitializeProtocol()` from
  what the OTA server returned. Incoming JSON types: `tts`, `stt`, `llm` (emotion),
  `mcp`, `system`, `alert`, `notify`, `custom`.
- OTA/activation: `main/ota.*`. After network connects, `ActivationTask()` runs
  `CheckNewVersion()` (POST to OTA URL: firmware update, activation code, server config,
  time), shows the 6-digit code, polls `Ota::Activate()`, then `InitializeProtocol()`.
- Board: `main/boards/common/board.h` abstract `Board` (codec, display, LED, backlight,
  network). Each board ends with `DECLARE_BOARD(Class)`, which defines `create_board()`;
  `Board::GetInstance()` calls it once.
- Display: `main/display/display.h` (`SetStatus`, `SetEmotion`, `SetChatMessage`);
  LVGL implementation in `lcd_display.*` (`SpiLcdDisplay`) and `lvgl_display/`.
- MCP: `main/mcp_server.*` JSON-RPC (`initialize`, `tools/list`, `tools/call`). Common tools
  in `main/mcp_tools.cc`; board tools register with `McpServer::GetInstance().AddTool(name,
  description, PropertyList, callback)`. Pattern to copy: `boards/common/lamp_controller.h`.

## Phases

| Phase | Scope | Status |
|-------|-------|--------|
| 0 | Environment check, clone, branch | Done |
| 1 | Codebase walkthrough (no code changes) | Done |
| 2 | Build stock `bread-compact-wifi-lcd` | Build done; flash and on-device test pending |
| 3 | Own board `kiko` with ILI9488 display | Build done; flash and on-device test pending |
| 4 | Servo head MCP tools (`self.head.turn`, `self.head.nod`, `self.head.center`) | Planned |
| 5 | Design: eye animations, alarms, reminders, to-do list | Planned |
| 6 | Self-hosted server with Bangla ASR/TTS | Later |

## Problems + fixes

- `idf.py --version` prints "fatal: No names found" + "Git version unavailable":
  harmless, the shallow clone has no tags; version is read from source (v6.1.1).
- Blank screen and blinking backlight on first bring-up were caused by loose/wrong jumper
  wires. Backlight works on GPIO42 with PWM.

## KiKo home screen UI

- `main/boards/kiko/kiko_display.{h,cc}`: `KikoDisplay : SpiLcdDisplay`. Base `SetupUI()` is kept
  (status bar, notifications, chat text); the emoji is hidden and three full-screen pages are
  added just above the background container: home dashboard, analog clock, device info.
  Upstream display code is unchanged.
- Home: warm dark background (#0E0B08), two rounded-rectangle eyes with a vertical gradient
  and a translucent halo. Expressions use background-colored eyelids drawn over the eyes: a
  top lid rotated around its bottom edge (sad / angry / sleepy) and an ellipse pushed up from
  below (happy arch). A 40 ms LVGL timer eases every value toward a target `Look` chosen from
  the mood and device state.
- Behaviors: blink with occasional double blink, calm glances, sleepy lids at 45 s idle,
  asleep with Zzz at 75 s, startled on wake, wider brighter eyes while listening, voice bars
  while speaking, looking up while connecting. `SetEmotion()` maps server emotions to moods.
- Intro on boot (~4 s): lines open into eyes, blink, greeting, then cards appear.
- Cards: clock (minute refresh) and weather. `kiko_weather.{h,cc}` runs a FreeRTOS task that
  waits for Wi-Fi plus 20 s, then GETs open-meteo `current=` data every 30 min (2 min retry)
  and hands the result to `KikoDisplay::SetWeather()`. City and coordinates are in `config.h`.
- Only small areas change per frame, because a full-screen redraw takes ~0.4 s at 10 MHz SPI.
  Eye color changes repaint only the eyes. The user eye color is saved in NVS
  (`kiko` / `eye_color`).
- BOOT double click cycles pages; listening, speaking or connecting returns to home.
- MCP tools in `kiko_board.cc`: `self.kiko.set_eye_color`, `self.kiko.show_screen`,
  `self.kiko.set_expression`.
- `config.json` enables `CONFIG_USE_MULTILINE_CHAT_MESSAGE` (subtitle as a dark bubble),
  `CONFIG_LV_FONT_MONTSERRAT_40` (card values) and `CONFIG_LV_FONT_MONTSERRAT_48` (clock page).
  Dark theme unless the user picked one.
