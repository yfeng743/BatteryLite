#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace bl::providers {

struct BtRfcommDeviceInfo {
    uint64_t bt_addr = 0;            // 48-bit 经典蓝牙 MAC
    std::wstring name;               // 设备展示名
    uint32_t cod = 0;                // Class of Device
    std::vector<std::string> service_uuids; // 大写无大括号 36 字符 UUID（来自 BTHENUM\{uuid}_...）
    bool is_sony_vid = false;
};

struct BtRfcommReading {
    bool ok = false;
    uint8_t percent = 0;             // 主显示电量（多单元时取在用最低电量）
    bool charging = false;
    std::optional<uint8_t> left;
    std::optional<uint8_t> right;
    std::optional<uint8_t> case_pct;
    const char* protocol = nullptr;  // "HeyMelody" / "FreeBuds" / "GalaxyBuds" / "SonyMDR" / "Soundcore" / "NothingEar"
};

// 对已连接的经典蓝牙耳机执行节流（5 分钟缓存）的私有 RFCOMM 电量读取：
// - 动态加载 System32\ws2_32.dll（无静态链接依赖）
// - 严格只向已匹配 UUID / 音频设备的已连接设备建连，并在读完后立即关闭
// - 断连设备调用 bt_rfcomm_prune_disconnected() 清理缓存
BtRfcommReading query_bt_rfcomm_cached(const BtRfcommDeviceInfo& dev, bool force_refresh = false, bool verbose = false);
void bt_rfcomm_prune_disconnected(const std::vector<uint64_t>& connected_addrs);

// 导出纯解析函数供离线单元测试调用
namespace bt_rfcomm_parsers {
BtRfcommReading parse_heymelody(const std::vector<uint8_t>& buf);
BtRfcommReading parse_huawei_freebuds(const std::vector<uint8_t>& buf);
BtRfcommReading parse_galaxy_buds(const std::vector<uint8_t>& buf);
BtRfcommReading parse_sony_mdr_payload(uint8_t cmd, const uint8_t* payload, size_t len);
BtRfcommReading parse_soundcore(const std::vector<uint8_t>& buf);
BtRfcommReading parse_nothing_ear(const std::vector<uint8_t>& buf);
} // namespace bt_rfcomm_parsers

} // namespace bl::providers
