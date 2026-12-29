# BatteryLite

[简体中文](README.md) | English

A lightweight Windows 10 / 11 system-tray battery monitor for wireless mice, gamepads, headsets, and keyboards. Built with C++20 and pure Win32 / GDI+, statically linked with no third-party DLLs.

BatteryLite splits hardware discovery from the background tray app: run `BatteryLite-Setup` once to detect your peripherals and write only the matched entries into `devices.conf`. After that, the tray process polls only your own devices, sitting around **0.8–1.5 MB** in Task Manager (private working set) with a ~504 KB single executable.

## Editions

| Edition | Files | Size | Notes |
| :--- | :--- | :---: | :--- |
| **Standard** | `BatteryLite.exe`<br>`BatteryLite-Setup.exe` | 504 KB<br>566 KB | Pure Win32, no WinRT, zero networking in tray app. Supports Bluetooth, native wireless XInput, and 23 on-demand 2.4G HID protocol engines. |
| **BLE Side-Channel** | `BatteryLite-BLE.exe`<br>`BatteryLite-Setup-BLE.exe` | 542 KB<br>624 KB | Adds 3 on-demand BLE side-channel engines (`ble_krly`, `ble_keylinker`, `ble_gatt_batt`) for third-party 2.4G XInput gamepads (e.g., EasySMX X5 Pro / X10 / X20) that don't expose battery over USB HID. Polls only while XInput is connected, throttled to 55s and disconnects immediately after reading. |

## Screenshots

### Battery Card & Single-Device Detail View

Overview card on the left, single-device detail view on the right (click any device ring to inspect details, pin it to the tray, or hide it — if all online devices are hidden, a fallback gray tray icon remains with one-click restore in the card or context menu). Colors adapt by level (`<=20%` red, `21–30%` amber, `31–99%` green, `100%` white/black by theme), with optional charging animation, free drag, `75%–200%` scaling, desktop-bottom pin mode (`HWND_BOTTOM`, hover/click tray or hover the card itself to temporarily peek on top without stealing focus), and a 10-minute 2.4G sleep grace period so sleeping mice don't vanish when offline devices are hidden.

![Battery Card and Single-Device Detail](docs/images/main-card.png)

### Tray Icon Styles

Uses a single tray icon by default (pinned device or lowest online battery), or per-device icons via the context menu. Three 4× supersampled styles (**Ring / Number / Battery**) adapt automatically to dark and light taskbars, with non-focus-stealing hover preview.

![Tray Icon Styles](docs/images/tray-icons.png)

### Rounded Context Menu

Custom GDI+ menu with inline toggle pills, 3-way tray icon style switcher, and live Chinese/English switching. Bitmaps are freed as soon as the menu closes.

![Rounded Context Menu](docs/images/context-menu.png)

### Setup Wizard

Matches **224** built-in + external (`catalog/protocols.conf`) rules with a manual **↓ Rules** button to hot-update the catalog over HTTPS (System32-locked `winhttp.dll`, TLS 1.2+, redirects disabled, strict engine/HID sandbox validation, zero networking in the tray app), writes only detected devices to `devices.conf`, safely probes unlisted HID devices using strong-fingerprint chip checks, and exports privacy-safe diagnostic reports (app version, Windows build, Bluetooth radio state, rule count, matched status, and zero-write HID Report ID fingerprints).

![Setup Wizard](docs/images/setup-wizard.png)

### Steady-State Memory & Size

Measured on Windows 10 x64 after opening/closing the card and completing multiple 30s background poll cycles (steady state, not an instant post-trim trough):
- **Standard (`BatteryLite.exe`)**: **`0.82 MB`** private working set (`3.00 MB` total WS, `3.39 MB` commit, `GDI 14 / USER 18`), `0% CPU` / `0% GPU` at idle.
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
- **On-Demand 2.4G HID (23 engines / 224 built-in rules, active only when written to `devices.conf`)**:
  - **Logitech** (`hidpp20`, `hid_query`) — Lightspeed / Bolt / Unifying mice & keyboards; G PRO / PRO X / PRO X 2 / G325 / G522 / PRO X 3 / G733 / G535 / G533 / G935 headsets; Astro A50 / A20 X
  - **Razer** (`razer`, `razer_headset`) — Wireless mice & keyboards (90B); BlackShark V3 / V3 X / V2 HS / V2 Pro, Kraken V4, Barracuda X, Nari headsets
  - **SteelSeries** (`steelseries_headset`, `steelseries_mouse`) — Arctis 7 / 7+ / 9, Arctis Nova 3P / 5 / 7 / Pro Wireless; Aerox / Rival / Prime mice
  - **HyperX** (`hyperx_headset`, `hid_query`) — Cloud II Core / Cloud III / Cloud III S / Cloud II / Cloud Alpha / Flight / Flight S / Flight 2 / Stinger 2
  - **Corsair** (`corsair_headset`) — VOID / VOID v2 / HS70 / HS80 / Virtuoso headsets & Slipstream mice/keyboards (incl. K65 PLUS)
  - **ASUS ROG** (`asus_rog`, `hid_query`) — Falchion / Azoth / Azoth X / Scope II / Claymore II / Omni Receiver; Pelta / Delta II / Cetra SpeedNova headsets
  - **Sony** (`sony_pad`, `sony_inzone`) — DualSense / DualShock 4 gamepads; INZONE H5 / H9 II / INZONE Buds
  - **Nintendo** (`switch_pro`) — Switch Pro (including Switch-mode dongles)
  - **ZOWIE / VAXEE / LAMZU / Pulsar / WLMouse / G-Wolves / Ninjutso / Incott / Keychron / CHERRY** (`hid_query`, `hid_feature`) — ZOWIE EC-CW, VAXEE, LAMZU Maya X / Inca, Pulsar (incl. B4), WLMouse Beast X, Ninjutso Sora V2, Incott G23/G24, Keychron M1–M7 / M4 / 8K
  - **ATK / VXE / VGN / Scyrox** (`hid_query`, `hid_feature`, `bytech_8k`, `mchose_legacy`) — CompX mice, NearLink, Hechi A9 Pro Max, Duckbill, VGN F1 V5 / ryMs, Scyrox V12M/V12L/V8s, ATK 8K keyboards, Neptune N9 V2 / Zhouting Pro headsets
  - **MCHOSE / YJX-CHIP** (`mchose_v3`, `bytech_mouse`, `mchose_legacy`, `hid_query`, `hid_feature`) — A7/A5/K7/R7 V3, G7 (`A8A5:2255`) / G3 / A7e / TAIDU TSG809, G7 Max, inverted-Feature mice, G75/G87/K87/G98 keyboards, X9 / V9 / R9 headsets
  - **IPI / EWEADN / Valkyrie / BY Tech / Rongyuan / AULA / SONiX** (`bytech_mouse`, `bytech_8k`, `mchose_legacy`, `hid_feature`, `hid_query`) — IPI Float/PIAO (`372E:1014`), EWEADN S9 Pro, Valkyrie VK M1–M5, AULA HERO 68 / F87 / F99 Pro, Rongyuan receivers, SONiX 2.4G keyboards (RK / AULA / AJAZZ / WOB / PMO / WEIKAV), Lingbao K98
  - **RAWM / SADES** (`rawm`) — Nordic ESB wireless mice
  - **Rapoo** (`rapoo_24g`) — VT9 / VT7 / VT3 / VT3s Max / VT0 / MT760 / MT560 mice & V700DIY keyboards
  - **Lenovo Legion / AJAZZ / Darmoshark / Dareu / Akko / HECATE / MOONDROP / XIBERIA / FIFINE** (`hid_query`, `hid_feature`) — Legion M6X / Pro / 8K, AJAZZ AHUB / AJ200 / AJ179 V2, Darmoshark M3, Akko / Rainy75, HECATE G3M PRO / G2 MAX, MOONDROP GM01 Pro, XIBERIA T7, FIFINE HT6, Lofree
  - **Flydigi / GameSir / BETOP / LeadJoy** (`hid_query`, `gamesir_24g`, `betop_24g`, `leadjoy_zhiwan`) — Flydigi Vader 3/4 / Apex 4 (DInput), APEX 5 / Vader 5 Pro / Direwolf 4, GameSir Cyclone 2 / Super Nova, BETOP 2.4G, LeadJoy Xeno Pro (`4131:3519` / `830A`)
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
- `BatteryLite-Setup.exe --auto [--update-catalog] [--deep-probe] [--dump-feedback]`

## License

[MIT License](LICENSE)
