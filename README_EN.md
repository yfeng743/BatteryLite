# BatteryLite

[简体中文](README.md) | English

A lightweight Windows 10 / 11 system-tray battery monitor for wireless mice, gamepads, headsets, and keyboards. Built with C++20 and pure Win32 / GDI+, statically linked with no third-party DLLs.

BatteryLite splits hardware discovery from the background tray app: run `BatteryLite-Setup` once to detect your peripherals and write only the matched entries into `devices.conf`. After that, the tray process polls only your own devices, sitting around **1–2 MB** in Task Manager (private working set) with a ~450 KB single executable.

## Editions

| Edition | Files | Size | Notes |
| :--- | :--- | :---: | :--- |
| **Standard** | `BatteryLite.exe`<br>`BatteryLite-Setup.exe` | 450 KB<br>456 KB | Pure Win32, no WinRT. Supports Bluetooth, native wireless XInput, and 20 on-demand 2.4G HID protocol engines. |
| **BLE Side-Channel** | `BatteryLite-BLE.exe`<br>`BatteryLite-Setup-BLE.exe` | 488 KB<br>511 KB | Adds 3 on-demand BLE side-channel engines (`ble_krly`, `ble_keylinker`, `ble_gatt_batt`) for third-party 2.4G XInput gamepads (e.g., EasySMX X5 Pro / X10 / X20) that don't expose battery over USB HID. Polls only while XInput is connected, throttled to 55s and disconnects immediately after reading. |

## Screenshots

### Battery Card & Single-Device Detail View

Overview card on the left, single-device detail view on the right (click any device ring to inspect details or pin it to the tray). Colors adapt by level (`<=20%` red, `21–30%` amber, `31–99%` green, `100%` white/black by theme), with optional charging animation, free drag, `75%–200%` scaling, and desktop pin mode.

![Battery Card and Single-Device Detail](docs/images/main-card.png)

### Tray Icon Styles

Uses a single tray icon by default (pinned device or lowest online battery), or per-device icons via the context menu. Three 4× supersampled styles (**Ring / Number / Battery**) adapt automatically to dark and light taskbars, with non-focus-stealing hover preview.

![Tray Icon Styles](docs/images/tray-icons.png)

### Rounded Context Menu

Custom GDI+ menu with inline toggle pills, 3-way tray icon style switcher, and live Chinese/English switching. Bitmaps are freed as soon as the menu closes.

![Rounded Context Menu](docs/images/context-menu.png)

### Setup Wizard

Matches 69 built-in + external (`catalog/protocols.conf`) rules, writes only detected devices to `devices.conf`, safely probes unlisted HID devices (with manual confirmation), and exports zero-write HID Report ID fingerprints for unsupported peripherals.

![Setup Wizard](docs/images/setup-wizard.png)

### Steady-State Memory & Size

Measured on Windows 10 x64 after opening/closing the card and completing multiple 30s background poll cycles (steady state, not an instant post-trim trough):
- **Standard (`BatteryLite.exe`)**: **`1.12 MB`** private working set (`4.12 MB` total WS, `3.38 MB` commit), `0% CPU` / `0% GPU` at idle.
- **BLE Edition (`BatteryLite-BLE.exe`)**: When no BLE side-channel gamepad is connected, WinRT is never loaded and both editions sit virtually identical (`0.1–0.2 MB` variance is normal Windows working-set paging). With a BLE side-channel gamepad online and the WinRT Bluetooth stack loaded, steady-state private working set is **`1.51 MB`** (`4.82 MB` total WS, `4.20 MB` commit).

![Steady-State Memory Footprint](docs/images/memory-usage.png)

## Quick Start

1. Download and extract a ZIP from [Releases](https://github.com/yfeng743/BatteryLite/releases).
2. Plug in your 2.4G receivers, wake your devices, and run **`BatteryLite-Setup.exe`** (or **`BatteryLite-Setup-BLE.exe`** with Windows Bluetooth turned on — no pairing needed).
3. Click the launch button at the bottom of the wizard to start the tray monitor.

## Supported Protocols (Sorted by Brand Recognition)

- **Always On**:
  - **Bluetooth**: Classic HFP and BLE GATT via Windows APIs.
  - **Native Wireless XInput**: Dynamically loaded `xinput1_4.dll`.
- **On-Demand 2.4G HID (20 engines, active only when written to `devices.conf`)**:
  - **Logitech** (`hidpp20`) — Lightspeed / Bolt / Unifying mice, keyboards, headsets
  - **Razer** (`razer`) — Wireless mice & keyboards (90-byte protocol)
  - **Sony PlayStation** (`sony_pad`) — DualSense / DualShock 4 (including DS4-mode dongles)
  - **Nintendo** (`switch_pro`) — Switch Pro (including Switch-mode dongles)
  - **ASUS ROG** (`asus_rog`) — ROG wireless keyboards & mice
  - **SteelSeries** (`steelseries_mouse`, `steelseries_headset`) — Aerox / Rival / Prime, Arctis / Nova
  - **Corsair** (`corsair_headset`) — VOID / HS70 / HS80 / Virtuoso
  - **HyperX** (`hyperx_headset`) — Cloud II / Cloud II Core / Cloud III / Cloud Alpha / Flight
  - **GameSir** (`gamesir_24g`) — 2.4G dongles
  - **BETOP** (`betop_24g`) — 2.4G gamepads
  - **ATK / VXE / VGN / WLMouse & CompX OEMs** (`hid_query`, `hid_feature`, `bytech_8k`) — CompX mice, ATK 8K keyboards, generic single-packet devices
  - **MCHOSE** (`mchose_v3`, `bytech_mouse`, `mchose_legacy`) — A7 V3, G7 Max (`41E4:1001`), legacy wireless peripherals
  - **AULA / BY Tech** (`bytech_8k`, `bytech_mouse`) — HERO 68 Air/XS 8K receiver (`372E:106C`), BY Tech mice
  - **LeadJoy / LiteEMF** (`leadjoy_zhiwan`) — LeadJoy Xeno Pro (`4131:830A`, wake gamepad first)
  - **RAWM / SADES** (`rawm`) — Nordic ESB wireless mice
  - **Standard USB-IF HID** (`hid_std_batt`) — Standard HID Battery Page devices
- **On-Demand BLE Side-Channel (BLE edition only, 3 engines)**:
  - `ble_krly` (QMacro / EasySMX X5 Pro, X10), `ble_keylinker`, `ble_gatt_batt` (`0x180F`).

## Building from Source

Requires Windows 10/11 and MinGW-w64 GCC (`g++` with C++20 support, e.g., MSYS2 UCRT64 or WinLibs):

```bat
build.bat
```

CLI flags:
- `BatteryLite.exe --demo [--lang=en|--lang=zh]`
- `BatteryLite.exe --probe`
- `BatteryLite-Setup.exe --auto [--deep-probe] [--dump-feedback]`

## License

[MIT License](LICENSE)
