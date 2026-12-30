#pragma once

#include "core/config.hpp"
#include "core/protocol_engines.hpp"
#include "core/provider.hpp"
#include "core/win_sync.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace bl::providers {

// 数据驱动的极简 2.4G HID Provider：
// 仅加载并轮询本机 devices.conf 里用户实际拥有的设备规则（免编译动态扩展，零多余扫描）。
class ConfigHidProvider final : public IDeviceProvider {
public:
    explicit ConfigHidProvider(std::wstring config_path);

    std::string_view name() const override { return "ConfigHID"; }
    std::vector<DeviceBattery> poll(bool verbose = false) override;

    void reload();

private:
    struct PollGateState {
        uint64_t first_seen_ms = 0;
        uint64_t last_poll_ms = 0;
        uint64_t backoff_until_ms = 0;
        uint8_t fail_streak = 0;
        bool has_result = false;
        ProtocolQueryResult last_result;
    };

    std::wstring config_path_;
    mutable WinMutex mtx_;
    bool file_checked_ = false;
    bool file_exists_ = false;
    bool first_poll_done_ = false;
    FILETIME last_write_time_{};
    DWORD last_size_low_ = 0;
    DWORD last_size_high_ = 0;
    std::vector<DeviceProtocolRule> rules_;
    std::unordered_map<std::string, PollGateState> gate_states_;
};

} // namespace bl::providers
