#include "providers/xinput_provider.hpp"

#include <cstdio>
#include <windows.h>

namespace bl::providers {

namespace {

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

struct XInputBatteryInfoRaw {
    BYTE BatteryType;
    BYTE BatteryLevel;
};

using FnXInputGetState = DWORD(WINAPI*)(DWORD, XInputStateRaw*);
using FnXInputGetBatteryInformation = DWORD(WINAPI*)(DWORD, BYTE, XInputBatteryInfoRaw*);

struct XInputApi {
    HMODULE mod = nullptr;
    FnXInputGetState get_state = nullptr;
    FnXInputGetBatteryInformation get_battery = nullptr;
    bool init_done = false;
};

const XInputApi& get_xinput_api() {
    static XInputApi api;
    if (!api.init_done) {
        api.init_done = true;
        api.mod = LoadLibraryW(L"xinput1_4.dll");
        if (!api.mod) api.mod = LoadLibraryW(L"xinput1_3.dll");
        if (api.mod) {
            api.get_state = reinterpret_cast<FnXInputGetState>(
                reinterpret_cast<void*>(GetProcAddress(api.mod, "XInputGetState")));
            api.get_battery = reinterpret_cast<FnXInputGetBatteryInformation>(
                reinterpret_cast<void*>(GetProcAddress(api.mod, "XInputGetBatteryInformation")));
        }
    }
    return api;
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
