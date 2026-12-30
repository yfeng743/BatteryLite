#include "core/monitor.hpp"

#include <algorithm>

namespace bl {

DWORD WINAPI BatteryMonitor::worker_entry(LPVOID param) {
    static_cast<BatteryMonitor*>(param)->worker_loop();
    return 0;
}

BatteryMonitor::BatteryMonitor(std::vector<std::unique_ptr<IDeviceProvider>> providers,
                               uint32_t poll_interval_sec)
    : providers_(std::move(providers)),
      poll_interval_sec_(poll_interval_sec),
      alias_config_path_(get_exe_dir() + L"\\devices.conf") {}

BatteryMonitor::~BatteryMonitor() {
    stop();
}

void BatteryMonitor::start(UpdateCallback on_update) {
    if (running_.exchange(true)) return;
    on_update_ = std::move(on_update);
    worker_ = CreateThread(nullptr, 0, &BatteryMonitor::worker_entry, this, 0, nullptr);
    if (!worker_) {
        running_.store(false);
    }
}

void BatteryMonitor::stop() {
    if (!running_.exchange(false)) return;
    {
        WinLockGuard lk(wake_mtx_);
        refresh_requested_ = true;
    }
    wake_cv_.notify_all();
    if (worker_) {
        WaitForSingleObject(worker_, INFINITE);
        CloseHandle(worker_);
        worker_ = nullptr;
    }
}

void BatteryMonitor::request_refresh(uint32_t delay_ms) {
    {
        WinLockGuard lk(wake_mtx_);
        if (!refresh_requested_ || delay_ms < refresh_delay_ms_) {
            refresh_delay_ms_ = delay_ms;
        }
        refresh_requested_ = true;
    }
    wake_cv_.notify_one();
}

MonitorSnapshot BatteryMonitor::poll_once_sync(bool verbose) {
    run_poll_cycle(verbose);
    return snapshot();
}

MonitorSnapshot BatteryMonitor::snapshot() const {
    WinLockGuard lk(data_mtx_);
    MonitorSnapshot snap;
    snap.updated_unix = last_updated_unix_;
    snap.devices.reserve(cache_.size());
    for (const auto& [_, dev] : cache_) {
        snap.devices.push_back(dev);
    }

        // 排序规则：在线优先 -> 电量低优先 -> 名称字母序
    std::sort(snap.devices.begin(), snap.devices.end(), [](const DeviceBattery& a, const DeviceBattery& b) {
        if (a.online != b.online) return a.online > b.online;
        int pa = a.percent.value_or(101);
        int pb = b.percent.value_or(101);
        if (pa != pb) return pa < pb;
        return a.name < b.name;
    });
    return snap;
}

void BatteryMonitor::worker_loop() {
    // 启动后立即探测一次
    run_poll_cycle(false);
    if (on_update_) on_update_();

    while (running_.load()) {
        uint32_t delay_ms = 0;
        {
            WinLockGuard lk(wake_mtx_);
            wake_cv_.wait_for_ms(
                wake_mtx_,
                static_cast<DWORD>(poll_interval_sec_) * 1000u,
                [this] { return !running_.load() || refresh_requested_; });
            if (!running_.load()) break;
            delay_ms = refresh_delay_ms_;
            refresh_requested_ = false;
            refresh_delay_ms_ = 0;
        }

        if (delay_ms > 0) {
            WinLockGuard lk(wake_mtx_);
            wake_cv_.wait_for_ms(
                wake_mtx_,
                static_cast<DWORD>(delay_ms),
                [this] { return !running_.load() || (refresh_requested_ && refresh_delay_ms_ == 0); });
            if (!running_.load()) break;
            // lk 已持有 wake_mtx_，直接合并防抖期间的刷新请求（严禁嵌套二次加锁）
            refresh_requested_ = false;
            refresh_delay_ms_ = 0;
        }

        run_poll_cycle(false);
        if (on_update_) on_update_();
    }
}

bool BatteryMonitor::reload_aliases_if_changed() {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    const bool exists = (GetFileAttributesExW(alias_config_path_.c_str(), GetFileExInfoStandard, &fad) != FALSE) &&
                        ((fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0);
    if (alias_checked_) {
        if (!exists && !alias_file_exists_) return false;
        if (exists && alias_file_exists_ &&
            fad.ftLastWriteTime.dwLowDateTime == alias_mtime_.dwLowDateTime &&
            fad.ftLastWriteTime.dwHighDateTime == alias_mtime_.dwHighDateTime &&
            fad.nFileSizeLow == alias_size_low_ &&
            fad.nFileSizeHigh == alias_size_high_) {
            return false;
        }
    }
    alias_checked_ = true;
    alias_file_exists_ = exists;
    DeviceAliasMap next_aliases;
    if (exists) {
        alias_mtime_ = fad.ftLastWriteTime;
        alias_size_low_ = fad.nFileSizeLow;
        alias_size_high_ = fad.nFileSizeHigh;
        next_aliases = load_device_aliases(alias_config_path_);
    } else {
        alias_mtime_ = {};
        alias_size_low_ = 0;
        alias_size_high_ = 0;
    }
    bool changed = (next_aliases != aliases_);
    aliases_ = std::move(next_aliases);
    return changed;
}

void BatteryMonitor::run_poll_cycle(bool verbose) {
    const bool aliases_changed = reload_aliases_if_changed();

    std::vector<DeviceBattery> fresh;
    for (auto& provider : providers_) {
        auto list = provider->poll(verbose);
        for (auto& item : list) {
            fresh.push_back(std::move(item));
        }
    }

    const int64_t now = unix_now_sec();
    std::unordered_map<std::string, bool> seen_ids;

    {
        WinLockGuard lk(data_mtx_);

        // 2.4G HID 接收器在位休眠保活宽限期（10 分钟）：
        // 避免鼠标短时休眠在关闭“显示离线设备”后从卡片突然消失；
        // 若超过 10 分钟持续无响应（如拿到其他电脑有线使用或关机），自动转为真正离线，绝不长期误导。
        constexpr int64_t kWireless24GSleepGraceSec = 600;

        // 更新本次扫到的设备；若设备在线但暂时休眠没返回电量，保留上次已知电量；
        // 若设备从“离线/接收器名”恢复为“在线/真实型号名”，立即覆盖为最新在线状态与名称
        for (auto& dev : fresh) {
            if (!dev.name.empty()) {
                default_names_[dev.id] = dev.name;
            }
            bool has_alias = false;
            if (!aliases_.empty()) {
                auto ait = aliases_.find(dev.id);
                if (ait != aliases_.end() && !ait->second.empty()) {
                    dev.name = ait->second;
                    has_alias = true;
                }
            }

            seen_ids[dev.id] = true;
            auto it = cache_.find(dev.id);
            if (it != cache_.end()) {
                const bool is_dongle_hid =
                    (dev.connection == ConnectionType::Wireless24G) &&
                    (dev.provider_name != "XInput") &&
                    (dev.provider_name.rfind("ble_", 0) != 0);

                if (!dev.online && is_dongle_hid &&
                    it->second.percent.has_value() &&
                    it->second.last_seen_unix > 0 &&
                    (now - it->second.last_seen_unix) <= kWireless24GSleepGraceSec) {
                    // 宽限期内保留上次已知电量并维持在线展示，但不刷新 last_seen_unix 且关闭充电态
                    dev.online = true;
                    dev.charging = false;
                    dev.percent = it->second.percent;
                    if (!has_alias && !aliases_changed && !it->second.name.empty()) dev.name = it->second.name;
                    dev.last_seen_unix = it->second.last_seen_unix;
                    it->second = std::move(dev);
                    continue;
                }

                if (!dev.percent.has_value() && it->second.percent.has_value()) {
                    dev.percent = it->second.percent;
                }
                if (!has_alias && !aliases_changed && (dev.name.empty() || (!dev.online && !it->second.name.empty()))) {
                    dev.name = it->second.name;
                }
                if (!dev.online && it->second.last_seen_unix > 0) {
                    dev.last_seen_unix = it->second.last_seen_unix;
                } else if (dev.online) {
                    dev.last_seen_unix = now;
                }
                it->second = std::move(dev);
            } else {
                if (dev.online) {
                    dev.last_seen_unix = now;
                }
                cache_.emplace(dev.id, std::move(dev));
            }
        }

        // 本次未出现的旧设备标记为离线，但保留其最后一次电量记录（最长保留 24 小时）
        for (auto it = cache_.begin(); it != cache_.end(); ) {
            if (!seen_ids.contains(it->first)) {
                it->second.online = false;
                it->second.charging = false;
                if (it->second.last_seen_unix > 0 && (now - it->second.last_seen_unix) > 86400) {
                    default_names_.erase(it->first);
                    it = cache_.erase(it);
                    continue;
                }
            }
            if (aliases_changed) {
                auto ait = aliases_.find(it->first);
                if (ait != aliases_.end() && !ait->second.empty()) {
                    it->second.name = ait->second;
                } else {
                    auto dit = default_names_.find(it->first);
                    if (dit != default_names_.end() && !dit->second.empty()) {
                        it->second.name = dit->second;
                    }
                }
            }
            ++it;
        }

        last_updated_unix_ = now;
    }
}

} // namespace bl
