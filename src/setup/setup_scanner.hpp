#pragma once

#include "core/config.hpp"
#include "core/hid_transport.hpp"
#include "core/protocol_engines.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace bl::setup {

struct XInputControllerEntry {
    std::string vid_pid;
    std::string name;
};

enum class SetupItemState {
    BuiltIn,        // 已内置支持（蓝牙 / 原生 XInput / RAWM）
    ActiveRule,     // 已在 devices.conf 中启用
    CatalogAdded,   // 命中 52 条协议库并自动写入
    PendingConfirm, // 自动试探命中，等待用户核对后点击“确认写入 / 跳过”
    ConfirmedAdded, // 用户已确认写入
    Skipped,        // 用户已跳过
};

struct SetupDeviceItem {
    SetupItemState state = SetupItemState::BuiltIn;
    std::string device_id;    // 与主程序一致的设备 ID（用于 [alias] 自定义改名）
    std::wstring default_name; // 硬件/规则默认名（用于恢复默认）
    std::wstring name;
    std::wstring subtitle;
    std::string engine;
    std::string match_reason;
    std::string vid_pid;
    DeviceKind kind = DeviceKind::Generic;
    ConnectionType connection = ConnectionType::Wireless24G;
    std::optional<uint8_t> percent;
    bool online = false;
    bool charging = false;
    bool strong_verified = true;
    DeviceProtocolRule pending_rule;
};

struct SetupScanResult {
    size_t catalog_rule_count = 0;
    size_t embedded_rule_count = 0;
    size_t external_rule_count = 0;
    bool deep_probe = false;
    bool dump_feedback = false;
    bool ble_edition = false;

    std::vector<SetupDeviceItem> supported_items;
    std::vector<SetupDeviceItem> pending_items;
    std::vector<HidDeviceInfo> unknown_hid;
    std::vector<XInputControllerEntry> unresolved_xinput;
    std::vector<DeviceProtocolRule> active_rules;
    DeviceAliasMap aliases;

    size_t added_count = 0;
    bool config_dirty = false;
    bool config_saved = false;
    bool notified_running_app = false;

    std::string feedback_report;
    std::wstring cfg_path;
    std::wstring report_path;
};

// 执行完整扫描（可在后台线程异步调用，不阻塞 UI）：
// - auto_accept_probed=true  : 命令行 --auto 模式，强校验命中自动写入
// - auto_accept_probed=false : GUI 模式，未收录自动探测命中放入 pending_items 待用户点按钮确认
SetupScanResult run_setup_scan(bool deep_probe,
                               bool dump_feedback,
                               bool auto_accept_probed,
                               bool zh);

// 写入 devices.conf、更新/清理 unknown_devices_report.txt 并通知运行中的 BatteryLite 热重载
bool save_and_notify_setup_config(SetupScanResult& res, bool zh, bool force_save = false);

// 用户在 GUI 中对 supported_items[idx] 自定义显示名称（传空字符串则恢复默认名）
bool rename_supported_item(SetupScanResult& res, size_t item_idx, const std::wstring& new_name, bool zh);

// 用户在 GUI 中对 pending_items[idx] 点击“确认写入”或“跳过”
bool confirm_pending_item(SetupScanResult& res, size_t pending_idx, bool accept, bool zh);

// 剪贴板复制 & 启动主程序辅助函数
bool copy_utf8_to_clipboard(const std::string& utf8);
void launch_main_app();

} // namespace bl::setup
