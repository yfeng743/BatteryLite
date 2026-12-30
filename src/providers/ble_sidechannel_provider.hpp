#pragma once

#include "core/config.hpp"
#include "core/provider.hpp"
#include "core/win_sync.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bl::providers {

struct BleBatteryReading {
    bool ok = false;
    std::optional<uint8_t> percent;
    bool charging = false;
    bool low_battery = false;
    std::string device_name; // GAP 0x2A00 或广播名
};

#ifdef BL_BUILD_SETUP
struct BleSideChannelMatch {
    std::string engine;      // "ble_krly" / "ble_keylinker" / "ble_gatt_batt" / "ble_apple"
    uint64_t ble_addr = 0;   // 48-bit BLE MAC（ble_apple 为 0，改用 model_id 匹配以兼容 Apple 随机 MAC 轮换）
    uint16_t model_id = 0;   // ble_apple 专用：Apple Continuity 16 位型号码（如 0x0620 = Beats Solo 3）
    DeviceKind kind = DeviceKind::Gamepad;
    std::string name;        // 展示名（UTF-8）
    int16_t rssi = -100;
    uint8_t percent = 0;
    bool charging = false;
    bool live_battery = true; // false = 已确认本机蓝牙连接，暂未收到首帧广播（仍可自动建规）
};
#endif

// 按指定协议家族直接查询单台 BLE 侧信道设备电量（读完即取消订阅并关闭 WinRT 连接）
BleBatteryReading query_ble_sidechannel_battery(const std::string& engine,
                                                uint64_t ble_addr,
                                                bool verbose = false);

#ifdef BL_BUILD_SETUP
// 仅由 BatteryLite-Setup-BLE.exe 调用：白名单扫描并实测并发 BLE 侧信道手柄
// 严格过滤手表/手机等无关设备，只返回实测读电成功的手柄侧信道
std::vector<BleSideChannelMatch> scan_ble_sidechannel_gamepads(uint32_t scan_ms = 3800,
                                                               bool verbose = false);
#endif

// 路径 1：并发 BLE 侧信道电量提供器（仅在 BatteryLite-BLE.exe 中启用）
// - 延迟加载 combase.dll / WinRT BLE：devices.conf 无 ble_* 条目时 0 内存开销
// - 支持 XInput 在线门控：2.4G 手柄未连接时 <0.1ms 直接跳过，不触碰 BLE
// - 55 秒独立节流 + 读完秒断：不阻塞 30s 主轮询、不霸占手机调参 App 连接
class BleSideChannelProvider final : public IDeviceProvider {
public:
    explicit BleSideChannelProvider(std::wstring config_path);

    std::string_view name() const override { return "BLE-SideChannel"; }
    std::vector<DeviceBattery> poll(bool verbose = false) override;

private:
    void reload_rules_if_changed();

    struct CachedState {
        bool last_gate_online = false;
        uint64_t last_poll_ms = 0;
        uint64_t last_seen_ms = 0;
        std::optional<uint8_t> last_percent;
        bool last_charging = false;
        bool last_ok = false;
    };

    std::wstring config_path_;
    WinMutex mtx_;
    bool file_checked_ = false;
    bool file_exists_ = false;
    FILETIME last_write_time_{};
    DWORD last_size_low_ = 0;
    DWORD last_size_high_ = 0;
    std::vector<DeviceProtocolRule> ble_rules_;
    std::map<uint64_t, CachedState> cache_;
    std::map<uint16_t, CachedState> apple_cache_;
    std::map<uint64_t, CachedState> fastpair_cache_;
    uint64_t last_apple_scan_ms_ = 0;
    uint64_t last_fastpair_scan_ms_ = 0;
};

} // namespace bl::providers
