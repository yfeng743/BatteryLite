#pragma once

#include "core/config.hpp"
#include "core/hid_transport.hpp"

#include <optional>
#include <string>
#include <vector>

namespace bl {

struct ProtocolQueryResult {
    bool ok = false;                 // 收到合法响应（设备在线）
    std::optional<uint8_t> percent;  // 0..100；若设备仅报告充电无百分比则为 nullopt
    bool charging = false;
    std::string device_name;         // 可选：设备固件实时回报的真实型号名（如 RAWM JSON / 飞智型号 ID）
    std::string hardware_id;         // 可选：固件回报的硬件序列号（如飞智 4 字节序列号）
};

#ifdef BL_BUILD_SETUP
struct AutoProbeMatch {
    bool matched = false;
    bool strong_verified = false;    // true=零写入/带强校验和或两步握手；false=仅深度试探弱回显
    DeviceProtocolRule synthesized_rule;
    ProtocolQueryResult live_result;
    std::string match_reason;
};

// 零写入 HID 报告描述符只读指纹（用于 Setup 开发者协议反馈卡片）
struct HidReportFingerprint {
    bool valid = false;
    bool has_std_battery = false;
    std::vector<uint8_t> input_report_ids;
    std::vector<uint8_t> output_report_ids;
    std::vector<uint8_t> feature_report_ids;
};
#endif

// 统一多协议族查询引擎（供 ConfigHidProvider 与 BatteryLite-Setup 共享）：
// 支持：
// - rawm                : RAWM / SADES 2.4G 无线鼠标（Nordic ESB JSON 分片协议，兼容旧名 builtin_rawm）
// - hid_std_batt        : 标准 USB-IF HID 电池用量（UsagePage 0x06/0x20 或 0x85/0x66，纯只读）
// - hid_query           : 增强声明式 Output->Input 查询（支持多字节匹配、掩码、电压映射、两步查充电与校验和）
// - hid_feature         : 增强声明式 SetFeature->GetFeature 查询
// - hidpp20             : 罗技 HID++ 2.0（鼠标/键盘 + G PRO/G733/G535/G533/G935 无线耳机电压曲线）
// - razer               : 雷蛇 90 字节无线鼠标/键盘协议（XOR 校验）
// - razer_headset       : 雷蛇无线耳机（BlackShark V3/V2 HS/V2 Pro/V3 X、Kraken V4、Barracuda X、Nari）
// - gamesir_24g         : 盖世小鸡 2.4G 手柄接收器私有报告（Cyclone 2 等 VID 3537）
// - sony_pad            : PlayStation DualSense / DualShock 4（含切换至 DS4 模式的第三方 2.4G 手柄）
// - sony_inzone         : 索尼 INZONE 无线耳机/耳塞（H5 / H9 II / INZONE Buds）
// - mchose_v3           : 迈从 MCHOSE V3 系列无线鼠标（VID 3837, FF01/FF0B, 64B Report ID 0x4D）
// - mchose_legacy       : CompX / 北盈 20B 键盘 0x13 协议（狼蛛 F87/F99 Pro、迈从 G75/K87、VGN、RK 等，带 sum8 校验）
// - bytech_mouse        : BY Tech / 迈从 PixArt 鼠标（41E4:1001 G7 Max / 372E, FF00 Feature 0x03）
// - bytech_8k           : 北盈 8K 键盘接收器（372E:106C AULA HERO 68 / ATK 8K, FF60:0061 20B 0x87）
// - rapoo_24g           : 雷柏 Rapoo 2.4G 鼠键（VT9/VT7/VT3/VT3s Max/VT0/MT760/V700DIY，绝不触碰 Feature 0x2B）
// - flydigi_24g         : 飞智 Flydigi V1 (04B4/04B5 DInput) / V2 (37D7) 手柄（自动区分黑武士 4/八爪鱼 4 等型号）
// - cmedia_headset      : 迈从 S9 Pro/V9 Pro/V9 Turbo/X9、FIFINE HT6 等 C-Media 55 65 无线耳机（兼容 0x00/0x1A 状态码）
// - hecate_headset      : 漫步者 HECATE G5 Max / G3 Max / G2 Max 无线耳机（单次防爆音唤醒 ED 01）
// - leadjoy_zhiwan      : LeadJoy / LiteEMF 天剑 Pro / Xeno Pro（4131:830A, FF80:0001 65B MessagePack）
// - asus_rog            : 华硕 ROG 无线键盘/鼠标（VID 0B05, FF00:0001）
// - steelseries_mouse   : 赛睿无线鼠标（VID 1038, Aerox / Rival / Prime, 0xD2 / 0x92）
// - steelseries_headset : 赛睿无线耳机（VID 1038, Arctis 7/7+/9 / Nova 3P/5/7/Pro Wireless）
// - hyperx_headset      : 极度未知无线耳机（Cloud II Core/III/III S/II/Alpha/Flight/Flight S/Stinger 2）
// - corsair_headset     : 海盗船无线耳机与 Slipstream（VOID/v2 / HS70/HS80 / Virtuoso / K65 PLUS）
// - switch_pro          : Nintendo Switch Pro 及切至 Switch 模式的第三方 2.4G 手柄（057E:2009）
// - betop_24g           : 北通 BETOP 无线手柄 2.4G 协议（VID 20BC）
ProtocolQueryResult query_protocol_rule(const DeviceProtocolRule& rule,
                                        const HidDeviceInfo& info,
                                        bool verbose = false,
                                        bool require_compx_checksum = false);

#ifdef BL_BUILD_SETUP
// 纯只读元数据检查（零写操作）：判断 HID 报告描述符是否声明了标准 HID 电池用量
bool has_standard_hid_battery_cap(const std::wstring& path);

// 纯只读元数据提取（零写操作）：解析该 HID 接口声明的全部 Input/Output/Feature Report ID
HidReportFingerprint inspect_hid_report_fingerprint(const std::wstring& path);

// 纯只读被动监听（零写操作）：短暂等待设备主动推送的一帧 Input 报告样本（最多返回前 16 字节）
std::vector<uint8_t> passive_read_hid_sample(const std::wstring& path, uint32_t timeout_ms = 200);

// 仅供 BatteryLite-Setup 使用的未收录 2.4G HID 安全自动探测：
// - 默认 (deep_probe=false)：仅跑零写入标准 HID 电池 + 强校验白名单（CompX CRC-0x55 / HID++ 2.0 / MCHOSE V3 XOR / Razer 90B CRC）
// - 深度模式 (deep_probe=true)：额外试探弱回显跨 VID 协议族（须配合 --deep-probe 与人工电量核对）
AutoProbeMatch auto_probe_unlisted_hid(const HidDeviceInfo& info,
                                       bool verbose = false,
                                       bool deep_probe = false);
#endif

} // namespace bl
