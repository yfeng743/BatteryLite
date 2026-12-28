# Contributing to BatteryLite

Thank you for helping expand **BatteryLite**'s wireless device compatibility!

## 1. Submitting an Unrecognized Device (No Coding Required)

If your 2.4G mouse, headset, keyboard, or gamepad is not yet recognized:

1. Plug in your 2.4G receiver and wake the device.
2. Run `BatteryLite-Setup.exe` (or `BatteryLite-Setup-BLE.exe` for 2.4G XInput gamepads).
3. Scroll to the **Unrecognized Device Feedback** card and click **一键复制反馈报告 / Copy Report**.
   - Alternatively, run `BatteryLite-Setup.exe --auto --dump-feedback` from a terminal.
4. Open a **[Device Support Request](.github/ISSUE_TEMPLATE/device-request.yml)** issue on GitHub and paste the copied report block (`----- BEGIN BATTERYLITE DEVICE REPORT -----`) along with your device's exact brand/model and current battery percentage (if known from official software).

## 2. Adding a Rule to the Protocol Catalog

- Declarative community rules live in [`catalog/protocols.conf`](catalog/protocols.conf).
- When editing `catalog/protocols.conf`, keep the embedded fallback copy in [`src/core/embedded_catalog.hpp`](src/core/embedded_catalog.hpp) synchronized so standalone `BatteryLite-Setup.exe` retains the latest rules even without the external file.
- Supported 2.4G HID engines:
  `rawm`, `hid_std_batt`, `hid_query`, `hid_feature`, `hidpp20`, `razer`, `asus_rog`, `mchose_v3`, `mchose_legacy`, `steelseries_mouse`, `steelseries_headset`, `hyperx_headset`, `corsair_headset`, `gamesir_24g`, `betop_24g`, `sony_pad`, `switch_pro`.
- Supported BLE side-channel engines (`BatteryLite-BLE` only):
  `ble_krly`, `ble_keylinker`, `ble_gatt_batt`.

## 3. Building Locally

Requirements: Windows 10/11 + MinGW-w64 GCC (`g++` supporting C++20, e.g. MSYS2 UCRT64 or WinLibs).

```bat
build.bat
```

### Code Guidelines
- Keep **zero third-party DLL dependencies** (Windows system DLLs only, `-static`).
- Do **not** introduce `<iostream>`, `<sstream>`, exceptions, RTTI, `std::thread`/`std::mutex` (use `src/core/win_sync.hpp`), Direct2D/D3D11, or `AttachThreadInput`.
- Build must finish with **0 warnings** under `-Wall -Wextra -fno-exceptions -fno-rtti`.
