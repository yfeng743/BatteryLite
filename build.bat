@echo off
setlocal

set "GPP=g++"
where g++ >nul 2>&1
if errorlevel 1 (
    if exist "D:\vs code\mingw64\bin\g++.exe" (
        set "GPP=D:\vs code\mingw64\bin\g++.exe"
        set "PATH=D:\vs code\mingw64\bin;%PATH%"
    ) else (
        echo [Error] g++ not found in PATH or D:\vs code\mingw64\bin
        exit /b 1
    )
)

if not exist "build" mkdir build
if not exist "build\catalog" mkdir build\catalog

echo [1/4] Building BatteryLite.exe (Standard pure-Win32 ultra-light edition + Path 3 XInput)...
"%GPP%" -std=c++20 -O2 -s -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections -Wall -Wextra -mwindows -municode ^
    -finput-charset=UTF-8 -fexec-charset=UTF-8 ^
    -Isrc ^
    src\main.cpp ^
    src\core\no_demangle.cpp ^
    src\core\config.cpp ^
    src\core\hid_transport.cpp ^
    src\core\keyboard_activity.cpp ^
    src\core\protocol_engines.cpp ^
    src\core\protocol_engines_ext.cpp ^
    src\core\protocol_engines_tier3.cpp ^
    src\core\monitor.cpp ^
    src\providers\registry.cpp ^
    src\providers\bluetooth_provider.cpp ^
    src\providers\bt_rfcomm.cpp ^
    src\providers\config_hid_provider.cpp ^
    src\providers\xinput_provider.cpp ^
    src\providers\ups_provider.cpp ^
    src\ui\theme.cpp ^
    src\ui\tray_icon.cpp ^
    src\ui\context_menu.cpp ^
    src\ui\flyout_window.cpp ^
    -static -Wl,--gc-sections ^
    -lgdiplus -lhid -lsetupapi -lcfgmgr32 -lbluetoothapis -lshell32 -luser32 -lgdi32 -ladvapi32 ^
    -o build\BatteryLite.exe

if errorlevel 1 (
    echo [Error] BatteryLite.exe build failed!
    exit /b 1
)

echo [2/4] Building BatteryLite-Setup.exe (Standard GUI setup wizard)...
"%GPP%" -std=c++20 -O2 -s -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections -Wall -Wextra -mwindows -municode ^
    -finput-charset=UTF-8 -fexec-charset=UTF-8 ^
    -DBL_BUILD_SETUP ^
    -Isrc ^
    src\setup_main.cpp ^
    src\core\no_demangle.cpp ^
    src\setup\catalog_updater.cpp ^
    src\setup\setup_scanner.cpp ^
    src\setup\setup_window.cpp ^
    src\ui\theme.cpp ^
    src\core\config.cpp ^
    src\core\hid_transport.cpp ^
    src\core\protocol_engines.cpp ^
    src\core\protocol_engines_ext.cpp ^
    src\core\protocol_engines_tier3.cpp ^
    src\providers\bluetooth_provider.cpp ^
    src\providers\bt_rfcomm.cpp ^
    src\providers\xinput_provider.cpp ^
    src\providers\ups_provider.cpp ^
    -static -Wl,--gc-sections ^
    -lgdiplus -lhid -lsetupapi -lcfgmgr32 -lbluetoothapis -lshell32 -luser32 -lgdi32 -ladvapi32 ^
    -o build\BatteryLite-Setup.exe

if errorlevel 1 (
    echo [Error] BatteryLite-Setup.exe build failed!
    exit /b 1
)

echo [3/4] Building BatteryLite-BLE.exe (Path 3 XInput + Path 1 BLE Side-Channel edition)...
"%GPP%" -std=c++20 -O2 -s -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections -Wall -Wextra -mwindows -municode ^
    -finput-charset=UTF-8 -fexec-charset=UTF-8 ^
    -DBL_ENABLE_BLE_SIDECHANNEL ^
    -Isrc ^
    src\main.cpp ^
    src\core\no_demangle.cpp ^
    src\core\config.cpp ^
    src\core\hid_transport.cpp ^
    src\core\keyboard_activity.cpp ^
    src\core\protocol_engines.cpp ^
    src\core\protocol_engines_ext.cpp ^
    src\core\protocol_engines_tier3.cpp ^
    src\core\monitor.cpp ^
    src\providers\registry.cpp ^
    src\providers\bluetooth_provider.cpp ^
    src\providers\bt_rfcomm.cpp ^
    src\providers\config_hid_provider.cpp ^
    src\providers\xinput_provider.cpp ^
    src\providers\ups_provider.cpp ^
    src\providers\ble_sidechannel_provider.cpp ^
    src\ui\theme.cpp ^
    src\ui\tray_icon.cpp ^
    src\ui\context_menu.cpp ^
    src\ui\flyout_window.cpp ^
    -static -Wl,--gc-sections ^
    -lgdiplus -lhid -lsetupapi -lcfgmgr32 -lbluetoothapis -lshell32 -lole32 -luser32 -lgdi32 -ladvapi32 ^
    -o build\BatteryLite-BLE.exe

if errorlevel 1 (
    echo [Error] BatteryLite-BLE.exe build failed!
    exit /b 1
)

echo [4/4] Building BatteryLite-Setup-BLE.exe (BLE Side-Channel GUI setup wizard)...
"%GPP%" -std=c++20 -O2 -s -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections -Wall -Wextra -mwindows -municode ^
    -finput-charset=UTF-8 -fexec-charset=UTF-8 ^
    -DBL_ENABLE_BLE_SIDECHANNEL -DBL_BUILD_SETUP ^
    -Isrc ^
    src\setup_main.cpp ^
    src\core\no_demangle.cpp ^
    src\setup\catalog_updater.cpp ^
    src\setup\setup_scanner.cpp ^
    src\setup\setup_window.cpp ^
    src\ui\theme.cpp ^
    src\core\config.cpp ^
    src\core\hid_transport.cpp ^
    src\core\protocol_engines.cpp ^
    src\core\protocol_engines_ext.cpp ^
    src\core\protocol_engines_tier3.cpp ^
    src\providers\bluetooth_provider.cpp ^
    src\providers\bt_rfcomm.cpp ^
    src\providers\xinput_provider.cpp ^
    src\providers\ups_provider.cpp ^
    src\providers\ble_sidechannel_provider.cpp ^
    -static -Wl,--gc-sections ^
    -lgdiplus -lhid -lsetupapi -lcfgmgr32 -lbluetoothapis -lshell32 -lole32 -luser32 -lgdi32 -ladvapi32 ^
    -o build\BatteryLite-Setup-BLE.exe

if errorlevel 1 (
    echo [Error] BatteryLite-Setup-BLE.exe build failed!
    exit /b 1
)

copy /Y catalog\protocols.conf build\catalog\protocols.conf >nul

echo [OK] Build complete!
for %%A in ("build\BatteryLite.exe") do echo      BatteryLite.exe           : %%~zA bytes
for %%A in ("build\BatteryLite-Setup.exe") do echo      BatteryLite-Setup.exe     : %%~zA bytes
for %%A in ("build\BatteryLite-BLE.exe") do echo      BatteryLite-BLE.exe       : %%~zA bytes
for %%A in ("build\BatteryLite-Setup-BLE.exe") do echo      BatteryLite-Setup-BLE.exe : %%~zA bytes
endlocal
