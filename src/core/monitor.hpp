#pragma once

#include "core/config.hpp"
#include "core/provider.hpp"
#include "core/types.hpp"
#include "core/win_sync.hpp"

#include <atomic>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

namespace bl {

struct MonitorSnapshot {
    std::vector<DeviceBattery> devices;
    int64_t updated_unix = 0;
};

// 后台轮询调度器：
// - 默认 30 秒轮询一次（不频繁唤醒休眠 2.4G 鼠标）
// - 支持手动刷新与 USB 热插拔即时触发（带防抖）
// - 自动记住离线设备的最后一次已知电量（BatteryTray 风格）
class BatteryMonitor {
public:
    using UpdateCallback = std::function<void()>;

    BatteryMonitor(std::vector<std::unique_ptr<IDeviceProvider>> providers,
                   uint32_t poll_interval_sec = 30);
    ~BatteryMonitor();

    void start(UpdateCallback on_update);
    void stop();

    // 请求立即刷新（非阻塞，带轻微防抖）
    void request_refresh(uint32_t delay_ms = 0);

    // 同步执行一次全量探测（供 --probe 命令行调试使用）
    MonitorSnapshot poll_once_sync(bool verbose = false);

    // 线程安全获取当前设备快照
    MonitorSnapshot snapshot() const;

private:
    static DWORD WINAPI worker_entry(LPVOID param);
    void worker_loop();
    void run_poll_cycle(bool verbose);
    bool reload_aliases_if_changed();

    std::vector<std::unique_ptr<IDeviceProvider>> providers_;
    uint32_t poll_interval_sec_;
    UpdateCallback on_update_;

    std::wstring alias_config_path_;
    bool alias_checked_ = false;
    bool alias_file_exists_ = false;
    FILETIME alias_mtime_{};
    DWORD alias_size_low_ = 0;
    DWORD alias_size_high_ = 0;
    DeviceAliasMap aliases_;

    mutable WinMutex data_mtx_;
    std::unordered_map<std::string, DeviceBattery> cache_;
    std::unordered_map<std::string, std::wstring> default_names_;
    int64_t last_updated_unix_ = 0;

    WinMutex wake_mtx_;
    WinCondVar wake_cv_;
    bool refresh_requested_ = false;
    uint32_t refresh_delay_ms_ = 0;
    std::atomic<bool> running_{false};
    HANDLE worker_ = nullptr;
};

} // namespace bl
