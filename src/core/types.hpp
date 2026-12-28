#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <windows.h>

namespace bl {

enum class DeviceKind : uint8_t {
    Mouse,
    Gamepad,
    Headset,
    Keyboard,
    Generic,
};

enum class ConnectionType : uint8_t {
    Wireless24G,
    Bluetooth,
    UsbWired,
};

struct DeviceBattery {
    std::string id;                   // 稳定唯一标识（如 "rawm:1915:232a" 或 "bt:aabbccddeeff"）
    std::wstring name;                // 显示名称（UTF-16，供 Win32/DirectWrite 渲染）
    std::string provider_name;        // 来源模块名（用于调试/日志）
    DeviceKind kind = DeviceKind::Generic;
    ConnectionType connection = ConnectionType::Wireless24G;

    std::optional<uint8_t> percent;   // 0..100；设备休眠或暂未读到时为 nullopt
    bool charging = false;
    bool online = true;
    int64_t last_seen_unix = 0;       // 最后一次成功读到状态的时间戳（秒）
};

inline std::wstring utf8_to_wide(const std::string& utf8) {
    if (utf8.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

inline std::string wide_to_utf8(const std::wstring& wide) {
    if (wide.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

inline int64_t unix_now_sec() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

} // namespace bl
