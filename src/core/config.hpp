#pragma once

#include "core/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace bl {

// 单条声明式 2.4G HID 协议规则（用于 catalog/protocols.conf 与本机精简 devices.conf）
struct DeviceProtocolRule {
    std::string id;                // 规则唯一 ID（如 "atk:3554:f58a"）
    std::string name;              // 默认展示名（UTF-8）
    DeviceKind kind = DeviceKind::Generic;

    uint16_t vid = 0;
    uint16_t pid = 0;              // 0 表示匹配 pid_min..pid_max 区间或该 VID 下全部符合 UsagePage 的设备
    uint16_t pid_min = 0;
    uint16_t pid_max = 0;
    uint16_t usage_page = 0xFF00;
    uint16_t usage = 0;            // 0 表示不限制 usage
    std::string product_contains;  // 可选：USB 产品名包含关键词（不区分大小写）

    // 引擎类型：
    // - "rawm"        : RAWM 2.4G Nordic ESB JSON 引擎（兼容旧名 "builtin_rawm"）
    // - "hid_query"   : 通用 Output Report 写入 + Input Report 读取指定偏移字节
    // - "hid_feature" : 通用 SetFeature + GetFeature 读取指定偏移字节
    std::string engine = "hid_query";

    std::vector<uint8_t> tx_bytes; // 发送的查询报文（含 Report ID）
    uint8_t feature_report_id = 0; // hid_feature 读取时的 Report ID
    int match_offset = -1;         // 可选：校验响应包特征字节的位置（-1 不校验）
    uint8_t match_value = 0;
    int bat_offset = 6;            // 电量百分比（或原始档位）在响应包中的字节偏移
    int bat_max = 100;             // 满电原始值（默认 100；部分手柄/耳机满电是 4 或 10，自动换算到 0..100%）
    int chg_offset = -1;           // 充电状态字节偏移（-1 表示无）
    uint8_t chg_mask = 0x01;       // 充电位掩码

    // 并发 BLE 侧信道扩展字段（仅 BatteryLite-BLE.exe 使用；标准版安全忽略）
    // engine 可选："ble_krly" / "ble_keylinker" / "ble_gatt_batt"
    uint64_t ble_addr = 0;         // 48-bit BLE MAC（如 0xA05A590FFF47）
    bool xinput_gate = true;       // true = 仅在检测到 XInput 手柄在线时才轻连 BLE 读电

    bool is_ble_sidechannel() const {
        return engine == "ble_krly" || engine == "ble_keylinker" || engine == "ble_gatt_batt";
    }

    bool matches_device(uint16_t dev_vid, uint16_t dev_pid, uint16_t dev_up,
                        uint16_t dev_u, const std::wstring& dev_product) const;
};

// 获取当前可执行文件所在目录
std::wstring get_exe_dir();

// 解析 / 写入轻量级 [device] 配置文件（零第三方依赖）
std::vector<DeviceProtocolRule> load_protocol_rules_from_string(const std::string& content);
std::vector<DeviceProtocolRule> load_protocol_rules(const std::wstring& file_path);
std::vector<uint8_t> parse_hex_bytes(const std::string& hex_str);
DeviceKind str_to_kind(const std::string& s);

#ifdef BL_BUILD_SETUP
std::vector<DeviceProtocolRule> merge_protocol_rules(const std::vector<DeviceProtocolRule>& base,
                                                     const std::vector<DeviceProtocolRule>& extra);
bool save_protocol_rules(const std::wstring& file_path,
                         const std::vector<DeviceProtocolRule>& rules,
                         const std::string& header_comment = "");
std::string format_hex_bytes(const std::vector<uint8_t>& bytes);
const char* kind_to_str(DeviceKind kind);
#endif

} // namespace bl
