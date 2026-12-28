#include "providers/config_hid_provider.hpp"

#include "core/hid_transport.hpp"
#include "core/protocol_engines.hpp"

#include <cstdio>

namespace bl::providers {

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
    {
        WinLockGuard lk(mtx_);
        rules_copy = rules_;
    }

    std::vector<DeviceBattery> result;
    if (rules_copy.empty()) return result;

    for (const auto& rule : rules_copy) {
        if (rule.is_ble_sidechannel()) continue;

        auto infos = HidDevice::enumerate(rule.vid, rule.pid);
        for (const auto& info : infos) {
            if (!rule.matches_device(info.vid, info.pid, info.usage_page, info.usage, info.product)) {
                continue;
            }

            char id_buf[48]{};
            std::snprintf(id_buf, sizeof(id_buf), "cfg:%04x:%04x", info.vid, info.pid);

            DeviceBattery item;
            item.id = id_buf;
            item.name = !rule.name.empty() ? utf8_to_wide(rule.name)
                                           : (info.product.empty() ? L"2.4G 无线外设" : info.product);
            item.provider_name = rule.engine;
            item.kind = rule.kind;
            item.connection = ConnectionType::Wireless24G;

            auto qr = query_protocol_rule(rule, info, verbose, false);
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
            }
            result.push_back(std::move(item));
            break;
        }
    }

    return result;
}

} // namespace bl::providers
