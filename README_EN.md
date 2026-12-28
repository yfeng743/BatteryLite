# BatteryLite

[简体中文](README.md) | English

[![Platform](https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011%20x64-0078D6)](#)
[![Language](https://img.shields.io/badge/C%2B%2B-C%2B%2B20%20Pure%20Win32-00599C)](#)
[![Dependencies](https://img.shields.io/badge/Dependencies-0%20Third--Party%20DLLs-22C55E)](#)
[![License](https://img.shields.io/badge/License-MIT-blue)](LICENSE)

An ultra-lightweight Windows 10 / Windows 11 system-tray battery monitor for wireless mice, gamepads, headsets, and keyboards — written in **C++20 + pure Win32 + GDI+ layered windows**, fully statically linked with **zero third-party DLLs** (~450 KB binary, **~1.0–2.0 MB** steady-state Task Manager private working set / ~3.3 MB total working set).

BatteryLite separates heavy hardware discovery (`BatteryLite-Setup`) from the always-on tray daemon (`BatteryLite`). All 2.4G HID and BLE side-channel protocols run **100% on-demand** strictly for devices recorded in your machine-specific `devices.conf`.

---

## Screenshots & Footprint

### Battery Card & Single-Device Detail View
![Main Battery Card and Single-Device Detail](docs/images/main-card.png)

### 3 High-DPI Tray Icon Styles (4× Supersampled, Dark/Light Taskbar Adaptive)
![Tray Icon Styles Comparison](docs/images/tray-icons.png)

### Pure GDI+ Rounded Custom Context Menu
![Rounded Custom Context Menu](docs/images/context-menu.png)

### BatteryLite-Setup Graphical Discovery Wizard
![BatteryLite-Setup Graphical Wizard](docs/images/setup-wizard.png)

### Steady-State Memory & Binary Size Benchmark
![Steady-State Memory Footprint](docs/images/memory-usage.png)

---

## Two Standalone Editions

| Edition | Binaries | Size | Best For |
| :--- | :--- | :---: | :--- |
| **Standard Edition** | `BatteryLite.exe`<br>`BatteryLite-Setup.exe` | ~450 KB<br>~456 KB | Pure Win32, zero WinRT dependencies. Supports Bluetooth (HFP + BLE GATT), native wireless XInput (`xinput1_4.dll`), and **17 on-demand 2.4G HID protocol engines** (52 catalog rules). |
| **BLE Side-Channel Edition** | `BatteryLite-BLE.exe`<br>`BatteryLite-Setup-BLE.exe` | ~488 KB<br>~511 KB | Everything in Standard plus **3 on-demand concurrent BLE side-channel engines** (`ble_krly`, `ble_keylinker`, `ble_gatt_batt`) to read real-time battery from third-party 2.4G XInput gamepads (e.g., EasySMX X5 Pro / X10 / X20) while staying in 2.4G XInput mode. |

---

## Highlights

- **Tiny Footprint**: Zero `.NET`, zero WebView2, zero Direct2D/D3D11, zero `libwinpthread` (uses native Win32 `SRWLOCK` / `CONDITION_VARIABLE` / `CreateThread`), `-fno-exceptions -fno-rtti`.
- **Clean Tray & 3 High-DPI Icon Styles**: Single compact tray icon by default (or per-device icons), switchable inline between **Ring**, **Number**, and **Battery** styles, with **tray hover preview** (no focus steal).
- **Modern Layered Battery Card & Rounded Context Menu**: Auto Dark/Light theme, color-coded tiers (`<=20%` red, `21–30%` amber, `31–99%` green, `100%` theme white/black), optional 30 FPS charging animation, single-device detail view with tray pinning, free drag, `75%–200%` vector zoom, and desktop widget pin mode.
- **Graphical Setup Wizard (`BatteryLite-Setup`)**: Scans Bluetooth, XInput, 2.4G HID (52 built-in + external rules in `catalog/protocols.conf`), safe auto-probe, and one-click zero-write HID fingerprint export for reporting unsupported devices.
- **Bilingual UI**: Automatic Simplified Chinese & English detection with live switching from the tray menu.

---

## Quick Start

1. Download `BatteryLite-v1.0.0-win64.zip` (or `BatteryLite-BLE-v1.0.0-win64.zip` for 2.4G XInput gamepads with BLE side-channels).
2. Plug in your 2.4G receivers, wake your wireless peripherals, and run **`BatteryLite-Setup.exe`** (or **`BatteryLite-Setup-BLE.exe`**) once to generate your tailored `devices.conf`.
3. Click **Launch BatteryLite** (or run `BatteryLite.exe` / `BatteryLite-BLE.exe`).

---

## Building from Source

Requires Windows 10/11 and MinGW-w64 GCC with C++20 support (e.g., MSYS2 UCRT64 or WinLibs):

```bat
build.bat
```

CLI options:
- `BatteryLite.exe --demo [--lang=en|--lang=zh]` — interactive UI showcase
- `BatteryLite.exe --probe` — print live hardware battery probe log
- `BatteryLite-Setup.exe --auto [--deep-probe] [--dump-feedback]` — headless setup & diagnostics

---

## Requesting Support for a New Device

Run `BatteryLite-Setup.exe`, click **Copy Report** in the unrecognized device feedback box, and submit it via **Issues → Device Support Request**. See [`CONTRIBUTING.md`](CONTRIBUTING.md) for adding rules directly to [`catalog/protocols.conf`](catalog/protocols.conf).

## License

Released under the [MIT License](LICENSE).
