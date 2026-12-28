# Changelog

All notable changes to **BatteryLite** are documented in this file.

## [v1.0.0] - 2026-12-28

### Added
- **Dual standalone editions (0 third-party DLLs)**:
  - `BatteryLite.exe` (~450 KB) + `BatteryLite-Setup.exe` (~456 KB): pure Win32 + GDI+ ultra-lightweight edition with Bluetooth (HFP + BLE GATT), native wireless XInput (`xinput1_4.dll`), and 17 on-demand 2.4G HID protocol engines.
  - `BatteryLite-BLE.exe` (~488 KB) + `BatteryLite-Setup-BLE.exe` (~511 KB): adds concurrent BLE side-channel engines (`ble_krly`, `ble_keylinker`, `ble_gatt_batt`) with XInput online gating and lazy `combase.dll` loading for 2.4G third-party XInput gamepads (e.g. EasySMX X5 Pro / X10 / X20).
- **Tray & Card UI**:
  - 3 switchable high-DPI 4x supersampled tray icon styles (`Ring` / `Number` / `Battery`) + optional per-device tray icons.
  - Tray hover preview (200 ms delay, no focus steal, narrow icon-to-card corridor) and left-click persistent mode.
  - Rounded GDI+ layered battery card with Dark/Light auto-theming, color-coded battery tiers (`<=20%` red, `21–30%` amber, `31–99%` green, `100%` theme-adaptive white/black), optional 30 FPS charging animation, single-device detail view with tray pinning, free drag, `75%–200%` vector scaling, and desktop pin mode.
  - Pure GDI+ rounded custom context menu with inline pill toggles and 3-segment style/language controls.
  - Automatic Simplified Chinese & English localization with live hot-switching.
- **Graphical Setup Wizard (`BatteryLite-Setup`)**:
  - Pure GDI+ async scanning wizard matching 52 built-in + external (`catalog/protocols.conf`) device rules and writing only matched devices to `devices.conf` (100% on-demand activation for all 2.4G HID & BLE side-channel protocols, including RAWM).
  - Strict safe auto-probe whitelist by default + opt-in `--deep-probe` with explicit user confirmation.
  - Zero-write HID Report ID fingerprinting + passive sample capture with one-click clipboard copy for GitHub device requests.
  - Full headless CLI support (`--auto`, `--deep-probe`, `--dump-feedback`).

### Performance & Binary Optimization
- Native Win32 `SRWLOCK` / `CONDITION_VARIABLE` / `CreateThread` concurrency (eliminates static `libwinpthread`).
- Compiled with `-O2 -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections -Wl,--gc-sections` and stripped verbose demangler tables.
- Tray icon dirty-check caching, `devices.conf` mtime/size caching, 30-second background poll interval, post-first-poll working set trim, and snapshot release on flyout hide (~1.4–4.3 MB steady-state working set).
