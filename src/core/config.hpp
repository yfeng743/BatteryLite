#pragma once

#include "core/types.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace bl {

inline constexpr const char* kAppVersion = "1.2.0";

using DeviceAliasMap = std::unordered_map<std::string, std::wstring>;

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
    uint16_t req_in_len = 0;       // 可选：严格限定 InputReportByteLength（0 表示不限）
    uint16_t req_out_len = 0;      // 可选：严格限定 OutputReportByteLength（0 表示不限）
    std::string product_contains;  // 可选：USB 产品名包含关键词（不区分大小写）

    // 引擎类型：
    // - "rawm"        : RAWM 2.4G Nordic ESB JSON 引擎（兼容旧名 "builtin_rawm"）
    // - "hid_query"   : 通用 Output Report 写入 + Input Report 读取指定偏移字节
    // - "hid_feature" : 通用 SetFeature + GetFeature 读取指定偏移字节
    std::string engine = "hid_query";

    std::vector<uint8_t> tx_bytes;       // 发送的查询报文（含 Report ID）
    uint8_t feature_report_id = 0;       // hid_feature 读取时的 Report ID
    int match_offset = -1;               // 校验响应包起始偏移（配 match_value 或 match_hex；-1 不校验）
    uint8_t match_value = 0;
    std::vector<int16_t> match_pattern;  // 可选多字节匹配模板（0..255 精确匹配，-1 为 ?? 通配）
    int bat_offset = 6;                  // 电量百分比（或原始档位/电压）在响应包中的字节偏移
    uint8_t bat_mask = 0xFF;             // 电量原始值位掩码（如 0x7F 取低 7 位）
    uint8_t bat_shift = 0;               // 电量原始值右移位数
    uint8_t bat_width = 1;               // 1=u8, 2=u16le, 3=u16be（支持毫伏电压或千分比）
    bool bat_invert = false;             // true=对响应帧逐字节按位取反（~byte，如迈从反码 Feature）
    bool bat_zero_full = false;          // true=raw==0 映射为 100%（如 Ninjutso Sora V2）
    int bat_min = 0;                     // 0% 对应的原始下限（默认 0）
    int bat_max = 100;                   // 满电原始值（默认 100；自动换算到 0..100%）
    int online_offset = -1;              // 可选：设备在线状态字节偏移（-1 不校验）
    int online_value = -1;               // -1 表示非 0 即在线；>=0 表示必须等于该值
    int chg_offset = -1;                 // 充电状态字节偏移（-1 表示无）
    uint8_t chg_mask = 0x01;             // 充电位掩码
    int chg_value = -1;                  // -1 表示 (byte&mask)!=0；>=0 表示 (byte&mask)==chg_value
    std::vector<uint8_t> tx2_bytes;      // 可选第二步查询报文（如独立充电查询或两步握手）
    std::vector<int16_t> match2_pattern; // 可选第二步响应多字节匹配模板
    int match2_offset = 0;               // 第二步匹配起始偏移
    uint16_t delay_ms = 0;               // 写/SetFeature 后等待毫秒数（0..500）
    uint8_t read_retries = 5;            // 读响应/跳过休眠帧的最大重试次数（1..12）
    std::string checksum;                // 可选自动校验和："compx" / "xor" / "sum8" / "neg_sum8"

    // 并发 BLE 侧信道 / Apple BLE 广播扩展字段（仅 BatteryLite-BLE.exe 使用；标准版安全忽略）
    // engine 可选："ble_krly" / "ble_keylinker" / "ble_gatt_batt" / "ble_apple"
    uint64_t ble_addr = 0;         // 48-bit BLE MAC（如 0xA05A590FFF47；ble_apple 用 vid=004C + pid=型号码）
    bool xinput_gate = true;       // true = 仅在检测到 XInput 手柄在线时才轻连 BLE 读电

    bool is_ble_sidechannel() const {
        return engine == "ble_krly" || engine == "ble_keylinker" ||
               engine == "ble_gatt_batt" || engine == "ble_apple" ||
               engine == "ble_fastpair";
    }

    bool matches_device(uint16_t dev_vid, uint16_t dev_pid, uint16_t dev_up,
                        uint16_t dev_u, const std::wstring& dev_product,
                        uint16_t dev_in_len = 0, uint16_t dev_out_len = 0) const;
};

// 获取当前可执行文件所在目录
std::wstring get_exe_dir();

// 解析 / 写入轻量级 [device] 与 [alias] 配置文件（零第三方依赖）
std::vector<DeviceProtocolRule> load_protocol_rules_from_string(const std::string& content);
std::vector<DeviceProtocolRule> load_protocol_rules(const std::wstring& file_path);
DeviceAliasMap load_device_aliases_from_string(const std::string& content);
DeviceAliasMap load_device_aliases(const std::wstring& file_path);
std::vector<uint8_t> parse_hex_bytes(const std::string& hex_str);
std::vector<int16_t> parse_hex_pattern(const std::string& hex_str);
DeviceKind str_to_kind(const std::string& s);

#ifdef BL_BUILD_SETUP
std::vector<DeviceProtocolRule> merge_protocol_rules(const std::vector<DeviceProtocolRule>& base,
                                                     const std::vector<DeviceProtocolRule>& extra);
bool save_protocol_rules(const std::wstring& file_path,
                         const std::vector<DeviceProtocolRule>& rules,
                         const std::string& header_comment = "",
                         const DeviceAliasMap* aliases = nullptr);
std::string format_hex_bytes(const std::vector<uint8_t>& bytes);
std::string format_hex_pattern(const std::vector<int16_t>& pat);
const char* kind_to_str(DeviceKind kind);
#endif

} // namespace bl
