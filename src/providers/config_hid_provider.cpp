#include "providers/config_hid_provider.hpp"

#include "core/hid_transport.hpp"
#include "core/keyboard_activity.hpp"
#include "core/protocol_engines.hpp"

#include <algorithm>
#include <cstdio>
#include <unordered_set>

namespace bl::providers {

namespace {

struct PollPolicy {
    uint64_t min_interval_ms = 0;
    uint64_t hotplug_settle_ms = 0;
    bool use_backoff = false;
    bool kbd_activity_gate = false;
};

PollPolicy get_poll_policy(const DeviceProtocolRule& rule, const HidDeviceInfo& info) {
    PollPolicy p{};

    // Razer BlackShark V3 / V3 Pro：高频主动轮询会触发 2.4G 射频复位或重启，严格限频 >= 300s
    if (info.vid == 0x1532 &&
        (info.pid == 0x0576 || info.pid == 0x0577 || info.pid == 0x0579 ||
         info.pid == 0x057A || info.pid == 0x0A55 || info.pid == 0x0A4E ||
         info.pid == 0x101E)) {
        p.min_interval_ms = 300000ULL;
        p.hotplug_settle_ms = 10000ULL;
        p.use_backoff = true;
        return p;
    }

    // HyperX Cloud Stinger 2 Wireless / Razer Barracuda X 2022：限频 >= 60s + 热插拔 15s 静默 + 退避
    if ((info.vid == 0x03F0 && info.pid == 0x0D93) ||
        (info.vid == 0x1532 && (info.pid == 0x054E || info.pid == 0x0550))) {
        p.min_interval_ms = 60000ULL;
        p.hotplug_settle_ms = 15000ULL;
        p.use_backoff = true;
        return p;
    }

    // 易唤醒 2.4G 键盘：静默 >= 30s 跳过主动写入；活跃期也限频 >= 180s 防打扰
    if (is_write_wake_keyboard_rule(rule)) {
        p.min_interval_ms = 180000ULL;
        p.kbd_activity_gate = true;
    }
    return p;
}

} // namespace

ConfigHidProvider::ConfigHidProvider(std::wstring config_path)
    : config_path_(std::move(config_path)) {
    reload();
}

void ConfigHidProvider::reload() {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    const bool exists = (GetFileAttributesExW(config_path_.c_str(), GetFileExInfoStandard, &fad) != FALSE) &&
                        ((fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0);
    {
        WinLockGuard lk(mtx_);
        if (file_checked_) {
            if (!exists && !file_exists_) return;
            if (exists && file_exists_ &&
                fad.ftLastWriteTime.dwLowDateTime == last_write_time_.dwLowDateTime &&
                fad.ftLastWriteTime.dwHighDateTime == last_write_time_.dwHighDateTime &&
                fad.nFileSizeLow == last_size_low_ &&
                fad.nFileSizeHigh == last_size_high_) {
                return;
            }
        }
    }

    auto loaded = exists ? load_protocol_rules(config_path_) : std::vector<DeviceProtocolRule>{};
    WinLockGuard lk(mtx_);
    file_checked_ = true;
    file_exists_ = exists;
    if (exists) {
        last_write_time_ = fad.ftLastWriteTime;
        last_size_low_ = fad.nFileSizeLow;
        last_size_high_ = fad.nFileSizeHigh;
    } else {
        last_write_time_ = {};
        last_size_low_ = 0;
        last_size_high_ = 0;
    }
    rules_ = std::move(loaded);
}

std::vector<DeviceBattery> ConfigHidProvider::poll(bool verbose) {
    reload();

    std::vector<DeviceProtocolRule> rules_copy;
    bool is_startup_poll = false;
    {
        WinLockGuard lk(mtx_);
        rules_copy = rules_;
        is_startup_poll = !first_poll_done_;
        first_poll_done_ = true;
    }

    std::vector<DeviceBattery> result;
    if (rules_copy.empty()) {
        keyboard_activity_sync({}, {});
        return result;
    }

    // 每轮仅枚举一次系统 HID，同时同步键盘休眠防唤醒 RAWINPUT 监控列表
    auto all_hid = HidDevice::enumerate(0, 0);
    keyboard_activity_sync(all_hid, rules_copy);

    // 预统计同一 (VID, PID) 是否被多条不同规则命中（如 ASUS Omni 接收器同时配对键盘 FF00 + 鼠标 FF01）
    std::unordered_map<uint32_t, int> rules_per_vidpid;
    for (const auto& rule : rules_copy) {
        if (rule.is_ble_sidechannel()) continue;
        std::unordered_set<uint32_t> hit_vp;
        for (const auto& info : all_hid) {
            if (!rule.matches_device(info.vid, info.pid, info.usage_page, info.usage,
                                     info.product, info.input_report_len, info.output_report_len)) {
                continue;
            }
            hit_vp.insert((static_cast<uint32_t>(info.vid) << 16) | info.pid);
        }
        for (uint32_t vp : hit_vp) {
            rules_per_vidpid[vp]++;
        }
    }

    const uint64_t now_ms = GetTickCount64();
    std::unordered_set<std::string> seen_gate_keys;

    for (const auto& rule : rules_copy) {
        if (rule.is_ble_sidechannel()) continue;

        // 按物理 USB 容器去重（同一接收器的多个子接口只选首条，不同物理接收器全部保留并独立轮询）
        std::vector<const HidDeviceInfo*> physical_matches;
        for (const auto& info : all_hid) {
            if (!rule.matches_device(info.vid, info.pid, info.usage_page, info.usage,
                                     info.product, info.input_report_len, info.output_report_len)) {
                continue;
            }
            bool dup_container = false;
            for (const auto* prev : physical_matches) {
                if (prev->vid == info.vid && prev->pid == info.pid &&
                    !info.container_id.empty() && prev->container_id == info.container_id) {
                    dup_container = true;
                    break;
                }
            }
            if (!dup_container) {
                physical_matches.push_back(&info);
            }
        }

        const bool multi_instance = (physical_matches.size() >= 2);
        for (const auto* info_ptr : physical_matches) {
            const auto& info = *info_ptr;
            const uint32_t vp_key = (static_cast<uint32_t>(info.vid) << 16) | info.pid;
            const bool multi_role_dongle = (rules_per_vidpid[vp_key] >= 2);

            char id_buf[80]{};
            if (multi_role_dongle) {
                if (multi_instance && !info.container_id.empty()) {
                    std::string short_cid = info.container_id.substr(0, 8);
                    std::snprintf(id_buf, sizeof(id_buf), "cfg:%04x:%04x:%04x#%s",
                                  info.vid, info.pid, info.usage_page, short_cid.c_str());
                } else {
                    std::snprintf(id_buf, sizeof(id_buf), "cfg:%04x:%04x:%04x",
                                  info.vid, info.pid, info.usage_page);
                }
            } else if (multi_instance && !info.container_id.empty()) {
                std::string short_cid = info.container_id.substr(0, 8);
                std::snprintf(id_buf, sizeof(id_buf), "cfg:%04x:%04x#%s",
                              info.vid, info.pid, short_cid.c_str());
            } else {
                std::snprintf(id_buf, sizeof(id_buf), "cfg:%04x:%04x", info.vid, info.pid);
            }

            DeviceBattery item;
            item.id = id_buf;
            item.name = !rule.name.empty() ? utf8_to_wide(rule.name)
                                           : (info.product.empty() ? L"2.4G 无线外设" : info.product);
            item.provider_name = rule.engine;
            item.kind = rule.kind;
            item.connection = ConnectionType::Wireless24G;

            const std::string gate_key = item.id + "|" + info.container_id;
            seen_gate_keys.insert(gate_key);

            const PollPolicy pol = get_poll_policy(rule, info);
            bool skip_query = false;
            ProtocolQueryResult qr;

            if (!verbose && (pol.min_interval_ms > 0 || pol.hotplug_settle_ms > 0 ||
                             pol.use_backoff || pol.kbd_activity_gate)) {
                auto& st = gate_states_[gate_key];
                if (st.first_seen_ms == 0) {
                    // 仅对运行期间新热插拔进来的接收器执行 settle 静默，启动时已在线设备不延迟
                    st.first_seen_ms = is_startup_poll ? 1ULL : now_ms;
                }

                if (pol.hotplug_settle_ms > 0 && st.first_seen_ms > 1ULL &&
                    now_ms >= st.first_seen_ms &&
                    (now_ms - st.first_seen_ms) < pol.hotplug_settle_ms) {
                    skip_query = true;
                    if (st.has_result) qr = st.last_result;
                } else if (pol.use_backoff && st.backoff_until_ms > now_ms) {
                    skip_query = true;
                    if (st.has_result) qr = st.last_result;
                } else if (pol.kbd_activity_gate && st.has_result &&
                           keyboard_activity_is_quiet(info.container_id, 30000ULL)) {
                    // 键盘静默 >= 30s：跳过主动写入以防唤醒背光/休眠，沿用最近读数
                    skip_query = true;
                    qr = st.last_result;
                } else if (pol.min_interval_ms > 0 && st.last_poll_ms > 0 &&
                           now_ms >= st.last_poll_ms &&
                           (now_ms - st.last_poll_ms) < pol.min_interval_ms) {
                    // 键盘若上次离线且刚恢复按键活动，允许立即刷新一次
                    bool kbd_just_woke = pol.kbd_activity_gate && st.has_result &&
                                         !st.last_result.ok &&
                                         !keyboard_activity_is_quiet(info.container_id, 30000ULL);
                    if (!kbd_just_woke) {
                        skip_query = true;
                        if (st.has_result) qr = st.last_result;
                    }
                }
            }

            if (!skip_query) {
                qr = query_protocol_rule(rule, info, verbose, false);
                if (!verbose && (pol.min_interval_ms > 0 || pol.hotplug_settle_ms > 0 ||
                                 pol.use_backoff || pol.kbd_activity_gate)) {
                    auto& st = gate_states_[gate_key];
                    st.last_poll_ms = now_ms;
                    st.has_result = true;
                    st.last_result = qr;
                    if (qr.ok) {
                        st.fail_streak = 0;
                        st.backoff_until_ms = 0;
                    } else if (pol.use_backoff) {
                        if (st.fail_streak < 4) st.fail_streak++;
                        uint64_t wait_ms = std::min<uint64_t>(300000ULL, 60000ULL << (st.fail_streak - 1));
                        st.backoff_until_ms = now_ms + wait_ms;
                    }
                }
            }

            if (qr.ok) {
                item.online = true;
                item.percent = qr.percent;
                item.charging = qr.charging;
                if (!qr.device_name.empty()) {
                    item.name = utf8_to_wide(qr.device_name);
                }
            } else {
                // 接收器已插但设备未响应（关机/深睡）-> 明确标记离线，开机后下次刷新自动恢复在线
                item.online = false;
                item.percent = std::nullopt;
                if (!qr.device_name.empty() && !multi_instance) {
                    item.name = utf8_to_wide(qr.device_name);
                }
            }
            result.push_back(std::move(item));
        }
    }

    // 移除已拔出设备的门控状态，确保重新插入时重置热插拔静默与退避计时
    for (auto it = gate_states_.begin(); it != gate_states_.end(); ) {
        if (!seen_gate_keys.contains(it->first)) {
            it = gate_states_.erase(it);
        } else {
            ++it;
        }
    }

    return result;
}

} // namespace bl::providers
