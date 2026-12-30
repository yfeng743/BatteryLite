#include "providers/xinput_provider.hpp"

#include <cstdio>
#include <windows.h>

namespace bl::providers {

namespace {

#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif

// 避免静态链接 xinput1_4.lib，改用零依赖动态加载（兼容 Win10/Win11）
constexpr BYTE kBattDevTypeGamepad = 0x00;
constexpr BYTE kBattTypeDisconnected = 0x00;
constexpr BYTE kBattTypeWired        = 0x01;
constexpr BYTE kBattTypeAlkaline     = 0x02;
constexpr BYTE kBattTypeNimh         = 0x03;

constexpr BYTE kBattLevelEmpty  = 0x00;
constexpr BYTE kBattLevelLow    = 0x01;
constexpr BYTE kBattLevelMedium = 0x02;
constexpr BYTE kBattLevelFull   = 0x03;

struct XInputGamepadRaw {
    WORD wButtons;
    BYTE bLeftTrigger;
    BYTE bRightTrigger;
    SHORT sThumbLX;
    SHORT sThumbLY;
    SHORT sThumbRX;
    SHORT sThumbRY;
};

struct XInputStateRaw {
    DWORD dwPacketNumber;
    XInputGamepadRaw Gamepad;
};

struct XInputVibrationRaw {
    WORD wLeftMotorSpeed;
    WORD wRightMotorSpeed;
};

struct XInputCapabilitiesRaw {
    BYTE Type;
    BYTE SubType;
    WORD Flags;
    XInputGamepadRaw Gamepad;
    XInputVibrationRaw Vibration;
};

// xinput1_4.dll 序号 108 (XInputGetCapabilitiesEx) 布局：读取 VID/PID 以过滤蓝牙 Xbox 手柄防重复卡片
struct XInputCapabilitiesExRaw {
    XInputCapabilitiesRaw Capabilities;
    WORD VendorId;
    WORD ProductId;
    WORD VersionNumber;
    WORD Unknown1;
    DWORD Unknown2;
};

struct XInputBatteryInfoRaw {
    BYTE BatteryType;
    BYTE BatteryLevel;
};

using FnXInputGetState = DWORD(WINAPI*)(DWORD, XInputStateRaw*);
using FnXInputGetBatteryInformation = DWORD(WINAPI*)(DWORD, BYTE, XInputBatteryInfoRaw*);
using FnXInputGetCapabilitiesEx = DWORD(WINAPI*)(DWORD, DWORD, DWORD, XInputCapabilitiesExRaw*);

struct XInputApi {
    HMODULE mod = nullptr;
    FnXInputGetState get_state = nullptr;
    FnXInputGetBatteryInformation get_battery = nullptr;
    FnXInputGetCapabilitiesEx get_caps_ex = nullptr;
    bool init_done = false;
};

const XInputApi& get_xinput_api() {
    static XInputApi api;
    if (!api.init_done) {
        api.init_done = true;
        api.mod = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!api.mod) api.mod = LoadLibraryExW(L"xinput1_3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (api.mod) {
            api.get_state = reinterpret_cast<FnXInputGetState>(
                reinterpret_cast<void*>(GetProcAddress(api.mod, "XInputGetState")));
            api.get_battery = reinterpret_cast<FnXInputGetBatteryInformation>(
                reinterpret_cast<void*>(GetProcAddress(api.mod, "XInputGetBatteryInformation")));
            api.get_caps_ex = reinterpret_cast<FnXInputGetCapabilitiesEx>(
                reinterpret_cast<void*>(GetProcAddress(api.mod, MAKEINTRESOURCEA(108))));
        }
    }
    return api;
}

bool is_xbox_bluetooth_pid(uint16_t vid, uint16_t pid) {
    if (vid != 0x045E) return false;
    switch (pid) {
        case 0x02E0: case 0x02FD: case 0x0B05: case 0x0B0C:
        case 0x0B13: case 0x0B20: case 0x0B21: case 0x0B22:
            return true;
        default:
            return false;
    }
}

uint8_t level_to_percent(BYTE level) {
    switch (level) {
        case kBattLevelEmpty:  return 10;
        case kBattLevelLow:    return 30;
        case kBattLevelMedium: return 65;
        case kBattLevelFull:   return 100;
        default:               return 50;
    }
}

} // namespace

bool XInputProvider::is_any_connected() {
    const auto& api = get_xinput_api();
    if (!api.get_state) return false;
    for (DWORD i = 0; i < 4; ++i) {
        XInputStateRaw st{};
        if (api.get_state(i, &st) == ERROR_SUCCESS) {
            return true;
        }
    }
    return false;
}

std::vector<DeviceBattery> XInputProvider::poll(bool verbose) {
    std::vector<DeviceBattery> result;
    const auto& api = get_xinput_api();
    if (!api.get_state || !api.get_battery) return result;

    for (DWORD i = 0; i < 4; ++i) {
        XInputStateRaw st{};
        if (api.get_state(i, &st) != ERROR_SUCCESS) continue;

        XInputBatteryInfoRaw bi{};
        DWORD br = api.get_battery(i, kBattDevTypeGamepad, &bi);
        if (verbose) {
            std::printf("[XInput] Slot %lu: ret=%lu type=%u level=%u\n",
                        static_cast<unsigned long>(i),
                        static_cast<unsigned long>(br),
                        static_cast<unsigned>(bi.BatteryType),
                        static_cast<unsigned>(bi.BatteryLevel));
        }
        if (br != ERROR_SUCCESS) continue;

        // 严格过滤有线 / 断开 / 未知类型（如伪装 045E:028E 的第三方 2.4G 接收器会固定报 WIRED）
        if (bi.BatteryType != kBattTypeAlkaline && bi.BatteryType != kBattTypeNimh) {
            continue;
        }

        // 若为蓝牙直连 Xbox 手柄，已由 BluetoothProvider 以 1% 精度接管，过滤以防重复卡片
        if (api.get_caps_ex) {
            XInputCapabilitiesExRaw caps{};
            if (api.get_caps_ex(1, i, 0, &caps) == ERROR_SUCCESS) {
                if (verbose) {
                    std::printf("[XInput] Slot %lu: VID=%04X PID=%04X\n",
                                static_cast<unsigned long>(i),
                                static_cast<unsigned>(caps.VendorId),
                                static_cast<unsigned>(caps.ProductId));
                }
                if (is_xbox_bluetooth_pid(caps.VendorId, caps.ProductId)) {
                    continue;
                }
            }
        }

        DeviceBattery item;
        item.id = "xinput:" + std::to_string(i);
        item.name = (i == 0) ? L"Xbox Wireless Controller"
                             : (L"Xbox Controller #" + std::to_wstring(i + 1));
        item.provider_name = "XInput";
        item.kind = DeviceKind::Gamepad;
        item.connection = ConnectionType::Wireless24G;
        item.percent = level_to_percent(bi.BatteryLevel);
        item.charging = false;
        item.online = true;
        result.push_back(std::move(item));
    }

    return result;
}

} // namespace bl::providers
