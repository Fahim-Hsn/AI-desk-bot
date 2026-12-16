# KiKo — AI Desk Bot

KiKo is a voice-controlled AI desk companion built on an ESP32-S3. It listens for a
wake word, holds natural spoken conversations through a large language model, shows
its state and expressions on a 3.5" screen, and will turn its head with a servo when
asked. It runs on breadboard hardware made from widely available parts.

KiKo's firmware is a fork of the open-source
[XiaoZhi ESP32](https://github.com/78/xiaozhi-esp32) project. KiKo adds its own board
definition, display support and features on top, and keeps the XiaoZhi core so upstream
improvements can still be merged.

> **Status: early development.** The toolchain is set up and the stock XiaoZhi
> breadboard firmware builds cleanly. The KiKo board (with the ILI9488 display) and the
> servo head are next. See the [Roadmap](#roadmap).

---

## Contents

- [Features](#features)
- [How it works](#how-it-works)
- [Hardware](#hardware)
- [Pin map](#pin-map)
- [Wiring diagram](#wiring-diagram)
- [Wiring notes](#wiring-notes)
- [Getting started](#getting-started)
- [First boot: Wi-Fi and activation](#first-boot-wi-fi-and-activation)
- [Using KiKo's screen](#using-kikos-screen)
- [Project structure](#project-structure)
- [Roadmap](#roadmap)
- [Keeping up with upstream XiaoZhi](#keeping-up-with-upstream-xiaozhi)
- [Troubleshooting](#troubleshooting)
- [Credits and license](#credits-and-license)

---

## Features

**Available now (from the XiaoZhi core):**

- Offline wake word detection on the device ([ESP-SR](https://github.com/espressif/esp-sr)),
  or push-to-talk with the BOOT button
- Natural voice conversation: speech recognition, LLM reply and text-to-speech run on a
  server, audio streams to and from the device as Opus
- WebSocket or MQTT + UDP transport
- LVGL display with status text and chat captions
- Device-side MCP (Model Context Protocol) tools, so the AI can control hardware such as
  LEDs, the speaker volume and servos
- Wi-Fi provisioning through a setup hotspot, and OTA firmware updates
- Many interface languages, English included

**Built for KiKo:**

- Own `kiko` board with the 3.5" 480x320 ILI9488 SPI display
- Dashboard home screen: glowing robot eyes with moods, clock and weather cards, clock and
  info screens, changeable by voice (see [Using KiKo's screen](#using-kikos-screen))

**Planned for KiKo:**

- Servo "head" that the AI can turn, nod and center through MCP tools
- Local alarms, reminders and a to-do list stored on the device
- Camera module on a second ESP32-S3, linked over UART
- Self-hosted server with Bangla speech recognition and text-to-speech

## How it works

```
 wake word / BOOT button
          │
          ▼
 ┌──────────────────┐   Opus audio    ┌───────────────────────────┐
 │  KiKo (ESP32-S3) │ ──────────────▶ │  Server                   │
 │                  │                 │  speech-to-text           │
 │  mic  ─ ESP-SR   │ ◀────────────── │  LLM (+ MCP tool calls)   │
 │  speaker ─ Opus  │  Opus audio,    │  text-to-speech           │
 │  display (LVGL)  │  text, commands └───────────────────────────┘
 │  MCP tools:      │
 │  servo, LED, ... │
 └──────────────────┘
```

1. The INMP441 microphone feeds ESP-SR, which runs wake word detection and voice
   activity detection on the chip.
2. After the wake word, audio is Opus-encoded and streamed to the server over
   WebSocket or MQTT + UDP.
3. The server transcribes the speech, asks the LLM for a reply, and streams synthesized
   speech back. The MAX98357A amplifier plays it.
4. The device announces its MCP tools to the server. When the LLM decides to act, for
   example "turn your head left", the server calls the matching tool on the device.

By default the firmware connects to the public [xiaozhi.me](https://xiaozhi.me) server.
A self-hosted server is planned (Phase 6).

## Hardware

| Part | Notes |
|------|-------|
| ESP32-S3 N16R8 dev board | 16 MB flash, 8 MB octal PSRAM. PSRAM is needed for audio and display buffers |
| INMP441 I2S MEMS microphone | Digital I2S output, 3.3 V |
| MAX98357A I2S class-D amplifier | Mono, runs from 5 V |
| Speaker, 4 ohm 3 W | Connected to the MAX98357A output |
| 3.5" 480x320 TFT, ILI9488, 4-wire SPI | 3.3 V logic, white LED backlight, no touch |
| SG90 or MG90S micro servo | Powered from a separate 5 V supply |
| 5 V supply for the servo | Shares ground with the ESP32-S3 |
| Breadboard, jumper wires, USB data cable | The cable must carry data, not only power |

## Pin map

The audio and display pins match XiaoZhi's `bread-compact-wifi-lcd` board, so the stock
firmware can be used for first tests.

| Function | Signal | GPIO |
|----------|--------|------|
| Microphone (INMP441) | WS | 4 |
| | SCK | 5 |
| | SD | 6 |
| Amplifier (MAX98357A) | DIN | 7 |
| | BCLK | 15 |
| | LRC | 16 |
| Display (ILI9488) | MOSI | 47 |
| | SCLK | 21 |
| | DC | 40 |
| | RST | 45 |
| | CS | 41 |
| | Backlight | 42 |
| Servo | Signal | 38 |
| Built-in LED | | 48 |
| BOOT button | | 0 |

## Wiring diagram

Wire everything with the USB cable unplugged. Pin names on the left of each diagram are
printed on the module; pin names on the right are on the ESP32-S3 dev board.
`(nc)` means not connected.

### Power and ground

```
 PC USB ───────► ESP32-S3 DevKit (UART / COM USB port)
                   │
                   ├── 3V3 ───► INMP441 VDD
                   │       └──► ILI9488 VCC
                   │
                   ├── 5V ────► MAX98357A VIN
                   │
                   └── GND ───► INMP441 GND, MAX98357A GND, ILI9488 GND,
                                external 5 V supply GND   (one common ground)

 External 5 V supply (+) ───► Servo red wire
 External 5 V supply (−) ───► Servo brown wire  and  ESP32-S3 GND
```

Run one GND rail on the breadboard and connect every module's GND to it. The microphone,
amplifier, display and servo all need the same ground reference as the ESP32-S3.

### INMP441 microphone (I2S input)

```
   INMP441                         ESP32-S3
 ┌──────────┐
 │ VDD      ├──────────────────────  3V3
 │ GND      ├──────────────────────  GND
 │ L/R      ├──────────────────────  GND      (selects the left channel)
 │ WS       ├──────────────────────  GPIO4
 │ SCK      ├──────────────────────  GPIO5
 │ SD       ├──────────────────────  GPIO6
 └──────────┘
```

Never power the INMP441 from 5 V.

### MAX98357A amplifier and speaker (I2S output)

```
  MAX98357A                        ESP32-S3
 ┌──────────┐
 │ VIN      ├──────────────────────  5V
 │ GND      ├──────────────────────  GND
 │ LRC      ├──────────────────────  GPIO16
 │ BCLK     ├──────────────────────  GPIO15
 │ DIN      ├──────────────────────  GPIO7
 │ GAIN     ├── (nc)                          default gain, 9 dB
 │ SD       ├── (nc)                          internal pull-up keeps the amp on
 │          │
 │ OUT+  (+)├──────────────────────  Speaker +   (4 ohm, 3 W)
 │ OUT-  (−)├──────────────────────  Speaker −
 └──────────┘
```

Connect the speaker only to the amplifier's output terminals. Neither speaker wire goes
to GND.

### ILI9488 3.5" SPI display

```
  ILI9488 module                   ESP32-S3
 ┌──────────────┐
 │ VCC          ├──────────────────  3V3
 │ GND          ├──────────────────  GND
 │ CS           ├──────────────────  GPIO41
 │ RESET (RST)  ├──────────────────  GPIO45
 │ DC  (RS)     ├──────────────────  GPIO40
 │ SDI (MOSI)   ├──────────────────  GPIO47
 │ SCK          ├──────────────────  GPIO21
 │ LED (BL)     ├──────────────────  GPIO42     (backlight, PWM dimming)
 │ SDO (MISO)   ├── (nc)                        the firmware never reads the display
 │ T_* pins     ├── (nc)                        touch pins, if present, are unused
 └──────────────┘
```

Keep the SPI wires (SDI, SCK, CS, DC) as short as possible.

### Servo (head)

```
   Servo (SG90 / MG90S)            Connects to
 ┌──────────────────┐
 │ Orange / yellow  ├──────────────  ESP32-S3 GPIO38   (signal)
 │ Red              ├──────────────  External 5 V (+)
 │ Brown / black    ├──────────────  External 5 V (−)  ──  ESP32-S3 GND
 └──────────────────┘
```

The servo firmware arrives in Phase 4. The servo can be wired now; it stays idle until then.

### On-board parts (no wiring)

| Part | GPIO |
|------|------|
| BOOT button | 0 |
| Built-in LED | 48 |

### Complete connection list

| ESP32-S3 pin | Goes to | Module pin |
|--------------|---------|------------|
| 3V3 | INMP441 | VDD |
| 3V3 | ILI9488 | VCC |
| 5V | MAX98357A | VIN |
| GND | INMP441 | GND, L/R |
| GND | MAX98357A | GND |
| GND | ILI9488 | GND |
| GND | External 5 V supply | − (shared with servo) |
| GPIO4 | INMP441 | WS |
| GPIO5 | INMP441 | SCK |
| GPIO6 | INMP441 | SD |
| GPIO7 | MAX98357A | DIN |
| GPIO15 | MAX98357A | BCLK |
| GPIO16 | MAX98357A | LRC |
| GPIO21 | ILI9488 | SCK |
| GPIO38 | Servo | Signal |
| GPIO40 | ILI9488 | DC / RS |
| GPIO41 | ILI9488 | CS |
| GPIO42 | ILI9488 | LED / BL |
| GPIO45 | ILI9488 | RESET |
| GPIO47 | ILI9488 | SDI / MOSI |

### Check before first power-on

- [ ] No module is powered from the wrong rail (INMP441 and ILI9488 on 3V3, amplifier on 5V)
- [ ] Every GND, including the external servo supply, is on the same ground rail
- [ ] INMP441 `L/R` is tied to GND
- [ ] Speaker wires go only to the amplifier's `+` and `−` outputs
- [ ] No two GPIO wires are swapped (compare against the connection list above)
- [ ] The USB cable is in the board's UART/COM port and carries data

## Wiring notes

- **INMP441:** tie `L/R` to GND (left channel) and power `VDD` from 3.3 V.
- **MAX98357A:** power `VIN` from 5 V for full volume. Keep speaker wires away from the
  microphone to reduce echo.
- **Display:** the ILI9488 module runs on 3.3 V logic. Keep SPI wires short; long jumper
  wires cause image noise at high SPI clocks.
- **Servo:** power it from its own 5 V supply and connect that supply's ground to the
  ESP32-S3 ground. Powering the servo from the board's 5 V pin can brown out the ESP32
  and add noise to the microphone.
- **GPIO40** is used by the display DC line, so the planned camera UART will use other pins.
- **GPIO45** (display RESET) is an ESP32-S3 strapping pin that is sampled at power-on.
  This pin choice comes from the XiaoZhi breadboard design and normally works. If the
  board only fails to boot while the display is connected, unplug the RESET wire, power
  on, and report it so the pin can be moved.

## Getting started

### 1. Prerequisites

- **ESP-IDF v6.0.1 or newer.** The `release/v6.1` branch is recommended (not the `v6.1`
  tag). ESP-IDF 5.x is not supported.
- Git and Python 3.10 or newer
- A USB-UART driver for your board (KiKo's board uses a CH343)
- On Windows, **use paths without spaces** for both ESP-IDF and this repository. Spaces
  break the ESP-IDF build.

### 2. Install ESP-IDF

**Windows (PowerShell):**

```powershell
# Keep the ESP-IDF tools out of the user folder, which may contain spaces
[Environment]::SetEnvironmentVariable('IDF_TOOLS_PATH', 'C:\esp\.espressif', 'User')
$env:IDF_TOOLS_PATH = 'C:\esp\.espressif'

git clone -b release/v6.1 --recursive https://github.com/espressif/esp-idf.git C:\esp\esp-idf
cd C:\esp\esp-idf
.\install.ps1 esp32s3
```

**Linux / macOS:**

```bash
git clone -b release/v6.1 --recursive https://github.com/espressif/esp-idf.git ~/esp/esp-idf
cd ~/esp/esp-idf
./install.sh esp32s3
```

The VS Code **ESP-IDF** extension (Espressif Systems) can use the same installation.

### 3. Clone KiKo

```bash
git clone https://github.com/Fahim-Hsn/AI-desk-bot.git
cd AI-desk-bot
```

On Windows, clone into a path without spaces, for example `C:\kiko\AI-desk-bot`.

### 4. Build

Load the ESP-IDF environment once in every new terminal, then build with the project's
build script. The script reads the board's `config.json`, sets the target, generates
`sdkconfig` and runs `idf.py build`.

```powershell
. C:\esp\esp-idf\export.ps1        # Linux/macOS: . ~/esp/esp-idf/export.sh

python scripts/build.py --list-boards
python scripts/build.py kiko --name kiko
```

The first build downloads components and takes about 10 minutes; later builds only
recompile changed files. The output is in `build/`:

| File | Content |
|------|---------|
| `xiaozhi.bin` | Application firmware |
| `generated_assets.bin` | Fonts, wake word model, sounds |
| `merged-binary.bin` | Everything in one image, flashed at `0x0` |

The `kiko` board lives in `main/boards/kiko/`. It drives the ILI9488 in its 18-bit SPI
color mode through the [`atanisoft/esp_lcd_ili9488`](https://components.espressif.com/components/atanisoft/esp_lcd_ili9488)
driver, which the component manager downloads automatically for this board only.

Do not edit `sdkconfig` by hand. Board options live in each board's `config.json`.

### 5. Flash and monitor

Connect the board, find its serial port (Windows: Device Manager → Ports, for example
`COM23`; Linux: `/dev/ttyACM0` or `/dev/ttyUSB0`), then:

```bash
idf.py -p <PORT> flash monitor
```

If flashing does not start, hold **BOOT**, press and release **RST**, then release
**BOOT** to enter download mode. Press `Ctrl+]` to leave the serial monitor.

## First boot: Wi-Fi and activation

1. On first boot KiKo cannot find a known Wi-Fi network, so it opens a setup hotspot
   named `Xiaozhi-XXXX`.
2. Connect a phone or PC to that hotspot and open `http://192.168.4.1`. Choose your
   Wi-Fi network and enter the password.
3. After it connects, the device speaks and shows a 6-digit activation code.
4. Sign in at [xiaozhi.me](https://xiaozhi.me), open the console, add a device and
   enter the code.
5. In the console, set the agent's language and voice (for example English).
6. Say the wake word (the default English build uses "Hi ESP"), or press BOOT, and
   start talking.

The serial monitor shows each step: Wi-Fi connection, the activation request and the
audio channel opening.

## Using KiKo's screen

The home screen is a dark dashboard with warm amber accents:

- **Eyes:** two glowing rounded-rectangle eyes on top. They blink (sometimes twice), glance
  around calmly, and change shape with the AI's emotion: happy and love (arched), wink, sad
  (drooping lids, blue), angry (slanted lids, red), surprised (wide) and thinking (looking up).
- **Listening:** the eyes open wider and brighten. **Speaking:** a small voice bar moves
  under the eyes.
- **Idle:** after about 45 seconds the eyelids get heavy; after 75 seconds KiKo falls asleep
  with floating "Zzz". Talking to it again startles it awake.
- **Cards:** a clock card (12-hour time, weekday, date) and a weather card for the city in
  `config.h` (temperature, condition icon, humidity) from [open-meteo.com](https://open-meteo.com),
  refreshed every 30 minutes. No API key is needed.
- **Intro:** on power-on two thin lines open into eyes, blink, say "Hi, I'm KiKo", then the
  cards appear.

**BOOT button:**

| Action | Result |
|---|---|
| Single click | Start or stop a conversation (enter Wi-Fi setup while booting) |
| Double click | Next screen: home, then analog clock, then device info |

The info screen shows Wi-Fi network and signal, IP address, volume, firmware version,
uptime and free memory. KiKo jumps back to the home screen when a conversation starts.

**Voice commands** (device MCP tools the AI can call):

| Tool | Example request | Values |
|---|---|---|
| `self.kiko.set_eye_color` | "Make your eyes cyan" | amber, gold, orange, coral, red, pink, cyan, green, white (saved across reboots) |
| `self.kiko.show_screen` | "Show me the clock" | home, clock, info |
| `self.kiko.set_expression` | "Look surprised" | happy, love, wink, sad, angry, surprised, thinking, sleepy, neutral, for 1-30 seconds |

To change the weather city, edit `WEATHER_CITY`, `WEATHER_LATITUDE` and `WEATHER_LONGITUDE`
in `main/boards/kiko/config.h`.

## Project structure

```
AI-desk-bot/
├── README.md             KiKo project README (this file)
├── KIKO_NOTES.md         Development log: decisions, pin map, build results, fixes
├── README_xiaozhi.md     Original XiaoZhi README (English)
├── README_zh.md          Original XiaoZhi README (Chinese)
├── README_ja.md          Original XiaoZhi README (Japanese)
├── AGENTS.md             Upstream contribution rules
├── main/
│   ├── application.*     Main loop and device state machine
│   ├── audio/            Audio service, codecs, wake word, Opus
│   ├── protocols/        WebSocket and MQTT + UDP transports
│   ├── display/          LVGL display, emoji and status UI
│   ├── boards/           One folder per board
│   │   └── kiko/         KiKo board: pins (config.h), display driver setup and MCP tools
│   │                     (kiko_board.cc), home screen UI (kiko_display.*), weather
│   │                     (kiko_weather.*)
│   ├── mcp_server.*      Device-side MCP tool registry
│   └── Kconfig.projbuild Board and feature options
├── scripts/build.py      Canonical board build script
└── docs/                 Upstream protocol, MCP and custom-board guides
```

Useful upstream guides: [Custom board](docs/custom-board.md),
[MCP usage](docs/mcp-usage.md), [MCP protocol](docs/mcp-protocol.md),
[WebSocket protocol](docs/websocket.md), [MQTT + UDP](docs/mqtt-udp.md).

## Roadmap

| Phase | Goal | Status |
|-------|------|--------|
| 0 | Development environment: ESP-IDF v6.1, repository, serial port | Done |
| 1 | Architecture walkthrough of the XiaoZhi codebase | Done |
| 2 | Build the stock breadboard firmware | Build done; on-device test pending |
| 3 | `kiko` board: ILI9488 display, KiKo pin map | Build done; on-device test pending |
| 4 | Servo head with MCP tools `self.head.turn`, `self.head.nod`, `self.head.center` | Planned |
| 5 | Design: animated eyes, alarms, reminders, to-do list | Planned |
| 6 | Self-hosted server with Bangla speech recognition and TTS | Later |

Progress details and decisions are logged in [KIKO_NOTES.md](KIKO_NOTES.md).

## Keeping up with upstream XiaoZhi

The repository keeps XiaoZhi as a second remote, and KiKo never edits upstream board
folders, so updates merge cleanly:

```bash
git remote add upstream https://github.com/78/xiaozhi-esp32.git   # once
git fetch upstream
git merge upstream/main
```

The upstream `README.md` lives here as `README_xiaozhi.md`. If an upstream change touches
`README.md`, resolve that conflict by applying it to `README_xiaozhi.md`.

## Troubleshooting

| Problem | Fix |
|---------|-----|
| Build fails with odd path errors on Windows | Move ESP-IDF and the repository to paths without spaces |
| `idf.py` not found | Run `export.ps1` / `export.sh` in the current terminal |
| `idf.py --version` prints "fatal: No names found" | Harmless with a shallow ESP-IDF clone; the version is read from source |
| No serial port appears | Use a data USB cable and install the CH343 / CH340 / CP210x driver |
| Flashing does not start | Enter download mode: hold BOOT, tap RST, release BOOT |
| Red and blue swapped on the screen | Change `DISPLAY_RGB_ORDER` in `main/boards/kiko/config.h` |
| Screen colors inverted or image mirrored | Toggle `DISPLAY_INVERT_COLOR` or `DISPLAY_MIRROR_X` in the same file |
| Noise or garbage on the screen | Shorten the SPI wires or lower `DISPLAY_SPI_PCLK_HZ` |
| Servo jitters or the board resets | Power the servo from a separate 5 V supply with a common ground |

## Credits and license

- [XiaoZhi ESP32](https://github.com/78/xiaozhi-esp32) by Shenzhen Xinzhi Future
  Technology Co., Ltd. and contributors: the firmware core KiKo is built on.
- [ESP-IDF](https://github.com/espressif/esp-idf) and
  [ESP-SR](https://github.com/espressif/esp-sr) by Espressif Systems.
- [LVGL](https://lvgl.io) graphics library.

This project is released under the MIT License, the same as XiaoZhi ESP32. The original
copyright notices are kept in [LICENSE](LICENSE).
