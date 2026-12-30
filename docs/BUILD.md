# Build and Flash

Two ways to get Camillia onto a device:

1. **[Flash a release](#1-flash-a-release-easiest)** — download a `.bin` from the
   Releases page and write it to the board. No build tools, no source code.
2. **[Build from source](#2-build-from-source)** — install PlatformIO and compile
   it yourself.

Before either one, check whether your board needs a
**[USB driver](#usb-drivers)** — the ThinkNode M9 does, and on macOS it will not
show up at all without it.

---

## Before you start

You need:

- A **USB data cable**. Many cheap cables are charge-only and will look like a
  dead board.
- **Python 3** (for `esptool`, and for PlatformIO if you build from source).
- The right **USB driver** for your board — see [USB drivers](#usb-drivers).

### Find your device's port

Plug the board in, then run one of these. The port name is what you pass to
every flash and monitor command below.

| OS | Command | Looks like |
|---|---|---|
| Windows (PowerShell) | `[System.IO.Ports.SerialPort]::GetPortNames()` | `COM3` |
| macOS | `ls /dev/cu.*` | `/dev/cu.usbmodem1101` or `/dev/cu.wchusbserial110` |
| Linux | `ls /dev/tty{USB,ACM}*` | `/dev/ttyACM0` or `/dev/ttyUSB0` |

If you have PlatformIO installed, `pio device list` works the same on all three.

Most boards use the ESP32-S3's built-in USB and appear as `usbmodem` / `ttyACM`.
The **ThinkNode M9** and **Attaky Mesh Deck** talk through a separate USB-to-serial
chip and appear as `wchusbserial` / `usbserial` / `ttyUSB` instead.

---

## USB drivers

### ThinkNode M9 on macOS — driver required

The M9 does **not** use the ESP32's native USB. It routes serial through a
**WCH CH34x** USB-to-serial chip, and macOS will not give you a usable port for it
out of the box. Symptom: you plug the board in and nothing new appears in
`ls /dev/cu.*`.

Install WCH's driver:

1. Get **CH34xVCPDriver** — free on the [Mac App Store](https://apps.apple.com/app/ch34xvcpdriver/id1335343771),
   or from [wch.cn](https://www.wch.cn/downloads/CH34XSER_MAC_ZIP.html).
2. Open the app once. It asks you to enable the driver extension.
3. Approve it in **System Settings → General → Login Items & Extensions →
   Driver Extensions**.
4. Unplug and replug the M9. It should now appear as `/dev/cu.wchusbserial*`.

Check it is active:

```bash
systemextensionsctl list | grep -i ch34
```

You want a line reading `cn.wch.CH34xVCPDriver ... [activated enabled]`.

### ThinkNode M9 on Windows

Install the **CH341SER** driver from
[wch.cn](https://www.wch-ic.com/downloads/CH341SER_EXE.html) if the board shows up
in Device Manager as an unknown device. Recent Windows versions often install it
via Windows Update on their own — check for a new `COM` port first.

### ThinkNode M9 on Linux

No driver install needed; the `ch341` module ships with the kernel. Two things do
bite people:

- **Permissions.** Add yourself to the serial group, then log out and back in:
  `sudo usermod -aG dialout $USER` (`uucp` on Arch).
- **brltty.** This braille-display service grabs CH340 devices and makes the port
  vanish a second after it appears. If that happens:
  `sudo apt remove brltty` (or mask the service).

### Every other board

No driver needed on any OS — they use native USB.

---

## 1. Flash a release (easiest)

### Browser flasher

Open <https://camillia.sumat.org/#flash> in desktop Chrome, Edge, Opera, or
Brave, select the board and release, and connect it over USB when prompted. The
flasher supports the ESP32-S3 targets, the Tanmatsu, and both T-Display P4 AMOLED radio
variants. Web Serial requires HTTPS, or `localhost` during local
development.

For the T-Display P4, this installs only the ESP32-P4 application. Its onboard
ESP32-C6 runs separate ESP-Hosted firmware; provision that image with the
[T-Display P4 C6 procedure](#t-display-p4-esp32-c6-companion-firmware) when
needed.

Use the manual release-image steps below when Web Serial is unavailable. To run
Camillia alongside other firmware, see
[Installing with Launcher](#installing-with-launcher).

### Get the files

From the [Releases page](https://github.com/oumike/camillia-mt/releases), download
the `.bin` for your device:

| Device | File |
|---|---|
| LilyGo T-Deck | `camillia-mt-tdeck-vX.Y.Z.bin` |
| LilyGo T-Deck Pro | `camillia-mt-tdeck-pro-vX.Y.Z.bin` |
| LilyGo T-Lora Pager TFT | `camillia-mt-tlora-pager-tft-vX.Y.Z.bin` |
| M5Stack Cardputer + Cap | `camillia-mt-cardputer-cap-vX.Y.Z.bin` |
| Heltec V4 | `camillia-mt-heltec-vX.Y.Z.bin` |
| Heltec V4-R8 + Expansion Kit V2 | `camillia-mt-heltec-r8-vX.Y.Z.bin` |
| Attaky Mesh Deck | `camillia-mt-mesh-deck-vX.Y.Z.bin` |
| Elecrow ThinkNode M9 | `camillia-mt-m9-vX.Y.Z.bin` |
| Seeed Wio Tracker L2 | `camillia-mt-wio-tracker-l2-vX.Y.Z.bin` |
| Elecrow CrowPanel Advance 3.5 | `camillia-mt-crowpanel-35-vX.Y.Z.bin` |
| Elecrow CrowPanel Advance 5.0 | `camillia-mt-crowpanel-50-vX.Y.Z.bin` |
| LilyGo T-Display P4 AMOLED + SX1262 | `camillia-mt-p4-amoled-sx1262-vX.Y.Z.bin` |
| LilyGo T-Display P4 AMOLED + LR2021 | `camillia-mt-p4-amoled-lr2021-vX.Y.Z.bin` |
| Nicolai Electronics Tanmatsu | `camillia-mt-tanmatsu-vX.Y.Z.bin` |

These are full images — bootloader, partition table and app in one file, written
at address `0x0`.

Each target also publishes an **app-only OTA image** and a detached signature, for
updating over the air instead of over USB (for example
`camillia-mt-tdeck-pro-vX.Y.Z-ota.bin` and its `.sig`). Do not flash those over
USB with the commands below.

### Install esptool

Same on all three systems:

```
pip install esptool
```

If `esptool.py` is not found afterwards, use `python -m esptool` in its place
everywhere below.

### Flash it — macOS and Linux

Download `flash.sh` from the same release, then:

```bash
chmod +x flash.sh
./flash.sh camillia-mt-<device>-vX.Y.Z.bin <port>
```

Examples:

```bash
./flash.sh camillia-mt-m9-v4.8.4.bin /dev/cu.wchusbserial110   # macOS, M9
./flash.sh camillia-mt-tdeck-v4.8.4.bin /dev/cu.usbmodem1101   # macOS, T-Deck
./flash.sh camillia-mt-tdeck-v4.8.4.bin /dev/ttyACM0           # Linux, T-Deck
```

The port argument is optional and defaults to `/dev/ttyUSB0`, so on macOS you
almost always want to pass it.

Instead of a file name you can give the board name (for example
`./flash.sh tdeck-pro /dev/cu.usbmodem1101`); `flash.sh` then picks the newest
`camillia-mt-tdeck-pro-vX.Y.Z.bin` in the current directory. It only ever
writes a merged factory image: an `-ota.bin` or a `.pio` `firmware.bin` is
refused, because written at 0x0 it would replace the bootloader.

### Flash it — Windows (PowerShell)

`flash.sh` is a shell script and does not run on Windows. Run esptool directly —
this is exactly what the script does:

```powershell
esptool.py --chip auto --port COM3 --baud 921600 `
    --before default_reset --after hard_reset `
    write_flash -z 0x0 camillia-mt-<device>-vX.Y.Z.bin
```

The backtick `` ` `` is PowerShell's line-continuation character. To keep it on one
line, drop the backticks and the line breaks.

Replace `COM3` with your port.

### T-Display P4 ESP32-C6 companion firmware

The main factory image above updates only the ESP32-P4. WiFi and Bluetooth run
on the onboard ESP32-C6 through ESP-Hosted, and the C6 has its own 4 MB flash.
Each release therefore also includes
`camillia-mt-tdisplay-p4-c6-esp-hosted-v2.12.13.bin`.

The C6 is not updated by Camillia OTA. Provision it separately through the
board's dedicated **3.3 V UART** connector:

1. Power the T-Display P4 normally and connect a 3.3 V USB-to-UART adapter:
   adapter TX to board RX, adapter RX to board TX, and GND to GND. Never use
   5 V UART logic.
2. Hold the coprocessor BOOT button, tap its RESET button, then release BOOT.
3. Run:

```bash
./scripts/flash-tdisplay-p4-c6.sh <c6-uart-port> \
  camillia-mt-tdisplay-p4-c6-esp-hosted-v2.12.13.bin
```

4. Tap the coprocessor RESET button and reboot the ESP32-P4.

The C6 file is an ESP-Hosted application image, not a merged image: it has no
bootloader or partition table. The script first reads the C6's own partition
table, writes the image into its app partition (the factory partition, or
`ota_0`) and blanks `otadata` so the C6 boots it. The C6's bootloader and
partition table are left as they are. If the C6 has no valid partition table,
or the image does not fit, the script stops without writing anything. Do not
write the file at 0x0 by hand.

The C6 image version must match the ESP-Hosted host libraries in the P4
toolchain. Do not substitute LilyGO's ESP-AT image; Camillia uses Arduino's
transparent `WiFi` API over ESP-Hosted.

### Erasing first (optional, destructive)

A plain flash keeps your settings, channels and the node's identity key. Erasing
throws all of that away — your node gets a **new identity**, and peers that stored
your old public key will no longer match it. Only erase to test first-boot
behaviour, not to update a device.

macOS / Linux:

```bash
./flash.sh --erase camillia-mt-<device>-vX.Y.Z.bin <port>
```

Windows (PowerShell):

```powershell
esptool.py --chip auto --port COM3 --baud 921600 `
    --before default_reset --after no_reset erase_flash
```

...then run the normal flash command.

### Watch it boot

```
pio device monitor --port <port> --baud 115200
```

Or any serial terminal at **115200 baud** — PuTTY on Windows, `screen <port> 115200`
on macOS/Linux.

### Installing with Launcher

[bmorcelli's Launcher](https://bmorcelli.github.io/Launcher/) keeps several
firmwares on one device and starts the one you pick. Camillia runs under it,
with these differences from a USB install:

- **Install** from Launcher's **OTA** menu on boards where its online catalog
  lists Camillia. Otherwise download the merged image
  (`camillia-mt-<device>-vX.Y.Z.bin`, not the `-ota.bin`) and install it from
  Launcher's SD card menu or its web interface.
- **Update through Launcher** the same way. Camillia recognises Launcher's
  partition layout and does not update itself there, because the slot it would
  write may hold another app; the Config screen and web config say so.
- **A USB flash removes Launcher.** The browser flasher and `flash.sh` write
  Camillia's own partition table, and Launcher and every app it installed are
  gone.
- **Settings do not carry over** between a Launcher install and a USB install,
  in either direction: the two layouts keep NVS in different places. Export the
  config first and import it afterwards
  ([USE.md](USE.md#backing-up-settings)); the export carries the node's
  identity key.
- **NVS is shared.** Launcher's 20 KB NVS partition holds Launcher's settings
  and every installed app's alongside Camillia's, so a busy mesh has less room
  for the node table. Camillia's **Factory Reset** clears only Camillia's own
  data there. Launcher's web interface can read and edit NVS, including
  Camillia's channel keys and the node's private key, and formatting NVS from
  Launcher wipes them.
- **Back up before you format NVS or reflash.** From a checkout of this
  repository, `scripts/backup.sh` (needs esptool) reads the partition table
  off the device, so its backup holds Launcher, every installed app and the
  shared NVS; `--restore` writes all of it back.
- **T-Display P4:** the ESP32-C6 still needs the matching ESP-Hosted image
  ([above](#t-display-p4-esp32-c6-companion-firmware)); Launcher does not
  install it.

---

## 2. Build from source

### Install PlatformIO

You need Python 3 first, then PlatformIO Core.

**Windows (PowerShell)**

```powershell
winget install Python.Python.3.12
pip install -U platformio
```

If `pio` is not recognised afterwards, it is installed but not on your PATH.
Either use the full path:

```powershell
& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run -e tdeck
```

...or add it permanently:

```powershell
[Environment]::SetEnvironmentVariable(
    "Path",
    "$env:Path;$env:USERPROFILE\.platformio\penv\Scripts",
    "User")
```

Then open a new PowerShell window.

**macOS**

```bash
brew install python
pip3 install -U platformio
```

**Linux**

```bash
sudo apt install python3 python3-pip python3-venv   # Debian/Ubuntu
pip3 install -U platformio
```

On any OS you can instead install the
[PlatformIO IDE extension](https://platformio.org/install/ide?install=vscode) for
VS Code, which bundles Core and gives you build/upload buttons.

Everything else — toolchains, libraries, board files — PlatformIO downloads by
itself on the first build. Expect that first build to take a few minutes.

### Get the source

```
git clone https://github.com/oumike/camillia-mt.git
cd camillia-mt
```

### Build (no flashing)

Pick the environment for your board:

| Device | Environment |
|---|---|
| LilyGo T-Deck | `tdeck` |
| LilyGo T-Deck Pro | `tdeck-pro` |
| LilyGo T-Lora Pager TFT | `tlora-pager-tft` |
| M5Stack Cardputer + Cap | `cardputer-cap` |
| Heltec V4 | `heltec-v4` |
| Heltec V4-R8 + Expansion Kit V2 | `heltec-r8` |
| Attaky Mesh Deck | `mesh-deck` |
| Elecrow ThinkNode M9 | `m9` |
| Seeed Wio Tracker L2 | `wio-tracker-l2` |
| Elecrow CrowPanel Advance 3.5" | `crowpanel-35` |
| Elecrow CrowPanel Advance 5.0" | `crowpanel-50` |
| LilyGo T-Display P4 AMOLED + SX1262 | `p4-amoled-sx1262` |
| LilyGo T-Display P4 AMOLED + LR2021 | `p4-amoled-lr2021` |
| Nicolai Electronics Tanmatsu | `tanmatsu` |

The M5Stack CardputerZero is not a PlatformIO env; it builds with
`linux/build.sh` (see [M5Stack CardputerZero](#m5stack-cardputerzero-linux)).
The command is identical on Windows, macOS and Linux:

```
pio run -e tdeck
```

### Build and flash

```
pio run -e tdeck -t upload
```

PlatformIO usually finds the port on its own. If it picks the wrong one:

```
pio run -e tdeck -t upload --upload-port COM3            # Windows
pio run -e tdeck -t upload --upload-port /dev/cu.usbmodem1101   # macOS
pio run -e tdeck -t upload --upload-port /dev/ttyACM0    # Linux
```

For the **M9**, erase and flash in a single step — use `upload_erase`, not the
separate `erase` target (see [ThinkNode M9](#thinknode-m9) below):

```
pio run -e m9 -t upload_erase
```

### Serial monitor

```
pio device monitor
```

Add `-e <env>` to use that environment's baud rate, or `--port` / `--baud` to set
them by hand. Exit with `Ctrl+C`.

### Unit tests

Run from the repository root on macOS or Linux. No device, ESP32 toolchain,
network service, or PlatformIO is needed for the host runner; it uses a C++17
compiler (`c++` by default, or set `CXX=clang++`).

```bash
bash tests/run.sh
SANITIZE=1 bash tests/run.sh
python3 -m unittest discover -s tests -p 'test_*.py' -v
```

The first command runs all C++ suites with warnings treated as errors.
`SANITIZE=1` additionally enables AddressSanitizer and UndefinedBehaviorSanitizer,
with undefined behavior treated as a fatal failure. It requires a compiler with
those runtimes (Apple Clang and the Clang installed on GitHub's Ubuntu runners
support them). The Python standard-library tests exercise the runner itself:
discovery, selection, compilation/runtime failures, and sanitizer enforcement.

The same C++ suites also run through PlatformIO's Unity runner:

```bash
pio test -e native
```

For a focused run, select one or several suite names:

```bash
bash tests/run.sh test_mesh_proto test_admin_proto
SANITIZE=1 bash tests/run.sh test_utf8_utils
pio test -e native -f test_mesh_proto
```

| Area | Coverage |
|---|---|
| Mesh protocol | Golden wire fixtures, text/DM/admin envelopes, NodeInfo, position, telemetry, neighbors, traceroutes, MQTT envelopes and location-sharing policy; truncated/malformed inputs and output capacity boundaries |
| Channel/routing policy | Public PSKs, AEAD channel hashes, per-channel hop budgets, position precision, relay/duplicate rules and signature acceptance policy |
| Admin and chat-server clients | Read-modify-write, credential/confirmation gates, transport failures, reply matching, timeouts, retries, discovery, cursor gaps, mode changes and timer rollover |
| Admin and chat-server codecs | Golden encodings, unknown-field preservation, malformed/truncated frames, passkey sizes, maximum messages and bounded outputs |
| Cryptographic utilities | SHA-256 known-answer and streaming/padding vectors, HMAC vectors and ACK proof binding/extraction |
| Names and text | Base64 standard/URL-safe keys, UTF-8 byte boundaries, name-cache eviction, key pinning, node eviction and spell suggestions |
| Display/log utilities | Clock formats and parsing, node labels, web-theme contrast, map tile paths/filenames and PNG structure checks, wardrive CSV formatting and throttling |
| Battery logic | T-Deck ADC-path sampling, calibration, voltage curve, filtering, hysteresis, missing samples and timer rollover with a fake ADC/clock |

These are **unit tests, not hardware acceptance tests**. They compile the real
modules, replacing only the necessary external boundaries. The mesh protocol
suite uses crypto stand-ins: it does not validate AES, Curve25519, PKI encryption
or XEdDSA signing/verification. Map tests do not mount storage or decode PNG
pixels. NVS/config persistence, radio/BLE/WiFi drivers, other boards' battery
drivers, and rendered LVGL/e-paper behavior still require integration or
hardware checks.

Tests live in `tests/test_*.cpp`. Each needs a matching
`tests/native/test_<name>/test_main.cpp` wrapper; `tests/run.sh` rejects missing
wrappers and native-only suites so the two runners cannot silently diverge.
The native wrapper reports the suite's checks as one Unity test. Source
dependencies belong in the test's `// test-deps:` line and the native source
filter (or a suite-local source wrapper for modules needing link-time fakes).
Minimal header stand-ins are in `tests/host`.

GitHub **Build** runs the Python runner tests and all C++ suites with sanitizers
before allowing the firmware build job to start, then checks the native runner
before compiling board environments. **Release** runs the same checks before
building or signing. Neither local unit-test command flashes a device.

### Helper script (macOS and Linux only)

`scripts/build-upload-monitor.sh` builds, uploads and opens the monitor in one go:

```bash
./scripts/build-upload-monitor.sh --tdeck
./scripts/build-upload-monitor.sh --m9 --erase
```

Run it with no flags to get a device picker.

| Flag | Environment |
|---|---|
| `--tdeck`, `-t` | `tdeck` |
| `--tdeck-pro`, `-p` | `tdeck-pro` |
| `--debug`, `-d` | `tdeck-debug` (no such env in `platformio.ini` today — this flag will fail) |
| `--cardputer`, `-C` | `cardputer-cap` |
| `--pager`, `-P` | `tlora-pager-tft` |
| `--heltec`, `-H` | `heltec-v4` (either orientation) |
| `--heltec-r8`, `-R` | `heltec-r8` (either orientation) |
| `--mesh-deck`, `--attaky`, `-M` | `mesh-deck` |
| `--m9`, `-9` | `m9` |
| `--wio-tracker-l2` | `wio-tracker-l2` |
| `--crowpanel-35` | `crowpanel-35` |
| `--crowpanel-50` | `crowpanel-50` |
| `--p4-amoled-sx1262` | `p4-amoled-sx1262` |
| `--p4-amoled-lr2021` | `p4-amoled-lr2021` |
| `--tanmatsu` | `tanmatsu` |
| `--cardputer-zero`, `-Z` | CardputerZero app: `linux/build.sh --deb` (starts Docker on macOS if needed and closes it after the build if no other containers are running), then installs the `.deb` over ssh with `apt-get`. Docker already open is left alone. Host from `--cz-host=user@host`, else `$CAMILLIA_CZ_HOST`, else `mike@basil`; needs key auth and passwordless sudo. No monitor. With `--just-build`, builds only |
| `--erase`, `-E` | erase flash before a clean build/upload (M9 uses `upload_erase`) |

Windows users: run the three `pio` commands above instead, or use WSL.

---

## Contributing and releasing

Every change goes in through a pull request into `main`; nothing is pushed to
`main` directly.

1. Branch from an up-to-date `main` and open a PR into `main`. Keep it a
   **draft** while you are still working on it.
2. CI builds every environment on each push to the PR (the **Build** check).
3. Write the PR description for the people who will use the change: what it
   does, which boards it affects, how it was tested, and anything the release
   notes must mention. The release notes are written from it.
4. When it is done, mark it ready: `gh pr ready <number>`.

Optionally, audit it first:

```bash
./scripts/release.sh --audit --pr <number>                # build every board + Claude review
./scripts/release.sh --audit --pr <number> --skip-builds  # review only
```

The audit runs in a temporary worktree (your checkout is not touched), posts its
report as a PR comment, and exits non-zero on a failed build or a blocking
finding. It builds the PR's code, build scripts included, on your machine, so a
PR from a fork is refused unless you pass `--allow-fork` after reading its diff.

**Releasing** (maintainers) is one PR at a time, from a clean working tree:

```bash
./scripts/release.sh             # the only ready PR, or a menu if there are several
./scripts/release.sh --pr 106    # a particular PR
./scripts/release.sh --dry-run   # everything up to the merge, then stop
```

The script checks that the PR's Build check passed and that it merges cleanly,
drafts release notes from the PR for you to accept, edit or reject, merges it,
commits the notes to `main`, and dispatches the GitHub release workflow, which
builds, signs and publishes. The notes end with a link to the PR. If a run fails
after the merge, `--pr <number>` resumes it. `--from-main` releases `main`
without a PR, for emergencies.

Releases are cut from `main` (alphas from `main` or `alpha`); the release
workflow refuses to sign from any other branch. Re-cutting a version that is
already tagged replaces its published release, so the script asks first, and
an unattended run needs `--force`. The old release and tag are only removed
once the new images are built, signed and verified.

`--build-local` builds, signs and publishes from your machine instead. It needs
a clean working tree and the release signing key, `ota_signing_key.pem` (or
the file named by `OTA_SIGNING_KEY_FILE`), which must match the committed
`src/ota_signing_pubkey.h`. A missing or different key is an error.
`--new-signing-key` overrides that to create or rotate the key on purpose;
every device in the field then needs a USB reflash to take later updates.

**Builds without a release.** To get release-style images without releasing
anything, build them into `dist/` on your machine. Use this for another
download site, or for a one-off build for someone:

```bash
./scripts/release.sh --dist-only                       # every board
./scripts/release.sh --dist-only --only tdeck,m9       # just these boards
./scripts/release.sh --dist-only --version 6.0.2+bob   # name the build
```

It builds the working tree as it stands, uncommitted changes included. It uses
the release's own build, merge and checks, but it never commits, tags, pushes
or talks to GitHub. Each run replaces `dist/`. Besides the images, it writes
`BUILD-INFO.txt` (version, commit, boards and uncommitted files) and
`SHA256SUMS`.

- **Version.** On the tagged release commit with nothing changed, the images
  carry `VERSION` (e.g. `v6.0.2`). Otherwise they get build metadata:
  `v6.0.2+<commit>`, with `.custom` added when uncommitted changes went in.
  The file names leave out the `+` metadata so they match a GitHub release
  (`camillia-mt-tdeck-v6.0.2.bin`). The full version is still built into the
  firmware and recorded in `BUILD-INFO.txt`.
  `VERSION` is put back afterwards, even if the build fails or is interrupted.
  Name special builds with `+`, never `-`. The firmware treats anything after
  a `-` as an alpha, and a device on the Auto release channel then follows the
  alpha track. A `+` build stays on stable and is offered the next release as
  usual.
- **Signing.** If `ota_signing_key.pem` (or the file named by
  `OTA_SIGNING_KEY_FILE`) is present, the OTA images are signed,
  after checking that the key matches `src/ota_signing_pubkey.h`. Without the
  key they are left unsigned, with no `.sig` files. A build is refused if
  `src/ota_signing_pubkey.h` has been edited, because devices running it would
  reject every official update.
- **Toolchain.** It needs the full PlatformIO setup described above. The first
  run installs esptool 4.11.0, the version the release workflow uses, into
  `~/.cache/camillia-mt/`. Each board takes a few minutes from clean;
  `--no-clean` reuses the existing `.pio` output.

---

## Build settings

| Setting | Value |
|---|---|
| Platform | Existing targets: `espressif32@7.0.1` / Arduino 2.0.17. T-Display P4 and Tanmatsu only: pioarduino `55.03.312-1` / Arduino 3.3.12 / ESP-IDF 5.5.5 |
| Framework | Arduino |
| Flash | 16 MB, dual-slot OTA partitions (8 MB on Cardputer). Mesh Deck, Heltec V4 and the CrowPanels use `partitions_16mb_fs.csv`. Wio Tracker L2, T-Display P4 and Tanmatsu use `partitions_16mb_wio.csv` with **6 MB app slots** because files live on SD_MMC |
| PSRAM | Enabled where fitted; T-Display P4 uses 32 MB 200 MHz hex PSRAM, Cardputer has none |
| Upload speed | Per env: 115200 (T-Deck), 921600 or 1500000 on the others |

---

## Troubleshooting

**No port appears at all.** Check the cable is a data cable, then check
[USB drivers](#usb-drivers) — on macOS with an M9 this is almost always the
missing CH34x driver.

**The board must be in download mode to flash.** Most boards are put there
automatically over USB. On the T-Deck you may need to hold the trackball button
while pressing reset. The Wio Tracker L2 uses native USB-CDC and may need its
DFU/download-mode gesture first.

**Upload fails partway, or the port disappears mid-flash.** Try a lower speed:
add `--upload-port` plus `--upload-speed 115200`, or a different USB port/cable.

**The device flashes fine but the serial monitor is silent.** Make sure you are on
the right port — boards with a USB-serial bridge (M9, Mesh Deck) expose a
different port than native-USB boards. Baud is 115200.

**Permission denied on the port (Linux).** You are not in the `dialout` group —
see [Linux drivers](#thinknode-m9-on-linux).

**`[patch_radiolib_lr11x0] NOT patched - run the build once more`.** Harmless on a
fresh checkout: the patch ran before PlatformIO had downloaded RadioLib. Build
again and it lands.

After flashing, the device boots straight into the firmware. The T-Display P4
is the exception: provision its C6 companion image as described above.

---

## Board-specific notes

### Patched libraries

Four `pre:` scripts rewrite third-party sources in `.pio/libdeps` before a build.
PlatformIO gives every environment its own copy, so a patch only reaches the env
that lists the script.

- `tools/patch_lgfx_dmadesc.py` — SPI display envs. The P4 DSI target does not
  use this patch. LovyanGFX and M5GFX (which
  vendors the same file) free the SPI DMA descriptor array before allocating its
  replacement, record the new size whether or not the allocation succeeded, and
  then dereference the result without a null check. Under memory pressure that
  turns a 12-24 byte allocation failure into `StoreProhibited` at `EXCVADDR
  0x00000004` inside `Bus_SPI::_setup_dma_desc_links`, permanently — the stale
  size stops it ever retrying. The patch allocates before freeing and bails out
  when there is nothing usable, so a failure drops a frame instead. See #49 for
  the memory budget that causes the failure in the first place.
- `tools/patch_radiolib_lr11x0.py` — `m9` only; see the ThinkNode M9 notes below.
- `tools/patch_pubsubclient_topiclen.py` — every firmware env. Makes
  PubSubClient check an incoming PUBLISH's topic length against the bytes
  received, so a malformed packet cannot overflow its buffer.
- `tools/patch_audio_driver_codecs.py` — `tlora-pager-tft`, `wio-tracker-l2`
  and the T-Display P4. Trims arduino-audio-driver to the ES8311 path to save
  flash.

All four are idempotent. The LovyanGFX patch accepts `Bus_SPI.cpp` (LovyanGFX up
to 1.2.27) or `Bus_SPI.inl` (later releases and M5GFX), with either descriptor
type. Once the graphics library is in `.pio/libdeps`, it fails the build if that
source is missing, no longer matches, or is only partially patched. The RadioLib
patch still only warns on version drift. If you see `NOT patched - run the build
once more` on a fresh checkout, the library had not been fetched yet; build again.

### LilyGo T-Display P4 AMOLED

- These are the only ESP32-P4 and Arduino 3.x targets. Their platform and
  LovyanGFX 1.2.30 pins are environment-local; all S3 environments remain on
  `espressif32@7.0.1` and Arduino 2.0.17.
- V1.0 boards report an ECO2 boot ROM and require the `esp32p4_es` SDK profile
  at 360 MHz. The build scripts isolate its PlatformIO packages under
  `~/.platformio-p4` so the S3 environments cannot replace its Arduino 3.x
  framework or RISC-V compiler.
- The 4.1-inch AMOLED uses RM69A10 over two-lane MIPI-DSI at 568x1232 with
  RGB565 framebuffers. GT9895 touch is scaled from its 1060x2400 raw range.
- Fresh installs start in the panel's native portrait orientation. Config →
  **Orientation** and Web Config → **Orientation** can switch between landscape
  and either portrait direction; the saved choice takes effect after reboot.
- WiFi uses the ESP32-C6 over four-bit SDIO on GPIO18/19/14-17. The Arduino P4
  framework's prebuilt ESP-Hosted configuration matches those pins. The C6
  enable/reset signal is on XL9535 rather than the framework's direct reset
  GPIO, so recovery from a wedged coprocessor requires a C6 or board reset.
- The SX1262 and LR2021 variants share SPI2, chip select, busy, reset and IRQ
  wiring. Reset and IRQ are on XL9535, so Camillia uses a P4-specific RadioLib
  HAL to bridge those signals. The LR2021 target also programs its internal
  DIO6/7/8/10 RF paths. Both select the internal antenna through SKY13453.
- The microSD slot runs four-bit SD_MMC. BQ27220 voltage and SOC are read
  directly. The optional TCA8418 keyboard is runtime-detected; the on-screen
  keyboard remains present when the accessory is detached.
- The ESP32-P4 factory image and ESP32-C6 companion image are separate release
  assets. P4 OTA cannot update the C6.

> **Hardware verification pending.** A successful compile is not evidence that
> AMOLED timing, touch orientation, hosted WiFi, LoRa TX/RX, SD, battery, or the
> optional keyboard works on a physical unit. Record serial logs or measured
> behavior before marking any of those complete.

### Nicolai Electronics Tanmatsu (tanmatsu)

- Built with the same isolated P4 toolchain as the T-Display P4:
  `PLATFORMIO_CORE_DIR="$HOME/.platformio-p4" pio run -e tanmatsu`.
  Releases include it (since v6.3.5), with OTA.
- Camillia replaces the badge.team launcher. To restore it, flash the launcher
  again from <https://tanmatsu.cloud>.
- The ESP32-C6 keeps its shipped firmware. Wi-Fi and LoRa both go through it
  over ESP-Hosted. Turning Wi-Fi off leaves the hosted link up
  (`-Wl,--wrap=hostedDeinitWiFi`) because the C6 cannot be re-attached over
  SDIO once torn down.
- BLE keyboards are not supported here yet: NimBLE-Arduino 1.x needs an on-chip
  Bluetooth controller.

> **Hardware status:** run on one unit. Display, keyboard, Wi-Fi and LoRa RPC
> were tuned against it (TX is capped at 20 dBm because it stopped receiving at
> 22). SD and battery readings have no recorded measurements.

### M5Stack CardputerZero (Linux)

The CardputerZero runs Debian on a Raspberry Pi CM0, so it gets a Linux program
rather than a firmware image, and nothing is flashed. `linux/` compiles the
shared firmware (`src/main_lvgl.cpp` and the modules it uses) for Linux as
`DEVICE_CARDPUTER_ZERO` with `PLATFORM_LINUX` set, over stand-ins for the
Arduino and ESP-IDF APIs in `linux/app/`. The result, `camillia`, is the same
interface as the Cardputer ADV build, started from the Zero's launcher.

**Build** (Docker, any host that can run `linux/arm64` containers; native on
Apple Silicon): `linux/build.sh`. It builds a Debian 13 image, fetches the
library versions `platformio.ini` pins, and writes `linux/build/camillia` (and a
stripped copy for the device).

**Install:** `linux/build.sh --deploy user@host --install` copies the LCD and
desktop apps and `linux/install/` to `~/camillia/` on the Zero and runs
`sudo ~/camillia/install.sh`, which installs them, their launcher wrapper,
icon and `camillia.desktop` into `/usr/share/APPLaunch` and restarts the
launcher. If a development build from before v6.7.0 installed the old
`camillia-czero` radio service, it removes that too.
The user who starts the app needs the `spi`, `gpio`, `i2c`, `dialout`, `video`
and `input` groups; the installer warns about any that are missing.
`sudo ~/camillia/install.sh --remove` undoes it and keeps the data. Close the
stock Cap LoRa-1262 and meshterm apps first: two programs cannot share the
radio. Releases reach users through M5Stack's app store, so the firmware's OTA
update settings are hidden on this board.

**Package:** `linux/build.sh --deb` also writes
`dist/camillia-cardputer-zero-<VERSION>_arm64.deb` (CPack, from
`linux/CMakeLists.txt`). It installs the same files under
`/usr/share/APPLaunch` and depends on the GTK 3 and gtkmm libraries the
desktop app uses, which apt brings in; install it on the Zero with
`sudo apt install ./camillia-cardputer-zero-<VERSION>_arm64.deb`, after
`sudo ~/camillia/install.sh --remove` if a development install is there. The
package version is `VERSION` without its `v`. `release.yml` builds it on an
arm64 runner and attaches it to each release; `build.yml` builds it on every PR.

**App Store:** the listing is `linux/packaging/app-builder.json` (package
`camillia`, "Camillia for Meshtastic", share code `CMLA`), with its icon and
320x170 screenshots under `linux/packaging/store/`. A store screenshot is a
copy of `/dev/fb0` (RGB565, 640-byte stride) converted to PNG at 1:1.
Publishing uses M5Stack's `czdev` from
[AppBuilder](https://github.com/CardputerZero/AppBuilder). `release.yml`'s
`app-store` job does it after every stable release: it signs in with the
`store` environment's `CZDEV_CREDENTIALS` secret (the maintainer's
`~/.czdev/credentials`, restricted to `main`), syncs the maintainer's
`packages` fork and runs `czdev publish` on the release's .deb. If that token
is revoked, run `czdev login` and update the secret with
`gh secret set CZDEV_CREDENTIALS --env store < ~/.czdev/credentials`. To
publish by hand, from `linux/packaging/`, run `czdev login` once, then
`czdev publish --deb <path to the release .deb>`. It checks the package and the
listing against the store's policy, uploads the .deb and opens a pull request
on `CardputerZero/packages`. The first release of a package also needs a video
of the app running on the device posted on that pull request.
`czdev publish --meta-only` updates the listing alone.

**Data** lives in `~/.config/camillia-app` (or `$CAMILLIA_HOME`): `nvs/` holds
what Preferences keeps in NVS on other boards, `fs/` what they keep on SD or
flash, and `app.log` the last run's log. With node archiving on, dropped nodes
go to `fs/camillia/nodes_archive.csv`.

**What the system provides:**

- **Wi-Fi** is the Zero's own connection (NetworkManager); the firmware's Wi-Fi
  switch only decides whether Camillia uses it. Web config shows the network
  but cannot add, switch or forget one, and config import skips Wi-Fi networks.
- **Web config** is served on port **18765**, not 80, alongside chat. Turning it
  on from the Config screen shows the address and a note about the port.
- **Bluetooth keyboards** pair through BlueZ, from the usual config row.
- **GPS** is the Cap's L76K on `/dev/serial0` at 115200.
- **Battery** percent, voltage and charging come from the `bq27220` gauge in
  `/sys/class/power_supply`; the OS handles low-battery shutdown.

**Keys** are the Cardputer ADV's, plus:

- **Esc** goes back; **Esc twice** quickly goes Home; **Esc held 3 s** quits
  to the launcher, with a countdown ring from 0.5 s.

**Desktop app:** the Pi desktop's **Radio** menu entry starts `camillia-gtk`,
the GTK app below, through `camillia-launch --desktop`, which keeps its log in
`app.log` as it does the LCD app's. The package keeps the menu entry in
`/usr/share/camillia/` (the store allows nothing in
`/usr/share/applications`), and each start of either app copies it to
`~/.local/share/applications`, with `camillia-radio.menu` (to
`~/.config/menus/applications-merged`) and `camillia-radio.directory` (to
`~/.local/share/desktop-directories`), which put it in a **Radio** submenu, made
if no other app has made it. A lock on `~/.config/camillia-app/.lock` keeps
one copy of Camillia running.

**Desktop window:** the build also makes `camillia-desktop` (`CZERO_DESKTOP=1`),
the LVGL interface in a window, which `camillia-gtk` replaced as the desktop
app. Neither the installer nor the .deb installs it: they put a
`camillia-desktop` link to `camillia-gtk` in its place, so a menu entry copied
by an earlier version opens the new app. It runs in a resizable SDL2 window
(800x480 minimum, `CZERO_WINDOW_MAX_W/H` maximum) instead of on the LCD. A
settled resize resizes the panel and LVGL display and rebuilds the UI
(`czeroFollowWindow()`); the mouse is the touch panel (`HAS_TOUCH`) and the
wheel scrolls. It uses the Tanmatsu's large-screen layout: `UI_TANMATSU_LAYOUT`
(`hal/board.h`) is on for the Tanmatsu and this build and gates UI-only code,
while the Tanmatsu's hardware stays on `DEVICE_TANMATSU`. `UI_COORD_SCALE` is 2
(`hal/ui_coord_shim.h`), so the 400x240 layout is drawn from 2x fonts.
`MSG_CHARS` stays at the LCD's value because both binaries share the saved
history in `~/.config/camillia-app`. `Panel_CzeroFb` draws into
memory that `linux/app/czero_window.cpp` shows, and keys come from the window,
not the keypad's evdev device. The LCD binary has no window code.
- Outside text entry the number row works like the T-Display P4's F-keys:
  **1** Home, **2** Chat, **3** Nodes, **4** Tools, **5** Config,
  **0** Help, and **6** opens or closes Quick settings.

**GTK app (issue #180):** `camillia-gtk`, the desktop app, is a native GTK 3
app: the mesh core (`src/core/`) on a thread of its own behind a GTK window,
with no LVGL. Its three views, Home, Chats and Nodes, are switched in the
header bar or with Ctrl+1, Ctrl+2 and Ctrl+3, and Ctrl+Q quits.
- **First start:** with nothing saved yet, Camillia asks over its window, as
  the LVGL apps' setup does, for the long name, the short name (made from the
  long name when left empty), the region (US until another is picked) and the
  device role (Client (mute) until another is picked). Until it is answered
  the node does not announce itself. Save keeps the answers and restarts
  Camillia, on Long Turbo in the US, as Meshtastic 2.8 sets up a new US node.
  Import Config takes a saved config's settings, channels and keys instead;
  one the LVGL apps exported is offered first. A name too long to be held is
  marked and Save waits; settings that cannot be saved are said so, and Save
  can be tried again. Quit, Escape or Ctrl+Q quits, and the next start asks
  again.
- **Home:** the LVGL apps' home dashboard, laid out for a window, and the view
  it opens on: the date with the GPS (unless it is off), network and battery
  (where there is one) icons; the node's name, clock, ID, short name, version
  and role; the weather while its reading is under two hours old; the Channel
  Util and SNR / RSSI charts; the nodes heard most recently and longest ago
  since it started; and up to three messages not read yet, newest first. A
  conversation whose messages have all been pushed out by newer ones (sixteen
  are kept) shows as its count of new messages instead. A click on a chart, a
  node list, the weather or a message opens the chart, Nodes, Weather or the
  conversation. Only while it is shown does the core check its status, once a
  second, sending it when it changes.
- **Chats:** the channels and direct messages: a sidebar with a section for
  each, unread counts, and a conversation with day headers, links, replies,
  reactions, decoded MECP and delivery marks, and a composer that sends text,
  replies and reactions. Right-click a message to copy it or its link, reply or
  react (Other… opens GTK's emoji chooser), see its Message Info, or reach the
  sender's Traceroute, Message, Request Node Info, Request Position and Ignore;
  right-click a direct message conversation to delete it. The button
  at the left of the header bar, or Ctrl+N, starts a conversation: it lists
  the nodes heard, in the Nodes view's order, with a search by name, short
  name or ID, and Enter, Message or a double-click opens the conversation with
  the node picked, the one already held if there is one. Escape clears the
  search, then closes it. A direct
  message to a node whose key has not been heard fails and asks the node for
  it. Direct messages have no replies or reactions, because the DM store keeps
  neither.
- **Nodes:** the node list as a table in the core's order (favorites first),
  sortable by name, last heard, hops, SNR, distance or battery, with what is
  not known last either way. Type, or press Ctrl+F, to search by name, short
  name or ID. Beside it are the selected node's link, position, device and
  environment readings; in a narrow window they slide over the table when a
  row is clicked, and close with × or Esc. Message, or a double-click, opens the conversation with
  the node. The star, the ⋮ button and a right-click favorite it, ignore it,
  delete it (also the Delete key) or ask it for its node info or position.
  Traceroute, in the same menus, sends one to the node and shows how it goes
  in a dialog: when it is acknowledged, then the path both ways, each hop with
  its SNR (or over MQTT), or why it failed; with no reply in 45 seconds it
  says so. Another traceroute takes the dialog over. Locate…, in the same
  menus while the node has a position, shows it on Node Map's map (below) at
  zoom 13, under a pin that follows it as it moves; H centres it again and
  Space goes back to zoom 13. Line of Sight, in the
  same menus while both nodes have a position, fetches the terrain between
  them from the elevation server and shows whether it is in the way: the
  verdict, the path drawn side on under the line between the antennas, and
  the distance, bearing, antenna height and frequency, or why there is none.
  Refresh (F5) fetches again. Remote Admin…, in the same menus for a node on
  the admin peer list that has not refused this one, opens a terminal on it
  ([ADMIN_TERMINAL.md](ADMIN_TERMINAL.md)): the session the web config
  page's terminal drives too, with the command table beside it (Help, F1 or
  `help`), the last 8 commands on Up and Down, and Escape to clear the line,
  then close the window, which leaves the session open. As on the device, the
  favorites are asked once a start whether they take administration from this
  node; not while licensed. Share sends a named
  node's node info once, as that node and zero-hop, so the nodes in range
  learn it; one node every 5 seconds.
  A node advertising a new encryption key is marked, and Review, beside its
  details or in the ⋮ menu, shows the new key and the one held, in base64,
  and whether the new one came signed by itself. Accept takes the new key;
  Reject keeps the old one and is not asked about that key again until
  Camillia restarts. The conversation with the node says so too, with the
  same Review, and a note under the header bar says when one comes, at most
  every 30 seconds.
  With Show Archived Nodes on (Preferences, Data), the nodes in the archive
  follow the others, dimmed and in italics, newest archived first, with when
  they were archived and last heard, whether their key was kept and their
  position. Restore, beside them or in their menu, puts one back on the node
  list as it was archived; a full list drops the node heard longest ago that
  is not a favorite to make room, and with every node a favorite it says so.
- **Check Chat Server**, in the menu at the right of the header bar: asks the
  chat server for the messages missed here, or looks for one when none has
  been found. What it sends arrives in the conversations; how the request went
  shows in a bar under the header bar.
- **Announce**, in the same menu: sends this node's NodeInfo now, with its
  position (when it shares one) and its telemetry, as Announce on the LVGL
  Tools screen does. The bar under the header bar says it is queued; while
  the radio is not running, or for 30 seconds after the last, it says why
  nothing was sent instead.
- **MECP**, in the same menu: the LVGL Tools screen's MECP form. It sends a
  coded message on a channel: its severity, one or two codes, how many
  people, a note and, unless told not to, this node's position and the time.
  A MAYDAY is asked about first. It also starts the beacon, asked about
  first: a MAYDAY B01 with the position and time, sent at once and then every
  5 minutes, every 15 after 6 hours and every 30 after a day, or a drill of
  three routine D01 B01s that ends itself five minutes after its third. While
  one runs, a bar under the header bar says how many have gone and when the
  next goes, with Stop, which asks first for a MAYDAY. Stopping sends its
  cancel, B03 (a drill's D03 B03). With no radio the form does not open, and
  quitting Camillia ends the beacon without its cancel.
- **Live Feed**, in the same menu: the traffic this node sends and hears as
  it happens, newest first, as the LVGL Tools screen's Live feed shows it:
  each line in words with its time, coloured by its kind, errors in red.
  Filter (F) shows one kind (text, DMs, position, telemetry, node info, ACKs,
  encrypted, errors or other) and can leave out what came by MQTT (M);
  closing the window sets it back to all. Clear (C) empties it. As in the
  LVGL apps, it holds the last 50 lines, and none across a restart.
- **SNR / RSSI** and **Channel Use**, in the same menu: the LVGL Tools
  screen's charts of the last 60 samples, the newest on the right, on its
  dark canvas whatever the theme. SNR / RSSI takes one of each from every
  packet heard; Channel Use the channel use and air time from every device
  telemetry report heard, as the node reporting it measured them. Under each
  chart are the newest sample, the average and the highest (for SNR and RSSI
  the lowest too); a value off the scale is drawn at its end. As in the LVGL
  apps, the samples are kept only until Camillia quits; the web config page's
  charts show the same ones.
- **Discovery**, in the same menu: the nodes this one hears, as the LVGL
  Tools screen's Discovery groups them: heard directly, with the
  signal-to-noise ratio each was last heard at; 1 to 7 hops away, or at a
  distance unknown; only heard about, in another node's neighbor report; and,
  with the MQTT bridge on, by MQTT. Sweep… (W) asks the mesh who is there:
  one NodeInfo request, answered from up to 3 hops away, then 30 seconds to
  6 hours of listening as the answers come in; one a minute at most, and none
  while the channel is a quarter or more in use. Scan… (P) listens on another
  preset the radio and region can use, the radio retuning there and back, and
  lists only what it hears there; until it ends, Discovery stays in front.
  Either can save as it goes to a new JSON file in the folder it names, and
  Save (S) writes the groups and the neighbor reports to one at any time.
  Clear (C) counts from now and drops the neighbor reports; during a sweep or
  a scan it is Cancel, which ends it, keeping what it heard. While wardriving
  is on, it shows the GPS fix and how much the wardrive log holds.
- **Node Map**, in the same menu: every node with a position on an
  OpenStreetMap map, as the LVGL Nodes screen's map shows them: a heat map
  with a dot on each and a pin on this node, framed to fit them all at zoom
  15 at most. Drag, the arrows or I, J, K and L pan it; the wheel, a double
  click, the buttons, + and −, M and N or Page Up and Page Down zoom it; H
  centres it on this node at zoom 10 and Space frames every node again. Its
  tiles come from the LVGL apps' tile cache, else from the map server, one at
  a time, and are kept in the cache; until one comes, those of the zoom levels
  around it stand in, scaled. A tile the server did not give is asked for
  again after 30 seconds, and those waiting for a network come once there is
  one ([MAPS.md](MAPS.md#cardputerzero-desktop-app)).
- **Beacons**, in the same menu: the beacons heard from other meshes while
  Listen is on, newest first: who sent each and when, its message, what it
  offers (a channel, with or without its key, a preset, a region, a slot),
  how it came and how far apart it repeats. They stay until Clear, or until
  Listen is turned off; an offer is only shown, never applied to the radio.
  Above them is what this node's own beacon is doing: where and when the next
  goes and when the last went, or why none is sent.
- **Weather**, in the same menu: the weather where this node is, from the
  weather server ([WEATHER.md](WEATHER.md)): the temperature and sky, what it
  feels like, the humidity, the wind and gusts and the place, with the
  position it was fetched for and how long ago. It is fetched on opening and
  kept for 10 minutes, unless the units, the server or the position change;
  Refresh, F5 or R fetches it again. A failed fetch leaves the last reading,
  with why under it: no server, no network, no position, a name that does not
  resolve, nothing answering, an HTTP error, or a reply that is not a weather
  reading. The position is rounded to about a kilometre before it is sent.
- **MQTT Monitor**, in the same menu: the channels heard on the MQTT broker
  under `<root>/2/e/#`, with how many messages each has had since the window
  opened, as the LVGL Tools screen's MQTT monitor shows them. The table sorts
  by any column, and Reset (C) starts the count again. Scan… (W) counts for 1
  minute to 6 hours, and can save the count as it goes to a JSON file in the
  folder it names. Send… (S) sends the five busiest, with their counts, as a
  message on one of the channels in the sidebar, showing the message first;
  one a minute at most. With the MQTT bridge off, no network or no broker
  yet, it says which.
- **Notifications:** while the window is in the background, what would alert
  on the device (a direct message, or a message on a channel that is not
  muted; once for each batch the chat server brings) shows as a desktop
  notification, through the desktop's notification server (the panel's, on
  the Pi desktop). Each conversation shows only its latest; a MAYDAY stays,
  marked critical, until its conversation is read. Open shows the
  conversation. Reading a conversation or deleting it withdraws its
  notifications, and quitting withdraws them all.
- **Preferences:** the same menu, or Ctrl+comma.
  **Radio & Identity** holds the long and short names, the region, the modem
  preset (only those the region allows), the community presets (the region,
  radio, channels and MQTT a local mesh publishes, set together once
  confirmed, which clears the messages and all but the favorite nodes), TX
  power, hop limit, device role, RX boosted gain, the custom modem, the node
  ID, how strictly signed packets
  are checked and licensed (ham) mode: the call sign, the suffix the long name
  takes after it (CALL//suffix) and the TX power used while licensed, kept
  until licensed mode is turned on and set there while it is on. Leaving it on
  a ham band holds transmit until Resume is pressed; **Channels** the primary
  channel and the nine secondary ones,
  each changed in an editor of its own (its name, whether it is on, its
  encryption and key, AEAD, location sharing, hop limit and MQTT uplink and
  downlink), which makes a new random key for AES-128 or AES-256 and saves the
  channel whole; **Location** location sharing, its precision and how often it
  is sent, the fixed position sent while there is no GPS fix, and wardriving;
  **Mesh Services** rebroadcasting, the NodeInfo, telemetry and neighborhood
  info broadcasts, the chat server, auto-favorite, the elevation server for
  line of sight and the weather server (only `http://` addresses for both)
  and the mesh beacon:
  listening, broadcasting, the preset it goes to, whether it offers the
  primary channel's key (which asks first), how often it goes and a message
  of your own; **MQTT** the bridge and
  its broker, the map report, OK to MQTT and ignoring MQTT packets;
  **Web Config** the web config server, its address while it runs, how long
  it may go unused before it turns off, and its login, password and Files tab;
  **Display** the clock format, the units and desktop notifications; **Data**
  archiving nodes dropped from a full node list and listing the archived ones
  in Nodes, debug logging (in `app.log`,
  or in the terminal Camillia was run from), exporting the config (the
  settings, the channels and the node's keys) to a file only its owner can
  read, importing one, picked from
  anywhere or from the LVGL app's own exports, whose settings and channels
  replace these and whose keys replace the node's (while licensed the
  channels come without their keys), clearing the messages, the nodes or
  both (the favorites and the archive only when ticked) and a factory reset,
  which erases every setting, message and node and replaces the node's keys,
  keeping config files exported earlier. A change is made when it is picked,
  and a typed one on Enter or on leaving the box. One that needs a restart
  (the region, the preset, a community preset, RX boosted gain, turning the
  custom modem, the MQTT bridge or licensed mode on or off, a new call sign
  while licensed, the
  node ID settings, importing a config, clearing and the factory reset) asks
  first, then Camillia restarts.
- **Web config:** the LVGL apps' page, on port 18765 of the system's network
  and served from the core's thread. As on the device, it is on from the first
  start with no login, and turns off after ten minutes unused. Being their
  page, it also shows their screen settings (display, font size, theme, chat
  colours), which this app does not use. Its remote admin terminal and this
  app's window drive one session, so either continues what the other began. A
  community preset picked there is applied as Preferences applies one, and
  restarts Camillia; a save restarts it unless all it changed takes effect
  at once.

A channel moves to another slot in web config, as it does for the LVGL apps.
It shares the LVGL apps' data directory and lock, so it runs instead of them,
never beside them.
Started from a terminal on the Pi desktop
(`/usr/share/APPLaunch/bin/camillia-gtk`), it logs there instead.

> **Hardware status** (one unit, issue #155; released in v6.7.0): the app runs
> from the launcher and from the .deb, receives and transmits on the Cap, serves
> web config on :18765 over the system Wi-Fi, gets a GPS fix and reads the
> battery; the number-row keys were driven on the unit. Not yet confirmed on the
> unit: Bluetooth keyboards, and Esc twice for Home.

### Seeed Wio Tracker L2 (wio-tracker-l2)

- **Its own partition table**, `partitions_16mb_wio.csv` (since shared with the
  T-Display P4 and Tanmatsu): 6 MB app slots rather than the 3.125 MB the
  shared table had then.
- The reason is that this board mounts **SD_MMC** and never mounts LittleFS —
  `hw_wio_tracker_l2.h` defines `HAS_SD_MMC` and not `HAS_INTERNAL_FS`. On the
  shared table it was therefore carrying a 9.56 MB partition it could not use
  while its app slot ran at 98.6% and blocked two releases (#72, #76). The space
  now goes where the board actually needs it: the same image sits at ~51%.
- This is why the emoji font stays linked here as on every other board. #76
  discusses loading it from a file to save 776 KB; with 2.9 MB of headroom that
  trade — and the provisioning step it would impose on anyone flashing from the
  web installer — is not worth making.

This landed while the board was still a bring-up target, which is the right
time for it: every unit flashed from here on starts on this table and none of
the below ever applies. It matters only for a unit already carrying a
pre-release build.

- **`nvs` moves**, from `0x650000` to `0xC10000`. The app slots sit before it
  and partitions are contiguous, so growing them cannot leave it in place. Such
  a unit comes up with **empty NVS** — settings, channels and the node database
  are gone. Export config to the SD card first (Config → Export) if any of it
  matters. A fresh install from the web flasher erases anyway.
- **An OTA update does not rewrite the partition table**, so a pre-release unit
  keeps its 3.125 MB slots until it is reflashed over USB once. It goes on
  updating normally in the meantime — the image is ~3.23 MB against a 3,276,800
  byte slot — but that margin is about 48 KB, and it is the reason to reflash
  rather than wait.

### Heltec V4-R8 (heltec-r8)

The **WiFi LoRa 32 V4-R8** paired with the **Expansion Kit V2**. Same UI and
feature set as the `heltec-v4` profile below, which it shares almost all of its
code with, plus a working micro-SD slot. Orientation is a runtime setting here
too (Config → Orientation).

It is a separate env from the V4 rather than a flag on it because the
mainboard is an ESP32-S3**R8** — 8 MB *octal* PSRAM against the V4's 2 MB quad.
Octal PSRAM consumes GPIO33-37 on the ESP32-S3, so every peripheral the V4 had
in that range moved, and the build needs
`board_build.arduino.memory_type = qio_opi`. The Expansion Kit V2 is also a
different carrier from the v1 kit, with its own display, touch, SD and buzzer
wiring. See [`src/hal/hw_heltec_r8.h`](../src/hal/hw_heltec_r8.h), which
documents where each pin value came from.

> **Untested on hardware.** The pin map is sourced from Heltec's published
> V4-R8 differences, the Expansion_board_V2.03 schematic and the wadamesh
> MeshCore port (several values hardware-confirmed there), but no unit has run
> this firmware. The header carries a bring-up order; the LoRa front-end
> TX-mode pin is the least certain value on the board.

### Heltec (heltec-v4)

- **There is no `-vertical` env.** Orientation is a runtime setting
  (Config → Orientation) stored in the standalone `uiOrient` NVS key; a fresh
  device comes up landscape.
- **Units still on the old separate vertical firmware do not update over the
  air.** That build asks OTA for a `heltec-vertical` asset, and with none
  published its update check fails and it stays where it is. Reflash once over
  USB — `pio run -e heltec-v4 -t upload`, then pick portrait in Config →
  Orientation — and it rejoins the normal update path.
- **App slots grew from 3.2 MB to 6.25 MB (issue #99).** The UI translations and
  the accented fonts they need no longer fit the old slots. Every 16 MB board that
  used `partitions.csv` now uses `partitions_16mb.csv`, and `partitions_16mb_fs.csv`
  has the same slots. Both keep `nvs` and `coredump` at their old offsets, so
  settings, channels and the node identity survive the move.
  - **A device still on the old table must be flashed over USB once**
    (`pio run -e <env> -t upload`, or the web flasher without a full erase). OTA
    never rewrites the partition table, and a release bigger than the old slot is
    refused before anything is written: the running firmware is untouched and the
    update check reports that the release needs a USB flash.
  - On `partitions_16mb_fs.csv` boards (Heltec V4, Mesh Deck) `littlefs` moved to
    make room and shrank to 3.3 MB, so the first boot formats it: message history
    and the node archive start empty.
  - The Cardputer (8 MB) stays on `partitions.csv` and builds English-only
    (`-DI18N_ENABLED=0`: no translations, LVGL's ASCII fonts).
- These envs moved from `partitions.csv` to `partitions_16mb_fs.csv` to give the
  board a filesystem, since it has no SD slot. The app slots and NVS are at the
  same offsets in both tables, so an OTA between them is safe — but **OTA does
  not rewrite the partition table**, which lives outside both app slots. A device
  updated over the air keeps its old table, finds no `littlefs` partition, logs
  `[fs] internal flash mount FAILED (partition 'littlefs' missing?)` and carries
  on with chat history in RAM only.
- To actually get the partition, flash over USB once:
  `pio run -e heltec-v4 -t upload`. Nothing needs erasing first — the new table
  keeps NVS where it was, so settings, channels and the node identity survive.
- The env sets `board_upload.flash_size` and `board_upload.maximum_size`
  alongside `board_build.flash_size`, and all three are load-bearing. The
  `esp32-s3-devkitc-1` board definition declares an 8 MB part; that is the size
  the bootloader is built against, and it rejects a partition table reaching
  past it *before any app code runs*. The symptom is a boot loop showing nothing
  but the ROM banner and `entry 0x403c98d0`, over and over — no bootloader log,
  no panic, no app output. The same note is on the mesh-deck env, which hit it
  first.

### ThinkNode M9

- **The console is an external UART bridge, not native USB-CDC.** The `m9` env
  builds with `ARDUINO_USB_CDC_ON_BOOT=0` for that reason; a build with CDC on
  boot sends its logs to a `ttyACM` port this board does not expose and looks
  completely silent. This is also why the board needs the
  [CH34x driver on macOS](#thinknode-m9-on-macos--driver-required) and shows up as
  `/dev/cu.wchusbserial*` rather than `/dev/cu.usbmodem*`.
- Erase and flash in one esptool session with `pio run -e m9 -t upload_erase`
  (or `./scripts/build-upload-monitor.sh --m9 --erase`). The separate `erase` target
  needs a second port grab this board does not always give up cleanly.
- First build on a fresh checkout may print
  `[patch_radiolib_lr11x0] NOT patched - run the build once more`. That is the
  RadioLib old-firmware patch running before PlatformIO has fetched RadioLib —
  run the build again and it lands. Skipping it shows up as `[radio] init
  failed: -706` on preproduction units.
