# Hardware Targets

Camillia has **fourteen boards**: thirteen ESP32 boards across fourteen release
envs (the T-Display P4 has separate SX1262 and LR2021 environments; Heltec
orientation is a runtime setting, not a separate env), plus the M5Stack
CardputerZero, a Linux handheld that runs Camillia as an app. The comparison
table below covers seven S3 boards; the others have their own sections. Eleven
boards use **ESP32-S3** with `espressif32@7.0.1` / Arduino 2.0.17. The T-Display
P4 and the Tanmatsu are the exceptions: ESP32-P4 with a pinned pioarduino /
Arduino 3.3.12 toolchain. All use dual-slot OTA;
Wio Tracker L2 and T-Display P4 use the 6 MB-slot
[`partitions_16mb_wio.csv`](../partitions_16mb_wio.csv), while the other layouts
are described below.

The Attaky Mesh Deck (`mesh-deck`) and the Heltec V4-R8 (`heltec-r8`) ship but
are not in the comparison table; their pin maps are in
[`src/hal/hw_mesh_deck.h`](../src/hal/hw_mesh_deck.h) and
[`src/hal/hw_heltec_r8.h`](../src/hal/hw_heltec_r8.h).

### Mesh Deck LoRa modules

One `mesh-deck` image runs the Mesh Deck with any of its three LoRa modules.
The firmware works out which one is fitted at boot:

| Module | Radio | Oscillator | RF switch | Max output |
|---|---|---|---|---|
| Junior | Ra-01SH (SX1262) | Crystal | DIO2 | 22 dBm |
| LoRa Pager | E22-900M22S (SX1262) | 1.8 V TCXO on DIO3 | DIO2 (TX) + RXEN on IO15 | 22 dBm |
| LoRa Pager 1W | E22-900M30S (SX1262 + 7 dB PA) | 1.8 V TCXO on DIO3 | DIO2 (TX) + RXEN on IO15 | 30 dBm (chip at 22 dBm or less) |

Detection: the radio is started with the TCXO powered. If the chip then starts
its oscillator from DIO3, the module is a Pager; if not, it is reset and
started again on the crystal as a Junior. The two Pagers look the same to the
host, so which one is fitted is a setting (**LoRa Module**, `paModule` in the
YAML config). Until it is set, the firmware assumes the Pager 1W. With that
setting, a standard Pager is driven 7 dB lower than requested, so it can never
be overdriven.

On a Pager 1W, TX power is the power at the antenna. The SX1262 is driven 7 dB
lower (`MESH_DECK_PAGER_1W_GAIN_DB`, which matches upstream Meshtastic's
`TX_GAIN_LORA` for the E22-900M30S). The Pager's microSD slot (CS IO39),
buzzer (IO40) and vibration motor (expander 0x59 P14) are not driven yet.

Specs are cross-checked against the manufacturers' sites (see [Sources](#sources))
and reconciled with each board's build config in [platformio.ini](../platformio.ini)
and its [`src/hal/hw_*.h`](../src/hal/) pin map.

| Spec | T-Deck | T-Deck Pro | T-LoRa Pager | Cardputer-Adv + Cap LoRa-1262 | Heltec V4 (expansion) | Elecrow ThinkNode M9 | Seeed Wio Tracker L2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **Build env** | `tdeck` | `tdeck-pro` | `tlora-pager-tft` | `cardputer-cap` | `heltec-v4` | `m9` | `wio-tracker-l2` |
| **MCU** | ESP32-S3FN16R8 | ESP32-S3, 16 MB flash | ESP32-S3 | ESP32-S3FN8 (Stamp-S3A) | ESP32-S3R2 | ESP32-S3R8 | ESP32-S3, 16 MB flash + 8 MB octal PSRAM |
| **PSRAM** | 8 MB octal | 8 MB QSPI | 8 MB (firmware uses quad `qio_qspi` access) | **None** | 2 MB | 8 MB octal | 8 MB octal |
| **Flash** | 16 MB | 16 MB | 16 MB | 8 MB | 16 MB | 16 MB | 16 MB |
| **Display** | 2.8″ ST7789 IPS, 320×240 (landscape) | 3.1″ GDEQ031T10/UC8253 e-paper, 240×320 portrait; native 1-bit LVGL framebuffer, full-frame partial updates with periodic full refresh | 2.3″ ST7796 IPS, 480×222 (landscape) | 1.14″ ST7789V2, 240×135 | Onboard 0.96″ OLED is unused; Camillia drives the **TFT expansion** — ST7789 320×240 (custom init); vertical variant rotates the UI | 2.4″ ST7789 TFT-TN, 240×320 native, driven landscape 320×240; backlight enable is **active-low** (PNP) | NV3031B, 240×320 native, driven landscape 320×240 over quad-SPI; LP5814 brightness implemented, hardware verification pending |
| **LoRa radio** | SX1262, shared SPI2 bus | SX1262 on shared SPI; module enable on GPIO46 | SX1262 (default) / LR1121 (optional SKU, adds 2.4 GHz); power rail via XL9555 expander | SX1262 on M5 LoRa-1262 Cap (SPI3; PI4IOE5V6408 expander must arm it first) | SX1262 + external FEM (PA/LNA, TX/RX switch GPIOs); high-power SKU up to 28 dBm, low-power 22 dBm | **Semtech LR1110** — the only non-SX126x board here; shared SPI2 bus, RF switch on the radio's own DIO5/DIO6, TCXO 3.3 V | SX1262, TCXO 1.8 V on DIO3, DIO2 RF switch |
| **GNSS** | u-blox MIA-M10Q (UART1) | u-blox MIA-M10Q (UART1; enable GPIO39) | u-blox MIA-M10Q (UART1; rail via XL9555) | GPS on the LoRa/GPS cap (UART1 @ 115 200 baud) | External GNSS via SH1.25-8Pin connector (UART1) | CC1167Q (UART1 @ 115 200 baud; multi-constellation GPS/BeiDou/Galileo/GLONASS), enable + reset lines both inverted | L76K-class UART receiver; power and reset via PCA9555 |
| **Input** | I²C QWERTY keyboard (0x55) + GT911 capacitive touch + optical trackball | TCA8418 35-key QWERTY (0x34) + CST328/CST3530 touch; T-Deck shortcut mapping; no trackball | TCA8418 matrix keyboard (backlit); no touch | Full QWERTY via M5Cardputer lib; no touch | CHSC6X capacitive touch + USER/side buttons; no keyboard | 37-key QWERTY + d-pad via a companion matrix controller on its own I²C bus (0x6c); no touch, no trackball | GT911 capacitive touch + GPIO0 button + expander Wake button; full-width on-screen keyboard + optional BLE keyboard |
| **Audio** | I²S speaker amp (MAX98357A / NS4168) | PCM5102A path present; not yet used by Camillia | ES8311 I²S codec + speaker | M5Stack speaker driver (tones) | Passive buzzer (GPIO PWM) | Passive buzzer (GPIO PWM) | ES8311 speaker notifications with volume/style controls; ES7243E microphone not yet used |
| **Battery sensing** | ADC resistor divider on GPIO4 | BQ25896 charger ADC (BQ27220 gauge support deferred) | BQ25896 charger / fuel-gauge over I²C (no ADC pin) | 1500 mAh internal; read via M5Unified | ADC divider on GPIO1 + switched sense-enable (auto-polarity) | 2300 mAh cell; plain 1:2 ADC divider on GPIO13, no sense gate | ADS1115 AIN0 at 0x48, `GAIN_TWO`, 2:1 divider and PCA9555 sense gate; hardware comparison pending |
| **Onboard sensors / extras** | Microphone | BHI260AP IMU, light sensor, vibration motor, optional LTE modem (not yet used) | BHI260AP IMU + AI sensor, ST25R3916 NFC, RTC (onboard; not yet used by Camillia) | Microphone (via M5Unified) | BME280 / BMP280 / AHT20 — auto-detected over I²C (temp/humidity/pressure) | PCF8563 RTC, QMI8658 IMU, QMC6309 compass (peripheral I²C; not yet used by Camillia), keypad backlight | PCA9555-gated LCD, GNSS, SD, Grove, USB OTG and audio rails |
| **microSD** | Yes (shared LoRa SPI) | Yes (shared e-paper/LoRa SPI) | Yes (shared SPI) | Yes (shared LoRa SPI) | No — a 9.5 MB LittleFS partition in flash holds the same files (`partitions_16mb_fs.csv`) | Yes (shared LoRa SPI) | Yes — 1-bit SD_MMC on CLK 2 / CMD 3 / D0 1, powered by PCA9555 bit 14 |
| **Sensor / GPIO headroom** | Minimal — one SPI bus shared by LoRa/TFT/SD, I²C runs keyboard/touch/trackball, UART is GPS; `USER_BUTTON_PIN = -1` | Minimal — SPI is shared by e-paper/LoRa/SD and I²C by keyboard/touch/power sensors | Minimal — most rails are XL9555-managed | Grove port available (may be claimed by the LoRa/GPS cap) | **Most headers exposed** — best candidate for add-on sensors (e.g. the Detection Sensor module) | Minimal — one SPI bus shared by LoRa/TFT/SD, two I²C buses already claimed, UART is GPS | Switched Grove rail available; shared I²C bus is already heavily used |
| **Vendor** | [LilyGo T-Deck](https://www.lilygo.cc/products/t-deck) | [LilyGo T-Deck Pro](https://lilygo.cc/products/t-deck-pro) | [LilyGo T-Lora Pager](https://lilygo.cc/products/t-lora-pager) | [M5Stack Cardputer-Adv](https://docs.m5stack.com/en/core/Cardputer-Adv) + [Cap LoRa-1262](https://docs.m5stack.com/en/cap/Cap_LoRa-1262) | [Heltec WiFi LoRa 32 V4](https://heltec.org/project/wifi-lora-32-v4/) + TFT expansion kit | [Elecrow ThinkNode M9](https://www.elecrow.com/thinknode-m9-meshcore-communication-terminal-with-full-keyboard-2-4inch-lcd-esp32-s3-lr1110-gps-2300mah.html) | Seeed Studio Wio Tracker L2 |

### LilyGo T-Display P4 AMOLED

| Spec | T-Display P4 V1.0 |
| --- | --- |
| **Build env** | `p4-amoled-sx1262`, `p4-amoled-lr2021` |
| **MCU** | ESP32-P4 V1.0 ECO2 (pre-rev.300), dual-core RISC-V at 360 MHz, 16 MB flash, 32 MB 200 MHz hex PSRAM |
| **Toolchain** | pioarduino `55.03.312-1`, Arduino 3.3.12, ESP-IDF 5.5.5 |
| **Display** | 4.1-inch RM69A10 AMOLED, 568x1232 RGB565, two-lane MIPI-DSI at 1000 Mbps/lane; DCS brightness; portrait default with runtime landscape/portrait selection. In landscape, Settings > Display > Channel Panel docks the channel list beside the chat (Locked, the default) or makes it a drawer (Unlocked); with the keyboard expansion, Right from the chat cursor undocks it, Left opens the drawer and Left again docks it |
| **Touch** | GT9895 at `0x5D`; raw 1060x2400 coordinates scaled to panel space |
| **Wireless** | ESP32-C6 over four-bit SDIO via ESP-Hosted 2.12.13; C6 firmware is a separate release asset and is not updated by P4 OTA |
| **LoRa** | SX1262 or LR2021; both use SPI2 with CS24/BUSY6 and reset/IRQ through XL9535. The LR2021 build configures its internal DIO6/7/8/10 RF paths; SKY13453 selects the internal antenna or MMCX1 for either radio |
| **GNSS** | L76K on UART1; wake control through XL9535 |
| **Input** | Touch-first UI and on-screen keyboard; optional 68-key TCA8418 expansion, hot-pluggable and polled for attach/remove; its SY7200A backlight and Caps Lock LEDs are driven. The expansion's ST25R3916 NFC, NRF24L01 2.4 GHz and CC1101 sub-GHz radios are not used |
| **Audio** | ES8311/NS4150B hardware present; Camillia notification audio is not enabled on this target yet |
| **Battery** | BQ27220 voltage and state-of-charge over I2C; LGS4056H charger |
| **microSD** | Four-bit SD_MMC on CLK43/CMD44/D0-D3 39-42; active-low power control through XL9535 |
| **Status** | Implementation present; no subsystem is hardware-verified without serial logs or measurements |

### Nicolai Electronics Tanmatsu

| Spec | Tanmatsu |
| --- | --- |
| **Build env** | `tanmatsu` |
| **MCU** | ESP32-P4 (ECO2, `esp32p4_es` profile) at 360 MHz, 16 MB flash, 32 MB PSRAM |
| **Display** | 3.92-inch ST7701 IPS LCD, 480x800 over two-lane MIPI-DSI; backlight driven by the coprocessor. Settings > Display > Channel Panel docks the channel list beside the chat (Locked, the default) or makes it a drawer (Unlocked); the arrow keys change it too. Docked: Left or C moves into the list, Up/Down and Enter switch channel, Right returns to the chat, and Right again undocks and closes it. Undocked: Left opens the drawer, Left again docks it; Enter or Right picks the highlighted channel and closes the drawer. In the compose box the arrow keys move the caret |
| **Coprocessor** | CH32V203 on I2C (`0x5F`): keyboard matrix, display and keyboard backlights, C6 power, battery, charger and power-off |
| **Wireless** | ESP32-C6 over SDIO via ESP-Hosted. Wi-Fi works through it; BLE keyboard is not supported yet (NimBLE-Arduino 1.x needs an on-chip controller) |
| **LoRa** | SX1262 attached to the C6, not the P4. Camillia drives it through the C6 firmware's LoRa RPC over ESP-Hosted (`src/hal/tanmatsu_lora.cpp`); the C6 is not reflashed |
| **Keyboard light** | Coprocessor duty (register 12). Settings > Display > Keyboard Light and web config pick Low, Medium (default), High or Off; dark while the screen sleeps |
| **Input** | Full QWERTY keyboard. F1 Home, F2 channels, F3 DMs, F4 nodes, F5 tools, F6 settings; arrows scroll and switch channel; Fn+Up/Down page; Fn+Backspace back |
| **Battery** | Voltage and charge state from the coprocessor. Percentage uses the badge BSP's loaded-cell curve (3.30 V empty, 4.05 V full), not the resting curve the other boards use; VBAT is read twice and only agreeing reads count |
| **Audio** | ES8156 DAC (I2C `0x08`) over I2S MCLK30/BCK29/WS31/DOUT28; speaker amp switched by the coprocessor per sound. Alerts, splash melody and volume |
| **LEDs** | Coprocessor LEDs in manual mode: power (charge-state colors) and radio (Wi-Fi: green connected, blue AP, amber joining) share the Status Lights level in Settings, messages LED blinks for unread messages |
| **microSD** | Four-bit SD_MMC on CLK43/CMD44/D0-D3 39-42, powered by the P4's LDO channel 4 |
| **Not used** | Touch (none fitted), GNSS (none fitted), microphone, IR, camera, expansion port |
| **Status** | Released since v6.3.5. Run on one unit: display, keyboard, Wi-Fi and LoRa through the C6 were tuned against it (TX is capped at 20 dBm because the radio stopped receiving at 22; the C6's RSSI field is decoded as reported). SD and the battery curve have no recorded measurements |

Flashing Camillia replaces the badge.team launcher. To go back, flash the
launcher again from <https://tanmatsu.cloud>.

### M5Stack CardputerZero + Cap LoRa-1262 (Linux)

The CardputerZero is a Linux handheld, not an ESP32, so it does not run the
firmware image. `linux/` compiles the shared firmware for Linux as one app,
`camillia`, over stand-ins for the Arduino and ESP-IDF APIs, and it is started
from the Zero's launcher. See [BUILD.md](BUILD.md#m5stack-cardputerzero-linux)
and issue #155.

| Spec | CardputerZero |
| --- | --- |
| **Build** | `linux/build.sh` (Docker, Debian 13 arm64); `--deb` packages it. Not a PlatformIO env; each release attaches the `.deb`, which is published to the M5Stack App Store (share code `CMLA`) |
| **Host** | Raspberry Pi CM0 (RP3A0, 4x Cortex-A53, 512 MB), Debian 13, kernel 6.18 |
| **LoRa** | SX1262 on the Cap LoRa-1262: `/dev/spidev0.1` (CE1), DIO1 GPIO23, RST GPIO26, BUSY GPIO22 on `gpiochip0`; DIO1 is a GPIO edge event, not polled |
| **Cap** | 5 V from the Zero's M5IOE1 `ext_5v_out` (`/sys/class/leds/ext_5v_out`); PI4IOE5V6408 at `0x43` on `/dev/i2c-1` arms the RF switch. The program does both at start |
| **GPS** | L76K on `/dev/serial0` at 115200 (verified sending NMEA); read by the firmware's GPS module through a serial stand-in |
| **Display** | ST7789 320x170 at `/dev/fb_lcd` (fbdev), drawn by the app with LVGL. Backlight `/sys/class/backlight/backlight` (0-100), at the launcher's brightness and screen timeout from `~/.config/cardputerzero/config.json` |
| **Audio** | ES8389 codec behind PipeWire; alerts and the splash melody are played with `pw-play` (then `paplay`, `aplay`) at the system volume |
| **Clock** | The system's (systemd-timesyncd NTP, system timezone); the app never sets it |
| **Keyboard** | TCA8418 matrix as a Linux evdev device (`/dev/input/by-path/platform-3f804000.i2c-event`), read without grabbing so the launcher keeps Home; symbols from `/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map`. Bluetooth keyboards through BlueZ |
| **Interface** | App from the launcher (`/usr/share/APPLaunch/bin/camillia`); data in `~/.config/camillia-app`, including the node archive (`fs/camillia/nodes_archive.csv`); web config on port 18765 |
| **Battery** | bq27220 gauge via `/sys/class/power_supply`; the OS handles low-battery shutdown |
| **Wi-Fi** | The system connection (NetworkManager); updates come from M5Stack's app store, not OTA |
| **Status** | Released in v6.7.0. On one unit the app runs from the launcher and from the `.deb`, receives and transmits on the Cap, serves web config over the system Wi-Fi, gets a GPS fix and reads the battery; the number-row keys were driven on the unit. Bluetooth keyboards and Esc twice for Home not yet confirmed on the unit |

### Elecrow CrowPanel Advance 3.5 (WIP)

`crowpanel-35` targets the ESP32-S3-WROOM-1-N16R8 bundle with an ILI9488
480x320 landscape display, GT911 touch, and an SX1262 in the expansion slot.
Landscape is flipped 180 degrees from the initial port; both portrait
orientations are available at runtime.

Configuration uses 16 px rows with at least 47 px tap height, a 16 px title,
14 px status text, and a 12 px Info label. Long setting names and values wrap
rather than being truncated, including in portrait mode. The touch navigation
and full-width text-entry layout follow the Wio Tracker L2; chat font sizing
is separate from the configuration screen's fixed fonts.

The microSD slot uses **CLK5 / MISO4 / MOSI6 / CS7**, confirmed by Elecrow's
V1.0 schematic and Meshtastic's board flags. SD runs over software SPI because
the display occupies SPI3 and LoRa occupies SPI2.

At mount time, a readable FAT card is preferred; otherwise file storage falls
back to the existing LittleFS partition. A failed SD mount never formats the
card. The backend stays fixed until reboot or an explicit unmount/remount;
files are not copied between SD and flash. Runtime settings and identity/key
material remain in NVS/Preferences. SD read/write and the new display/font
behavior remain unverified on hardware.

### Elecrow CrowPanel Advance 5.0 (WIP)

`crowpanel-50` targets the 5.0" board (ESP32-S3-WROOM-1-N16R8) with an SX1262
in the wireless-module slot. It runs the 3.5"'s touch UI, configuration sizing
and chat fonts on an 800x480 panel, landscape by default with both portraits
selectable at runtime.

- **Display:** 800x480 IPS on a 16-bit RGB parallel bus, scanned out of a PSRAM
  framebuffer at a 14 MHz pixel clock (Meshtastic's figure; Elecrow's demo runs
  21 MHz). GT911 touch on I2C 15/16.
- **Board revisions:** the build tells them apart at boot by which I2C address
  answers, and logs which it found.
  - **V1.1 and later** (what Elecrow sells now): a small board MCU at 0x30 runs
    the backlight, buzzer and speaker. The backlight dims in steps, but anything
    below full brightness is PWM and makes the backlight driver whine audibly,
    so the default brightness is full.
  - **V1.0:** a PCA9557 expander at 0x18 switches the backlight on or off (IO1),
    resets the touch panel (IO2), and holds the amplifier's two control lines
    (IO3/IO4). The brightness setting has two effective levels here, and there is
    a passive buzzer on GPIO8.
- **Radio:** SCK5, MISO4, MOSI6, RST19, DIO1 20, BUSY2, from Meshtastic's
  `elecrow-adv1-43-50-70-tft` env. The radio's CS is **GPIO8 from V1.2** (from
  Elecrow's own V1.2/V1.3 LoRa example) and GPIO0 on V1.0. RadioLib takes its
  pins before anything can probe the board, so the default build is for
  V1.2/V1.3, and `-DCROWPANEL_50_HW_V10=1` builds for V1.0. GPIO19/20 are the
  S3's native USB pins, so the console is UART0 through the CH340K.
- **Function switch:** the two-position DIP switch on the back connects GPIO
  4/5/6 and 19/20/2 to the wireless module, the SD card, or the speaker and
  microphone, one at a time. Set it to the wireless module (S1 = 0, S0 = 1 in
  Elecrow's table). That is also why this target has **no SD card**: files live
  in the LittleFS partition.
- **No GPS** (Meshtastic's GPS pins are the radio's here) and no battery
  reading. The GPS code leaves UART1 closed on this board: opened with no pins,
  it falls back to the S3's default UART1 pins, GPIO15/16, which are the touch
  bus.

Tested on a V1.1+ board: display, backlight, touch and the SX1262 (on CS8, with
the switch on the wireless module) all work. With the switch anywhere else the
boot log says the radio was not found. The UI is slow at this resolution
(redraws of a few hundred milliseconds).

> **Notes.**
> - **T-Deck Pro:** this initial port follows LilyGo and Meshtastic pin
>   definitions but remains unverified on physical hardware.
> - **PSRAM/flash** are taken from the ESP32-S3 part number where the vendor lists it
>   (`FN16R8` = 16 MB flash + 8 MB octal PSRAM; `FN8` = 8 MB flash, no PSRAM;
>   `R2` = 2 MB PSRAM). The **Cardputer has no PSRAM**, which is why it carries the
>   tightest internal-DRAM budget for the LVGL pool and the TLS reserve that MQTT/OTA
>   need.
> - **GNSS:** LilyGo currently specs the u-blox **MIA-M10Q** on both the T-Deck and
>   Pager. Camillia parses any receiver as generic NMEA over UART, so the `L76K` label
>   in the HAL headers is just the driver — not a guarantee of the fitted chip, which
>   has varied across production batches.
> - **Heltec display:** the base V4 board ships a 0.96″ OLED that Camillia does not
>   use; the `heltec-v4` profiles target the ST7789 320×240 **TFT expansion**.
> - **Wio Tracker L2 bring-up:** the environment compiles, but no hardware subsystem is
>   considered verified without serial-log or measured evidence. LP5814 and
>   ADS1115 support now follows the upstream reference, and SD_MMC is enabled
>   in one-bit mode.
> - **M9 radio:** the LR1110 is the one radio here that is not an SX126x, and the
>   differences reach the firmware — no DIO2-as-RF-switch, no current-limit or
>   RX-boost setters, `setIrqAction()` in place of `setDio1Action()`, and an
>   antenna switch the chip drives itself from DIO5/DIO6 that has to be given a
>   truth table (see [`hw_m9.h`](../src/hal/hw_m9.h), which carries the warning
>   attached to it). Elecrow lists the flash as "16GB"; the part is an
>   ESP32-S3**R8** with **16 MB**.
> - **Channel count:** ten configurable channels everywhere except the Cardputer,
>   which keeps eight — each channel owns a `MAX_MSG_LINES` history ring, and on
>   the only board without PSRAM those rings come out of internal DRAM. Nothing
>   on the air depends on the number: a Meshtastic header carries a channel hash,
>   not a slot index. See issue #44.
> - **Node table:** 250 entries everywhere except the Cardputer, which holds 50.
>   `NodeEntry` is 168 bytes, so a full table is ~41 KB, and the `MAX_NODES`-sized
>   index, snapshot and id arrays around it (the Nodes screen, the DM picker, and
>   the NVS save/load paths) add ~10 KB more — about 41 KB reclaimed in total by
>   the cut. On the boards with PSRAM that is free; on the only one without, it came
>   out of the same internal DRAM the SoftAP and the web-config page need, and a
>   failing 24-byte DMA allocation during an AP session is what it cost. The mesh
>   does not notice: the table is local bookkeeping about who has been heard
>   recently, not anything the protocol carries. Favorites are evicted last, which
>   is the mitigation to reach for on that board. See issue #49.
> - **M9 receive ceiling:** the LR11x0's `SetPacketParams` `PayloadLength` field
>   is both "bytes to transmit" and "largest payload the receiver will accept".
>   RadioLib writes the TX length there on every transmit and never restores it
>   for explicit-header RX, so after one transmission the radio silently refuses
>   anything longer than its own last packet — no interrupt, no error. All RX
>   arming goes through `MeshRadio::_armRx()`, which puts the ceiling back to 255
>   first; do not call `startReceive()` directly. The SX126x ignores this field
>   on RX, which is why only this board was affected. See issue #43.
> - **M9 packet reads:** the LR11x0 hands out its 256-byte RX buffer as a ring —
>   `GetRxBufferStatus` returns a start offset that advances a few bytes per
>   packet — so a packet that starts late enough has its tail wrapped to the base
>   of the buffer. RadioLib reads it as one linear run and loses the wrapped
>   part, which drops long packets while short ones sail through and moves the
>   cutoff around as the offset creeps. `MeshRadio::_readPacketLr11xx()` reads
>   across the wrap in two parts instead; see it and issue #43 for the full
>   diagnosis. This is why `mesh_radio.h` subclasses the RadioLib driver.
> - **M9 console:** this board brings the serial console out through an external
>   UART bridge rather than native USB-CDC, so its env builds with
>   `ARDUINO_USB_CDC_ON_BOOT=0`. With CDC on boot the logs go to a `ttyACM` port
>   the board does not expose and it looks silent. GPIO19/20 are the S3's USB
>   pads and this board reuses 20/21 for the keyboard bus, which is why the
>   keyboard driver has to release the ROM's pad claim first.
> - **M9 preproduction radios:** units shipping with LR1110 transceiver firmware
>   older than `0x0308` reject RadioLib's `DriveDiosInSleepMode`, which aborts
>   `begin()` with `-706` on a perfectly healthy radio.
>   [`tools/patch_radiolib_lr11x0.py`](../tools/patch_radiolib_lr11x0.py) patches
>   that tolerance into the `m9` env's own RadioLib copy (pinned to 7.8.1) at
>   build time, and fails the build if the patch no longer applies.

## Hardware model on the mesh

Each build announces a Meshtastic `HardwareModel` in its NodeInfo and in MQTT
map reports. Meshtastic apps look the number up in Meshtastic's
[device list](https://api.meshtastic.org/resource/deviceHardware) to show a
board name and picture. The value is fixed at build time by `MY_HW_MODEL` in
[`src/config.h`](../src/config.h). Web Config shows it under Node Identity, and
the serial log prints it at boot (`[lvgl] hw_model: HELTEC_V4_R8 (132)`).

| Build | `HardwareModel` | Name in the device list |
| --- | --- | --- |
| `tdeck` | `T_DECK` (50) | LILYGO T-Deck |
| `tdeck-pro` | `T_DECK_PRO` (102) | LILYGO T-Deck Pro |
| `tlora-pager-tft` | `T_LORA_PAGER` (103) | LILYGO T-LoRa Pager |
| `cardputer-cap` | `M5STACK_CARDPUTER_ADV` (112) | Cardputer Mesh Kit |
| `heltec-v4` | `HELTEC_V4` (110) | Heltec V4 |
| `heltec-r8` | `HELTEC_V4_R8` (132) | Heltec V4 R8 |
| `m9` | `THINKNODE_M9` (131) | Elecrow ThinkNode M9 |
| `wio-tracker-l2` | `SEEED_WIO_TRACKER_L2` (137) | Seeed Wio Tracker L2 |
| `crowpanel-35`, `crowpanel-50` | `CROWPANEL` (97) | One of three Crowpanel Adv entries (2.4/2.8, 3.5 and 4.3/5.0/7.0 TFT) |
| `mesh-deck` | `PRIVATE_HW` (255) | None; shown as unknown |
| `p4-amoled-sx1262`, `p4-amoled-lr2021` | `PRIVATE_HW` (255) | None; shown as unknown |
| `tanmatsu` | `PRIVATE_HW` (255) | None; shown as unknown |
| CardputerZero (`linux/`) | `PRIVATE_HW` (255) | None; shown as unknown |

- **`PRIVATE_HW`** is Meshtastic's value for hardware without an ID of its own.
  It has no device-list entry, so other nodes show these boards as unknown
  until upstream allocates them a value. A build never borrows another board's
  value to avoid that.
- **Recent values.** `THINKNODE_M9`, `HELTEC_V4_R8` and `SEEED_WIO_TRACKER_L2`
  arrived in Meshtastic 2.7.22, 2.7.24 and 2.7.25. A node or app on older
  protobufs shows those boards as unknown until it updates.
- **New boards** need their own `MY_HW_MODEL` arm; a target without one fails
  to compile. See the checklist in [`src/hal/board.h`](../src/hal/board.h).

## Per-board HAL headers

Each board's full pin map and feature flags (`HAS_KEYBOARD`, `HAS_TOUCH`, `HAS_GPS`,
`HAS_SD_CARD`, LoRa/FEM pins, battery config, etc.) live in a dedicated HAL header:

| Board | HAL header |
| --- | --- |
| T-Deck | [`src/hal/hw_tdeck.h`](../src/hal/hw_tdeck.h) |
| T-Deck Pro | [`src/hal/hw_tdeck_pro.h`](../src/hal/hw_tdeck_pro.h) |
| T-LoRa Pager | [`src/hal/hw_tlora_pager.h`](../src/hal/hw_tlora_pager.h) |
| Cardputer-Adv + Cap LoRa-1262 | [`src/hal/hw_cardputer.h`](../src/hal/hw_cardputer.h) |
| Heltec V4 (expansion) | [`src/hal/hw_heltec_v4.h`](../src/hal/hw_heltec_v4.h) |
| Heltec V4-R8 (Expansion Kit V2) | [`src/hal/hw_heltec_r8.h`](../src/hal/hw_heltec_r8.h) |
| Attaky Mesh Deck | [`src/hal/hw_mesh_deck.h`](../src/hal/hw_mesh_deck.h) |
| Elecrow ThinkNode M9 | [`src/hal/hw_m9.h`](../src/hal/hw_m9.h) |
| Seeed Wio Tracker L2 | [`src/hal/hw_wio_tracker_l2.h`](../src/hal/hw_wio_tracker_l2.h) |
| LilyGo T-Display P4 | [`src/hal/hw_tdisplay_p4.h`](../src/hal/hw_tdisplay_p4.h) |
| Nicolai Electronics Tanmatsu | [`src/hal/hw_tanmatsu.h`](../src/hal/hw_tanmatsu.h) |
| Elecrow CrowPanel Advance 3.5" | [`src/hal/hw_crowpanel_35.h`](../src/hal/hw_crowpanel_35.h) |
| Elecrow CrowPanel Advance 5.0" | [`src/hal/hw_crowpanel_50.h`](../src/hal/hw_crowpanel_50.h) |
| M5Stack CardputerZero + LoRa-1262 Cap (Linux) | [`src/hal/hw_cardputer_zero.h`](../src/hal/hw_cardputer_zero.h) |

## Sources

Manufacturer spec pages used to verify the table above:

- LilyGo T-Deck — <https://wiki.lilygo.cc/products/t-deck-series/t-deck/>
- LilyGo T-Deck Pro — <https://lilygo.cc/products/t-deck-pro>,
  <https://github.com/Xinyuan-LilyGO/T-Deck-Pro>, and the Meshtastic
  `t-deck-pro` / `t-deck-pro-v1_1` variants
- LilyGo T-LoRa Pager — <https://lilygo.cc/products/t-lora-pager> and <https://wiki.lilygo.cc/products/t-lora-series/t-lora-pager/>
- M5Stack Cardputer-Adv — <https://docs.m5stack.com/en/core/Cardputer-Adv>, with the Cap LoRa-1262 at <https://docs.m5stack.com/en/cap/Cap_LoRa-1262>. The LoRa and GPS pins match Meshtastic's `variants/esp32s3/m5stack_cardputer_adv`.
- M5Stack CardputerZero — <https://docs.m5stack.com/en/core/CardputerZero> and its schematic, with the Cap LoRa-1262 pin table at <https://docs.m5stack.com/en/cap/Cap_LoRa-1262>. Pins matched by EXT header position and verified on a unit (issue #155).
- Heltec WiFi LoRa 32 V4 — <https://heltec.org/project/wifi-lora-32-v4/> and <https://wiki.heltec.org/docs/devices/open-source-hardware/esp32-series/lora-32/wifi-lora-32-v4/>
- Elecrow ThinkNode M9 — <https://www.elecrow.com/thinknode-m9-meshcore-communication-terminal-with-full-keyboard-2-4inch-lcd-esp32-s3-lr1110-gps-2300mah.html>. The pin map itself came from the M9 V1.0 schematic rather than this page.
- Elecrow CrowPanel Advance 3.5" — <https://www.elecrow.com/crowpanel-advance-3-5-hmi-esp32-ai-display-for-meshtastic-320x240-ips-artificial-intelligent-screen.html>. Pins from Meshtastic `variants/esp32s3/elecrow_panel` (`CROW_SELECT == 1`) and its `elecrow-adv-35-tft` env; SD wiring cross-checked against [Elecrow's V1.0 schematic](https://github.com/Elecrow-RD/CrowPanel-Advance-HMI-ESP32-AI-Display/blob/master/3.5/schematic/ESP32%20Display%203.5%20inch%20V1.0.sch).
- Elecrow CrowPanel Advance 5.0" — pins from Meshtastic `variants/esp32s3/elecrow_panel` (`CROW_SELECT == 2`) and its `elecrow-adv1-43-50-70-tft` env, the display bus from Meshtastic device-ui's `LGFX_ELECROW70.h` and Elecrow's [5.0 factory code](https://github.com/Elecrow-RD/CrowPanel-Advance-HMI-ESP32-AI-Display/tree/master/5.0/factory_code), and the expander, buzzer and function switch from Elecrow's [V1.0 schematic](https://github.com/Elecrow-RD/CrowPanel-Advance-HMI-ESP32-AI-Display/blob/master/5.0/schematic/ESP32%20Display%205.0%20inch%20V1.0.pdf).
- Seeed Wio Tracker L2 — vendor reference firmware and device-ui configuration;
	the public pin and peripheral map is recorded in [issue #56](https://github.com/oumike/camillia-mt/issues/56).
- LilyGo T-Display P4 — <https://lilygo.cc/products/t-display-p4>,
  <https://github.com/Xinyuan-LilyGO/T-Display-P4>, and the pinned
  `lilygo_device_driver` configuration at commit
  `a47cf73e2c9d442c0f00b618749150f4482dcd0a`.
