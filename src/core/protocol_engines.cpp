#include "core/protocol_engines.hpp"

#include "core/protocol_engines_ext.hpp"
#include "core/protocol_engines_tier3.hpp"
#include "core/win_sync.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <hidsdi.h>
#include <hidpi.h>

namespace bl {

namespace {

bool usage_cap_matches(const HIDP_VALUE_CAPS& vc, uint16_t usage_page, uint16_t usage) {
    if (vc.UsagePage != usage_page) return false;
    if (vc.IsRange) {
        return usage >= vc.Range.UsageMin && usage <= vc.Range.UsageMax;
    }
    return vc.NotRange.Usage == usage;
}

bool button_cap_matches(const HIDP_BUTTON_CAPS& bc, uint16_t usage_page, uint16_t usage) {
    if (bc.UsagePage != usage_page) return false;
    if (bc.IsRange) {
        return usage >= bc.Range.UsageMin && usage <= bc.Range.UsageMax;
    }
    return bc.NotRange.Usage == usage;
}

struct StdBattCapTarget {
    HIDP_REPORT_TYPE rtype = HidP_Feature;
    uint16_t usage_page = 0;
    uint16_t usage = 0;
    USHORT link_collection = 0;
    uint8_t report_id = 0;
    LONG logical_min = 0;
    LONG logical_max = 100;
    bool has_chg_btn = false;
    uint8_t chg_report_id = 0;
};

bool find_std_batt_target(PHIDP_PREPARSED_DATA preparsed, StdBattCapTarget& out) {
    HIDP_CAPS caps{};
    if (HidP_GetCaps(preparsed, &caps) != HIDP_STATUS_SUCCESS) return false;

    auto scan_type = [&](HIDP_REPORT_TYPE rtype, USHORT count, USHORT btn_count) -> bool {
        if (count == 0) return false;
        std::vector<HIDP_VALUE_CAPS> vcaps(count);
        USHORT n = count;
        if (HidP_GetValueCaps(rtype, vcaps.data(), &n, preparsed) != HIDP_STATUS_SUCCESS) {
            return false;
        }
        for (USHORT i = 0; i < n; ++i) {
            const auto& vc = vcaps[i];
            uint16_t hit_up = 0, hit_u = 0;
            if (usage_cap_matches(vc, 0x0006, 0x0020)) {
                hit_up = 0x0006; hit_u = 0x0020; // Generic Device Controls -> Battery Strength
            } else if (usage_cap_matches(vc, 0x0085, 0x0066)) {
                hit_up = 0x0085; hit_u = 0x0066; // Battery System -> RemainingCapacity
            } else if (usage_cap_matches(vc, 0x0085, 0x0065)) {
                hit_up = 0x0085; hit_u = 0x0065; // Battery System -> AbsoluteStateOfCharge
            }
            if (hit_up != 0) {
                out.rtype = rtype;
                out.usage_page = hit_up;
                out.usage = hit_u;
                out.link_collection = vc.LinkCollection;
                out.report_id = vc.ReportID;
                out.logical_min = vc.LogicalMin;
                out.logical_max = vc.LogicalMax;
                out.has_chg_btn = false;

                if (btn_count > 0) {
                    std::vector<HIDP_BUTTON_CAPS> bcaps(btn_count);
                    USHORT bn = btn_count;
                    if (HidP_GetButtonCaps(rtype, bcaps.data(), &bn, preparsed) == HIDP_STATUS_SUCCESS) {
                        for (USHORT b = 0; b < bn; ++b) {
                            if (button_cap_matches(bcaps[b], 0x0085, 0x0044)) {
                                out.has_chg_btn = true;
                                out.chg_report_id = bcaps[b].ReportID;
                                break;
                            }
                        }
                    }
                }
                return true;
            }
        }
        return false;
    };

    // 优先 Feature Report（随时可按需读取，无需等待按键唤醒），其次 Input Report
    if (scan_type(HidP_Feature, caps.NumberFeatureValueCaps, caps.NumberFeatureButtonCaps)) return true;
    if (scan_type(HidP_Input, caps.NumberInputValueCaps, caps.NumberInputButtonCaps)) return true;
    return false;
}

// 标准 USB-IF HID 电池用量读取引擎（100% 零写入只读协议）
ProtocolQueryResult run_hid_std_batt(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open_features_only(info.path) && !dev.open(info.path, false) && !dev.open(info.path, true)) {
        return res;
    }

    PHIDP_PREPARSED_DATA preparsed = nullptr;
    if (!HidD_GetPreparsedData(dev.native_handle(), &preparsed) || !preparsed) {
        return res;
    }

    StdBattCapTarget target{};
    bool found = find_std_batt_target(preparsed, target);
    if (!found) {
        HidD_FreePreparsedData(preparsed);
        return res;
    }

    auto decode_report = [&](std::vector<uint8_t>& buf) -> bool {
        if (buf.empty()) return false;
        if (target.report_id != 0 && buf[0] != target.report_id) return false;
        ULONG raw = 0;
        NTSTATUS st = HidP_GetUsageValue(
            target.rtype,
            target.usage_page,
            target.link_collection,
            target.usage,
            &raw,
            preparsed,
            reinterpret_cast<PCHAR>(buf.data()),
            static_cast<ULONG>(buf.size()));
        if (st != HIDP_STATUS_SUCCESS && target.link_collection != 0) {
            st = HidP_GetUsageValue(
                target.rtype, target.usage_page, 0, target.usage,
                &raw, preparsed, reinterpret_cast<PCHAR>(buf.data()), static_cast<ULONG>(buf.size()));
        }
        if (st != HIDP_STATUS_SUCCESS) return false;

        int pct = -1;
        if (target.logical_min == 0 && target.logical_max == 0xFF && raw <= 100) {
            // 部分厂商描述符将 0..100% 的 LogicalMax 粗略写为 0xFF，直接按百分比解释
            pct = static_cast<int>(raw);
        } else if (target.logical_max > target.logical_min) {
            LONG span = target.logical_max - target.logical_min;
            LONG val_s = static_cast<LONG>(raw);
            if (val_s < target.logical_min || val_s > target.logical_max) return false;
            pct = static_cast<int>(((val_s - target.logical_min) * 100 + span / 2) / span);
        } else if (raw <= 100) {
            pct = static_cast<int>(raw);
        }
        if (pct < 0 || pct > 100) return false;

        bool chg = false;
        if (target.has_chg_btn && (target.chg_report_id == 0 || buf[0] == target.chg_report_id)) {
            USAGE usages[8]{};
            ULONG ulen = 8;
            if (HidP_GetUsages(target.rtype, 0x0085, target.link_collection, usages, &ulen, preparsed,
                               reinterpret_cast<PCHAR>(buf.data()), static_cast<ULONG>(buf.size())) == HIDP_STATUS_SUCCESS) {
                for (ULONG i = 0; i < ulen; ++i) {
                    if (usages[i] == 0x0044) { chg = true; break; }
                }
            }
        }

        if (pct == 0 && !chg) return false; // 过滤休眠/未连接空值
        res.ok = true;
        res.percent = static_cast<uint8_t>(pct);
        res.charging = chg;
        if (verbose) {
            std::printf("[HID-StdBatt] %04X:%04X (%s UP=%04X U=%04X) -> %u%% chg=%d\n",
                        info.vid, info.pid,
                        target.rtype == HidP_Feature ? "Feature" : "Input",
                        target.usage_page, target.usage, *res.percent, chg ? 1 : 0);
        }
        return true;
    };

    std::vector<uint8_t> buf;
    if (target.rtype == HidP_Feature) {
        if (dev.get_feature(buf, target.report_id)) {
            decode_report(buf);
        }
    } else {
        // 先尝试零阻塞 GetInputReport 快照，再回退到读句柄监听
        if (dev.get_input_report(buf, target.report_id) && decode_report(buf)) {
            HidD_FreePreparsedData(preparsed);
            return res;
        }
        HidDevice rdev;
        if (rdev.open(info.path, false) || rdev.open(info.path, true)) {
            for (int t = 0; t < 4; ++t) {
                if (rdev.read(buf, 110) == 0) break;
                if (decode_report(buf)) break;
            }
        }
    }

    HidD_FreePreparsedData(preparsed);
    return res;
}

ProtocolQueryResult run_hid_query_or_feature(const DeviceProtocolRule& rule,
                                             const HidDeviceInfo& info,
                                             bool verbose,
                                             bool require_compx_checksum) {
    ProtocolQueryResult res;
    // 通配 CompX (vid=0) 强制要求严格 17B 报告长度，杜绝向 20B/64B 设备误写
    if (rule.vid == 0 && rule.checksum == "compx" &&
        (info.input_report_len != 17 || info.output_report_len != 17)) {
        return res;
    }

    HidDevice dev;
    if (rule.engine == "hid_feature") {
        if (!dev.open_features_only(info.path) && !dev.open(info.path, true) && !dev.open(info.path, false)) {
            if (verbose) std::printf("[hid_feature] open failed %04X:%04X (err=%lu)\n", info.vid, info.pid, GetLastError());
            return res;
        }
    } else if (!dev.open(info.path, true)) {
        if (verbose) {
            std::printf("[%s] open failed %04X:%04X (err=%lu)\n",
                        rule.engine.c_str(), info.vid, info.pid, GetLastError());
        }
        return res;
    }

    auto apply_tx_checksum = [&](std::vector<uint8_t>& pkt) {
        if (pkt.empty() || rule.checksum.empty()) return;
        if (rule.checksum == "compx") {
            if (pkt.size() < 17) pkt.resize(17, 0);
            uint32_t s = 0;
            for (size_t i = 0; i < 16; ++i) s += pkt[i];
            pkt[16] = static_cast<uint8_t>((0x55u - (s & 0xFFu)) & 0xFFu);
        } else if (rule.checksum == "xor" && pkt.size() >= 2) {
            uint8_t x = 0;
            for (size_t i = 1; i + 1 < pkt.size(); ++i) x ^= pkt[i];
            pkt.back() = x;
        } else if (rule.checksum == "sum8" && pkt.size() >= 2) {
            uint32_t s = 0;
            for (size_t i = 0; i + 1 < pkt.size(); ++i) s += pkt[i];
            pkt.back() = static_cast<uint8_t>(s & 0xFFu);
        } else if (rule.checksum == "neg_sum8" && pkt.size() >= 2) {
            uint32_t s = 0;
            for (size_t i = 0; i + 1 < pkt.size(); ++i) s += pkt[i];
            pkt.back() = static_cast<uint8_t>((0xFFu - (s & 0xFFu)) & 0xFFu);
        }
    };

    auto match_bytes = [](const std::vector<uint8_t>& buf, int off,
                          const std::vector<int16_t>& pat) -> bool {
        if (pat.empty()) return true;
        size_t base = (off >= 0) ? static_cast<size_t>(off) : 0;
        if (base + pat.size() > buf.size()) return false;
        for (size_t i = 0; i < pat.size(); ++i) {
            if (pat[i] >= 0 && buf[base + i] != static_cast<uint8_t>(pat[i])) return false;
        }
        return true;
    };

    int frame_shift = 0;
    auto frame_matches_step1 = [&](const std::vector<uint8_t>& buf) -> bool {
        frame_shift = 0;
        if (!rule.match_pattern.empty()) {
            if (!match_bytes(buf, rule.match_offset, rule.match_pattern)) {
                // 兼容 Windows ReadFile 在无报告号 HID 通道自动补齐前导 0x00 字节
                if (rule.match_offset <= 0 && !buf.empty() && buf[0] == 0x00 &&
                    rule.match_pattern[0] > 0 && match_bytes(buf, 1, rule.match_pattern)) {
                    frame_shift = 1;
                } else {
                    return false;
                }
            }
        } else if (rule.match_offset >= 0) {
            if (static_cast<size_t>(rule.match_offset) >= buf.size() ||
                buf[static_cast<size_t>(rule.match_offset)] != rule.match_value) {
                return false;
            }
        }
        if (rule.online_offset >= 0) {
            const size_t oo = static_cast<size_t>(rule.online_offset + frame_shift);
            if (oo >= buf.size()) return false;
            uint8_t ov = buf[oo];
            if (rule.online_value < 0) {
                if (ov == 0) return false;
            } else if (ov != static_cast<uint8_t>(rule.online_value)) {
                return false;
            }
        }
        return true;
    };

    auto parse_charging_flag = [&](const std::vector<uint8_t>& buf, int shift) -> bool {
        if (rule.chg_offset < 0) return false;
        const size_t co = static_cast<size_t>(rule.chg_offset + shift);
        if (co >= buf.size()) return false;
        uint8_t cv = static_cast<uint8_t>(buf[co] & rule.chg_mask);
        return (rule.chg_value < 0) ? (cv != 0) : (cv == static_cast<uint8_t>(rule.chg_value));
    };

    std::vector<uint8_t> tx = rule.tx_bytes;
    apply_tx_checksum(tx);
    const bool check_compx = require_compx_checksum || (rule.checksum == "compx");
    const int retries = std::clamp<int>(rule.read_retries, 1, 12);
    const bool two_step_charge = !rule.tx2_bytes.empty() && !rule.match2_pattern.empty();

    std::vector<uint8_t> resp;
    bool got = false;
    auto maybe_invert = [&](std::vector<uint8_t>& buf) {
        if (!rule.bat_invert) return;
        for (uint8_t& b : buf) b = static_cast<uint8_t>(~b);
    };
    if (rule.engine == "hid_feature") {
        if (!tx.empty() && !dev.set_feature(tx)) return res;
        if (!rule.tx2_bytes.empty() && !two_step_charge) {
            if (rule.delay_ms > 0) Sleep(rule.delay_ms);
            std::vector<uint8_t> tx2 = rule.tx2_bytes;
            apply_tx_checksum(tx2);
            if (!dev.set_feature(tx2)) return res;
        }
        for (int t = 0; t < retries; ++t) {
            if (rule.delay_ms > 0) Sleep(rule.delay_ms);
            if (!dev.get_feature(resp, rule.feature_report_id)) break;
            maybe_invert(resp);
            if (frame_matches_step1(resp)) {
                got = true;
                break;
            }
        }
    } else {
        dev.flush_input();
        if (!tx.empty() && !dev.write(tx, 240) && !dev.set_output_report(tx)) return res;
        if (!rule.tx2_bytes.empty() && !two_step_charge) {
            if (rule.delay_ms > 0) Sleep(rule.delay_ms);
            std::vector<uint8_t> tx2 = rule.tx2_bytes;
            apply_tx_checksum(tx2);
            if (!dev.write(tx2, 240) && !dev.set_output_report(tx2)) return res;
        }
        if (rule.delay_ms > 0) Sleep(rule.delay_ms);
        for (int t = 0; t < retries; ++t) {
            if (dev.read(resp, 180) == 0) break;
            maybe_invert(resp);
            if (frame_matches_step1(resp)) {
                got = true;
                break;
            }
        }
    }
    if (!got) return res;

    if (check_compx) {
        if (resp.size() < 17) return res;
        // CompX 回复首字节可为 0x08 或 0x09（部分 8K/分集合固件返回 0x09）
        if (!tx.empty() && resp[0] != tx[0] && !(tx[0] == 0x08 && resp[0] == 0x09)) return res;
        uint32_t sum = 0;
        for (size_t i = 0; i < 17; ++i) sum += resp[i];
        uint8_t s8 = static_cast<uint8_t>(sum & 0xFFu);
        uint32_t sum16 = 0;
        for (size_t i = 0; i < 16; ++i) sum16 += resp[i];
        bool ok_cs = (s8 == 0x55u) ||
                     (!require_compx_checksum && (s8 == 0xFFu || static_cast<uint8_t>((0x55u - (sum16 & 0xFFu)) & 0xFFu) == resp[16]));
        if (!ok_cs) return res;
    }

    const size_t need_bytes = (rule.bat_width >= 2) ? 2u : 1u;
    if (rule.bat_offset < 0 || static_cast<size_t>(rule.bat_offset + frame_shift) + need_bytes > resp.size()) return res;

    int raw_bat = 0;
    const size_t bo = static_cast<size_t>(rule.bat_offset + frame_shift);
    if (rule.bat_width == 2) {
        raw_bat = static_cast<int>(resp[bo]) | (static_cast<int>(resp[bo + 1]) << 8);
    } else if (rule.bat_width == 3) {
        raw_bat = (static_cast<int>(resp[bo]) << 8) | static_cast<int>(resp[bo + 1]);
    } else {
        raw_bat = static_cast<int>((resp[bo] & rule.bat_mask) >> rule.bat_shift);
    }

    int scaled = -1;
    if (raw_bat == 0 && rule.bat_zero_full) {
        scaled = 100;
    } else if (rule.bat_min == 0 && rule.bat_max == 100) {
        if (raw_bat < 0 || raw_bat > 100) return res;
        scaled = raw_bat;
    } else if (rule.bat_min == 1 && rule.bat_max == 100) {
        if (raw_bat < 1 || raw_bat > 100) return res;
        scaled = raw_bat;
    } else if (rule.bat_max > rule.bat_min) {
        if (rule.bat_min >= 500) {
            // 毫伏电压等带下限区间：拒绝明显无效值，再线性映射到 1..100%
            if (raw_bat <= 0 || raw_bat < (rule.bat_min * 80) / 100 || raw_bat > (rule.bat_max * 115) / 100) {
                return res;
            }
            int span = rule.bat_max - rule.bat_min;
            scaled = std::clamp(((raw_bat - rule.bat_min) * 100 + span / 2) / span, 1, 100);
        } else {
            if (raw_bat < rule.bat_min || raw_bat > rule.bat_max) return res;
            if (rule.bat_min == 0) {
                scaled = (raw_bat * 100 + rule.bat_max / 2) / rule.bat_max;
            } else {
                int span = rule.bat_max - rule.bat_min;
                scaled = std::clamp(((raw_bat - rule.bat_min) * 100 + span / 2) / span, 1, 100);
            }
        }
    }
    if (scaled < 0 || scaled > 100) return res;

    bool charging = two_step_charge ? false : parse_charging_flag(resp, frame_shift);
    if (two_step_charge) {
        std::vector<uint8_t> tx2 = rule.tx2_bytes;
        apply_tx_checksum(tx2);
        std::vector<uint8_t> r2;
        if (rule.engine == "hid_feature") {
            if (dev.set_feature(tx2)) {
                if (rule.delay_ms > 0) Sleep(rule.delay_ms);
                if (dev.get_feature(r2, rule.feature_report_id)) {
                    if (match_bytes(r2, rule.match2_offset, rule.match2_pattern)) {
                        charging = parse_charging_flag(r2, 0);
                    } else if (rule.match2_offset == 0 && !r2.empty() && r2[0] == 0x00 &&
                               rule.match2_pattern[0] > 0 && match_bytes(r2, 1, rule.match2_pattern)) {
                        charging = parse_charging_flag(r2, 1);
                    }
                }
            }
        } else if (dev.write(tx2, 180)) {
            for (int k = 0; k < 3; ++k) {
                if (dev.read(r2, 140) == 0) break;
                if (match_bytes(r2, rule.match2_offset, rule.match2_pattern)) {
                    charging = parse_charging_flag(r2, 0);
                    break;
                }
                if (rule.match2_offset == 0 && !r2.empty() && r2[0] == 0x00 &&
                    rule.match2_pattern[0] > 0 && match_bytes(r2, 1, rule.match2_pattern)) {
                    charging = parse_charging_flag(r2, 1);
                    break;
                }
            }
        }
    }

    // 多数 2.4G 接收器（如 CompX 1K/8K）在鼠标关机/深睡时仍会回包合法帧头但 bat=0；
    // 非充电状态下 0% 视为设备离线/休眠，避免误显示在线 0%
    if (scaled == 0 && !charging) return res;

    res.ok = true;
    res.percent = static_cast<uint8_t>(scaled);
    res.charging = charging;

    if (verbose) {
        std::printf("[%s] %s (%04X:%04X) -> %u%% chg=%d\n",
                    rule.engine.c_str(), rule.name.c_str(), info.vid, info.pid,
                    *res.percent, res.charging ? 1 : 0);
    }
    return res;
}

// 通用锂电池毫伏电压分段线性插值（降序 {mV, %} 表）
uint8_t mv_curve_to_percent(int mv, const std::pair<int, int>* pts, size_t n) {
    if (n == 0) return 0;
    if (mv >= pts[0].first) return static_cast<uint8_t>(std::clamp(pts[0].second, 0, 100));
    if (mv <= pts[n - 1].first) return static_cast<uint8_t>(std::clamp(pts[n - 1].second, 0, 100));
    for (size_t i = 0; i + 1 < n; ++i) {
        int v_hi = pts[i].first, p_hi = pts[i].second;
        int v_lo = pts[i + 1].first, p_lo = pts[i + 1].second;
        if (mv <= v_hi && mv >= v_lo && v_hi > v_lo) {
            int p = p_lo + ((mv - v_lo) * (p_hi - p_lo) + (v_hi - v_lo) / 2) / (v_hi - v_lo);
            return static_cast<uint8_t>(std::clamp(p, 1, 100));
        }
    }
    return 1;
}

// 罗技 HID++ 2.0 / 1.0 通用协议（Lightspeed / Bolt / Unifying 鼠键 + G 系列无线耳机）
ProtocolQueryResult run_hidpp20(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    // 安全红线：严禁打开罗技 USB 摄像头（046D:0800..09FF），防止摄像头死锁
    if (info.vid == 0x046D && info.pid >= 0x0800 && info.pid <= 0x09FF) return res;

    // 配对同物理接收器下拆分出的短报告(7B 0x10)与长报告(20B 0x11)集合
    HidDevice dev_short, dev_long;
    auto try_assign = [&](const HidDeviceInfo& cand) {
        if (cand.output_report_len == 7 && !dev_short.is_open()) {
            dev_short.open(cand.path, true);
        } else if (cand.output_report_len >= 20 && !dev_long.is_open()) {
            dev_long.open(cand.path, true);
        }
    };
    try_assign(info);
    auto siblings = HidDevice::enumerate(info.vid, info.pid);
    for (const auto& s : siblings) {
        if (!info.container_id.empty() && !s.container_id.empty() && s.container_id != info.container_id) continue;
        const bool is_hidpp_coll =
            (s.usage_page == 0xFF00 && (s.usage == 0x0001 || s.usage == 0x0002)) ||
            (s.usage_page == 0xFF43 && (s.usage == 0x0202 || s.usage == 0x0301 || s.usage == 0x0302)) ||
            (s.usage_page == 0x000C && s.usage == 0x0001 && s.pid == 0x0AC4);
        if (is_hidpp_coll) try_assign(s);
        if (dev_short.is_open() && dev_long.is_open()) break;
    }
    if (!dev_long.is_open() && !dev_short.is_open()) {
        if (!dev_long.open(info.path, true)) return res;
    }

    static std::atomic<uint8_t> sw_turn{0};
    auto next_sw = []() -> uint8_t {
        static constexpr uint8_t kSwIds[4] = {0x0B, 0x0D, 0x0E, 0x0F};
        return kSwIds[sw_turn.fetch_add(1, std::memory_order_relaxed) & 3u];
    };

    auto xfer_raw = [&](bool want_short, uint8_t dev_idx, uint8_t feat_idx, uint8_t func_sw,
                        uint8_t p0, uint8_t p1, uint8_t p2, std::vector<uint8_t>& resp,
                        bool hidpp10 = false) -> bool {
        HidDevice* d = nullptr;
        bool use_short = false;
        if (want_short && dev_short.is_open()) {
            d = &dev_short;
            use_short = true;
        } else if (dev_long.is_open()) {
            d = &dev_long;
            use_short = false;
        } else if (dev_short.is_open()) {
            d = &dev_short;
            use_short = true;
        }
        if (!d) return false;

        const uint8_t rep_id = use_short ? 0x10u : 0x11u;
        const size_t pkt_len = use_short ? 7u : 20u;
        std::vector<uint8_t> pkt(pkt_len, 0);
        pkt[0] = rep_id;
        pkt[1] = dev_idx;
        pkt[2] = feat_idx;
        pkt[3] = func_sw;
        pkt[4] = p0;
        pkt[5] = p1;
        pkt[6] = p2;
        d->flush_input(4);
        if (!d->write(pkt, 180)) return false;

        for (int tries = 0; tries < 6; ++tries) {
            if (d->read(resp, 120) < 7) break;
            if ((resp[0] == 0x10 || resp[0] == 0x11) && resp[1] == dev_idx) {
                if (resp[2] == 0x8F || resp[2] == 0xFF) return false;
                if (hidpp10) {
                    if (resp[2] == feat_idx && resp[3] == func_sw) return true;
                } else {
                    if (resp[2] == feat_idx && resp[3] == func_sw) return true;
                }
            }
        }
        return false;
    };

    auto xfer20 = [&](uint8_t dev_idx, uint8_t feat_idx, uint8_t fn_hi,
                      uint8_t p0, uint8_t p1, uint8_t p2, std::vector<uint8_t>& resp) -> bool {
        uint8_t sw = next_sw();
        return xfer_raw(false, dev_idx, feat_idx, static_cast<uint8_t>((fn_hi & 0xF0u) | sw), p0, p1, p2, resp, false);
    };

    // 0. 罗技 G 系列无线耳机固定 HID++ 电压查询（含 G535 0AC4 on 000C:0001）
    if (info.vid == 0x046D && dev_long.is_open()) {
        uint8_t hc0 = 0, hc1 = 0;
        if (info.pid == 0x0AA7 || info.pid == 0x0AAA || info.pid == 0x0ABA ||
            info.pid == 0x0AFB || info.pid == 0x0AFC) {
            hc0 = 0x06; hc1 = 0x0D; // G PRO / PRO X
        } else if (info.pid == 0x0AB5 || info.pid == 0x0AFE || info.pid == 0x0B1F ||
                   info.pid == 0x0A5B || info.pid == 0x0A5C || info.pid == 0x0A87 || info.pid == 0x0A89) {
            hc0 = 0x08; hc1 = 0x0A; // G733 / G633 / G933 / G935
        } else if (info.pid == 0x0AC4) {
            hc0 = 0x05; hc1 = 0x0D; // G535
        } else if (info.pid == 0x0A66) {
            hc0 = 0x07; hc1 = 0x01; // G533
        }
        if (hc0 != 0) {
            std::vector<uint8_t> r;
            if (xfer_raw(false, 0xFF, hc0, hc1, 0x00, 0x00, 0x00, r, true) && r.size() >= 7) {
                int mv = (static_cast<int>(r[4]) << 8) | static_cast<int>(r[5]);
                if (mv >= 3250 && mv <= 4500) {
                    static constexpr std::pair<int, int> kGProXCurve[] = {
                        {4102, 100}, {3993, 90}, {3916, 80}, {3838, 70}, {3789, 60},
                        {3759, 50}, {3736, 40}, {3707, 30}, {3661, 20}, {3549, 10}, {3293, 0}
                    };
                    static constexpr std::pair<int, int> kLogiStdCurve[] = {
                        {4175, 100}, {4060, 85}, {3930, 70}, {3830, 50},
                        {3770, 30}, {3730, 20}, {3664, 5}, {3310, 0}
                    };
                    static constexpr std::pair<int, int> kG733AfeCurve[] = {
                        {4100, 100}, {3950, 97}, {3870, 93}, {3840, 89}, {3820, 83},
                        {3790, 66}, {3760, 48}, {3730, 30}, {3700, 14}, {3670, 5}, {3600, 0}
                    };
                    uint8_t pct = (info.pid == 0x0AFE)
                        ? mv_curve_to_percent(mv, kG733AfeCurve, std::size(kG733AfeCurve))
                        : ((info.pid == 0x0ABA || info.pid == 0x0AAA)
                            ? mv_curve_to_percent(mv, kGProXCurve, std::size(kGProXCurve))
                            : mv_curve_to_percent(mv, kLogiStdCurve, std::size(kLogiStdCurve)));
                    res.ok = true;
                    res.percent = pct;
                    res.charging = (r[6] == 0x03);
                    if (verbose) std::printf("[HID++Headset] %04X:%04X %dmV -> %u%% chg=%d\n", info.vid, info.pid, mv, pct, res.charging ? 1 : 0);
                    return res;
                }
            }
            return res;
        }
    }

    auto read_hidpp_name = [&](uint8_t slot) {
        std::vector<uint8_t> r;
        if (!xfer20(slot, 0x00, 0x00, 0x00, 0x05, 0x00, r) || r.size() < 5 || r[4] == 0) return;
        uint8_t fidx = r[4];
        if (!xfer20(slot, fidx, 0x00, 0x00, 0x00, 0x00, r) || r.size() < 5 || r[4] == 0) return;
        size_t want_len = std::min<size_t>(r[4], 48);
        std::string nm;
        while (nm.size() < want_len) {
            if (!xfer20(slot, fidx, 0x10, static_cast<uint8_t>(nm.size()), 0x00, 0x00, r) || r.size() <= 4) break;
            bool ended = false;
            for (size_t i = 4; i < r.size() && nm.size() < want_len; ++i) {
                if (r[i] == 0) { ended = true; break; }
                if (r[i] >= 0x20 && r[i] < 0x7F) nm.push_back(static_cast<char>(r[i]));
            }
            if (ended) break;
        }
        if (!nm.empty()) res.device_name = nm;
    };

    static constexpr std::pair<int, int> kLiIon13[] = {
        {4186, 100}, {4067, 90}, {3989, 80}, {3922, 70}, {3859, 60}, {3811, 50},
        {3778, 40}, {3751, 30}, {3717, 20}, {3671, 10}, {3646, 5}, {3579, 2}, {3500, 0}
    };

    // 扫描直连/Lightspeed(0xFF)、Unifying/Bolt 全部 6 槽位(1..6) 及蓝牙槽位(0x00)
    const uint8_t slots[] = {0xFF, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x00};
    for (uint8_t slot : slots) {
        std::vector<uint8_t> r;
        // 1. Unified Battery (0x1004)
        if (xfer20(slot, 0x00, 0x00, 0x10, 0x04, 0x00, r) && r.size() >= 5 && r[4] != 0) {
            uint8_t fidx = r[4];
            if (xfer20(slot, fidx, 0x10, 0x00, 0x00, 0x00, r) && r.size() >= 7) {
                int pct = -1;
                if (r[4] > 0 && r[4] <= 100) {
                    pct = r[4];
                } else if (r[4] == 0 && r[5] != 0) {
                    if (r[5] & 8) pct = 90;
                    else if (r[5] & 4) pct = 50;
                    else if (r[5] & 2) pct = 20;
                    else if (r[5] & 1) pct = 5;
                }
                if (pct >= 0) {
                    res.ok = true;
                    res.percent = static_cast<uint8_t>(pct);
                    res.charging = (r[6] == 1 || r[6] == 2 || r[6] == 4);
                    read_hidpp_name(slot);
                    if (verbose) std::printf("[HID++2.0] UnifiedBattery slot=0x%02X -> %u%% chg=%d\n", slot, *res.percent, res.charging ? 1 : 0);
                    return res;
                }
            }
        }
        // 2. Battery Status (0x1000)
        if (xfer20(slot, 0x00, 0x00, 0x10, 0x00, 0x00, r) && r.size() >= 5 && r[4] != 0) {
            uint8_t fidx = r[4];
            if (xfer20(slot, fidx, 0x00, 0x00, 0x00, 0x00, r) && r.size() >= 7 && r[4] <= 100) {
                uint8_t pct = (r[4] == 0 && r[6] == 3) ? 100u : r[4];
                if (pct > 0 || (r[6] >= 1 && r[6] <= 4)) {
                    res.ok = true;
                    res.percent = pct;
                    res.charging = (r[6] == 1 || r[6] == 2 || r[6] == 4);
                    read_hidpp_name(slot);
                    if (verbose) std::printf("[HID++2.0] BatteryStatus slot=0x%02X -> %u%% chg=%d\n", slot, *res.percent, res.charging ? 1 : 0);
                    return res;
                }
            }
        }
        // 3. Battery Voltage (0x1001: GPW / G305 / G502 / G703 等)
        if (xfer20(slot, 0x00, 0x00, 0x10, 0x01, 0x00, r) && r.size() >= 5 && r[4] != 0) {
            uint8_t fidx = r[4];
            if (xfer20(slot, fidx, 0x00, 0x00, 0x00, 0x00, r) && r.size() >= 7) {
                int mv = (static_cast<int>(r[4]) << 8) | static_cast<int>(r[5]);
                uint8_t flags = r[6];
                if (flags != 0x83 && mv >= 3000 && mv <= 4500) {
                    res.ok = true;
                    res.percent = mv_curve_to_percent(mv, kLiIon13, std::size(kLiIon13));
                    res.charging = (flags & 0x80u) != 0;
                    read_hidpp_name(slot);
                    if (verbose) std::printf("[HID++2.0] BatteryVoltage slot=0x%02X %dmV -> %u%% chg=%d\n", slot, mv, *res.percent, res.charging ? 1 : 0);
                    return res;
                }
            }
        }
        // 4. ADC Measurement (0x1F20: 耳机)
        if (xfer20(slot, 0x00, 0x00, 0x1F, 0x20, 0x00, r) && r.size() >= 5 && r[4] != 0) {
            uint8_t fidx = r[4];
            if (xfer20(slot, fidx, 0x00, 0x00, 0x00, 0x00, r) && r.size() >= 7) {
                int mv = (static_cast<int>(r[4]) << 8) | static_cast<int>(r[5]);
                if ((r[6] & 0x01u) != 0 && mv >= 3000 && mv <= 4500) {
                    res.ok = true;
                    res.percent = mv_curve_to_percent(mv, kLiIon13, std::size(kLiIon13));
                    res.charging = (r[6] == 0x03);
                    if (verbose) std::printf("[HID++2.0] ADC slot=0x%02X %dmV -> %u%% chg=%d\n", slot, mv, *res.percent, res.charging ? 1 : 0);
                    return res;
                }
            }
        }
        // 5. HID++ 1.0 寄存器 0x0D (百分比) / 0x07 (1..7 档)
        if (xfer_raw(true, slot, 0x81, 0x0D, 0, 0, 0, r, true) && r.size() >= 7 && r[4] >= 1 && r[4] <= 100) {
            res.ok = true;
            res.percent = r[4];
            res.charging = (r[6] >= 0x21 && r[6] <= 0x26);
            if (verbose) std::printf("[HID++1.0] Reg0D slot=0x%02X -> %u%% chg=%d\n", slot, *res.percent, res.charging ? 1 : 0);
            return res;
        }
        if (xfer_raw(true, slot, 0x81, 0x07, 0, 0, 0, r, true) && r.size() >= 6 && r[4] >= 1 && r[4] <= 7) {
            static constexpr uint8_t kLvl[8] = {0, 5, 10, 20, 35, 50, 75, 100};
            res.ok = true;
            res.percent = kLvl[r[4]];
            res.charging = (r[5] >= 0x21 && r[5] <= 0x26);
            if (verbose) std::printf("[HID++1.0] Reg07 slot=0x%02X -> %u%% chg=%d\n", slot, *res.percent, res.charging ? 1 : 0);
            return res;
        }
    }
    return res;
}

// 雷蛇 90 字节无线协议（OpenRazer 规范：Feature Report 0x00, Class 0x07, Cmd 0x80/0x84）
ProtocolQueryResult run_razer_90(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    // 排除 Wolverine V3 Pro (0A4C / 0A59) 避免误写手柄
    if (info.vid == 0x1532 && (info.pid == 0x0A4C || info.pid == 0x0A59)) return res;

    if (info.vid == 0x1532 && (info.pid == 0x0A4C || info.pid == 0x0A59)) return res; // Wolverine V3 Pro 排除误写
    HidDevice dev;
    // 优先使用 dwDesiredAccess = 0 打开 Feature 通道，绕过 Windows 对标准鼠键集合的独占拒绝
    if (!dev.open_features_only(info.path) && !dev.open(info.path, true)) return res;

    auto razer_cmd = [&](uint8_t tx_id, uint8_t cmd_id, uint8_t& out_val, bool& offline_err) -> bool {
        offline_err = false;
        std::array<uint8_t, 91> pkt{};
        pkt[0] = 0x00; // Report ID
        pkt[1] = 0x00; // Status = new command
        pkt[2] = tx_id;
        pkt[6] = 0x02; // data size
        pkt[7] = 0x07; // command class = power
        pkt[8] = cmd_id;

        uint8_t crc = 0;
        for (size_t i = 3; i <= 88; ++i) crc ^= pkt[i];
        pkt[89] = crc;

        if (!dev.set_feature_len(pkt, 91)) return false;
        std::vector<uint8_t> resp;
        for (int tries = 0; tries < 4; ++tries) {
            Sleep(tries == 0 ? 35 : 40);
            if (!dev.get_feature_len(resp, 0x00, 91) || resp.size() < 91) return false;
            if (resp[1] == 0x01) continue; // busy: 仅重读，不重发
            if (resp[1] == 0x04) { offline_err = true; return false; } // not supported / offline
            if (resp[1] != 0x02 || resp[7] != 0x07 || resp[8] != cmd_id) return false;
            uint8_t rx_crc = 0;
            for (size_t i = 3; i <= 88; ++i) rx_crc ^= resp[i];
            if (rx_crc != resp[89]) return false;
            out_val = resp[10];
            return true;
        }
        return false;
    };

    const uint8_t tx_ids[] = {0x1F, 0x3F, 0x9F, 0xFF, 0x08};
    for (uint8_t tx : tx_ids) {
        uint8_t raw_bat = 0;
        bool offline_err = false;
        if (razer_cmd(tx, 0x80, raw_bat, offline_err)) {
            int pct = static_cast<int>((static_cast<int>(raw_bat) * 100 + 127) / 255);
            pct = std::clamp(pct, 0, 100);
            uint8_t raw_chg = 0;
            bool chg_off = false;
            bool chg = razer_cmd(tx, 0x84, raw_chg, chg_off) && (raw_chg != 0);
            if (pct == 0 && !chg) continue;

            res.ok = true;
            res.percent = static_cast<uint8_t>(pct);
            res.charging = chg;
            if (verbose) std::printf("[Razer] %04X:%04X tx=0x%02X -> %u%% chg=%d\n", info.vid, info.pid, tx, *res.percent, chg ? 1 : 0);
            return res;
        }
    }
    return res;
}

// 盖世小鸡 2.4G 复合接收器（Cyclone 2 / G7 Pro / Nova 2 / Nova 2 Lite / Super Nova / Tarantula Pro）
ProtocolQueryResult run_gamesir_24g(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    // 1. FF7A:0001 家族（Nova 2 / Nova 2 Lite / Cyclone 3）
    if (info.usage_page == 0xFF7A) {
        std::array<uint8_t, 65> req{};
        req[0] = 0x00; req[1] = 0x01; req[2] = 0x01;
        dev.flush_input(8);
        if (dev.write(req, 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 8; ++t) {
                size_t n = dev.read(r, 120);
                if (n < 20) continue;
                size_t off = (r[0] == 0x00 && r[1] == 0x01) ? 0u : static_cast<size_t>(-1);
                if (off == static_cast<size_t>(-1)) continue;
                if (r[19] == 0xFF) {
                    res.ok = true;
                    res.percent = std::nullopt;
                    res.charging = true;
                    return res;
                }
                if (r[19] <= 100 && r[19] > 0) {
                    res.ok = true;
                    res.percent = r[19];
                    if (verbose) std::printf("[GameSir-FF7A] %04X:%04X -> %u%%\n", info.vid, info.pid, r[19]);
                    return res;
                }
            }
        }
        // Cyclone 3: 00 20 00 04 24 -> [21]/[22]
        std::array<uint8_t, 65> c3{};
        c3[0] = 0x00; c3[1] = 0x20; c3[2] = 0x00; c3[3] = 0x04; c3[4] = 0x24;
        if (dev.write(c3, 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 6; ++t) {
                size_t n = dev.read(r, 120);
                if (n >= 23 && r[1] == 0x20 && r[21] <= 100 && (r[21] > 0 || r[22] != 0)) {
                    res.ok = true;
                    res.percent = r[21];
                    res.charging = (r[22] != 0);
                    return res;
                }
            }
        }
        return res;
    }

    // 2. Super Nova / Tarantula Pro (3537:103E / 100E / 1050): 32B [07 03 0A 01] -> [06 len 0A 01 .. [13]]
    if (info.pid == 0x103E || info.pid == 0x100E || info.pid == 0x1050) {
        std::array<uint8_t, 32> sn{};
        sn[0] = 0x07; sn[1] = 0x03; sn[2] = 0x0A; sn[3] = 0x01;
        dev.flush_input(8);
        if (dev.write(sn, 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 8; ++t) {
                size_t n = dev.read(r, 120);
                if (n < 14) continue;
                size_t off = (r[0] == 0x06 && r[2] == 0x0A && r[3] == 0x01) ? 0u
                           : ((n >= 15 && r[1] == 0x06 && r[3] == 0x0A && r[4] == 0x01) ? 1u : static_cast<size_t>(-1));
                if (off == static_cast<size_t>(-1)) continue;
                uint8_t raw = r[off + 13];
                if (raw == 0xFF) {
                    res.ok = true;
                    res.percent = std::nullopt;
                    res.charging = true;
                    return res;
                }
                if (raw <= 100 && (raw > 0 || r[off + 4] != 0)) {
                    res.ok = true;
                    res.percent = raw;
                    if (verbose) std::printf("[GameSir-SN] %04X:%04X -> %u%%\n", info.vid, info.pid, raw);
                    return res;
                }
            }
        }
    }

    // 3. FFF0:0040 / FF00 / FF01: Cyclone 2 / G7 Pro (10C8/6701) Report 0x12
    dev.flush_input();
    const uint8_t sub_cmds[3] = {
        (info.pid == 0x6701) ? static_cast<uint8_t>(0x0B)
                             : ((info.pid == 0x100B) ? static_cast<uint8_t>(0x03) : static_cast<uint8_t>(0xF2)),
        0xF2,
        0x03,
    };
    const bool g7_rx = (info.vid == 0x3537 && (info.pid == 0x10C8 || info.pid == 0x6701));

    for (uint8_t sc : sub_cmds) {
        std::array<uint8_t, 65> ka{};
        ka[0] = 0x00; ka[1] = 0x0F; ka[2] = sc;
        dev.write(ka, 160);
        std::array<uint8_t, 64> ka2{};
        ka2[0] = 0x0F; ka2[1] = sc;
        dev.write(ka2, 160);

        std::vector<uint8_t> resp;
        for (int i = 0; i < 10; ++i) {
            size_t n = dev.read(resp, 90);
            if (n < 38) continue;
            size_t off = (resp[0] == 0x12) ? 0u : ((n >= 39 && resp[1] == 0x12) ? 1u : static_cast<size_t>(-1));
            if (off == static_cast<size_t>(-1)) continue;
            if ((resp[off + 1] | resp[off + 2] | resp[off + 3] | resp[off + 4]) == 0) continue;

            uint8_t chg_byte = resp[off + 35];
            uint8_t bat_byte = resp[off + 36];
            if (g7_rx && bat_byte > 100) continue;

            bool is_charging = g7_rx ? (chg_byte == 0x01) : (chg_byte != 0x00 && chg_byte != 0x02);
            res.ok = true;
            res.charging = is_charging;
            if (bat_byte <= 100) {
                res.percent = bat_byte;
            } else if (chg_byte == 0x02) {
                res.percent = 100;
                res.charging = false;
            } else if (bat_byte == 0xFF && is_charging) {
                res.percent = std::nullopt;
            }
            if (verbose) std::printf("[GameSir24G] %04X:%04X -> chg=0x%02X bat=%u\n", info.vid, info.pid, chg_byte, bat_byte);
            return res;
        }
    }
    return res;
}

// Sony DualShock 4 / DualSense（含 DS4 无线适配器 054C:0BA0 与切换为 DS4 模式的第三方 2.4G 手柄）
ProtocolQueryResult run_sony_pad(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, false)) {
        if (!dev.open(info.path, true)) return res;
    }

    std::vector<uint8_t> resp;
    for (int tries = 0; tries < 6; ++tries) {
        size_t n = dev.read(resp, 120);
        if (n < 32) continue;

        bool is_ds5 = (info.pid == 0x0CE6 || info.pid == 0x0DF2);
        if (is_ds5) {
            size_t idx = (resp[0] == 0x01 && n > 53) ? 53u : ((resp[0] == 0x31 && n > 54) ? 54u : 0u);
            if (idx > 0) {
                uint8_t b = resp[idx];
                uint8_t level = b & 0x0Fu;
                uint8_t state = (b >> 4) & 0x0Fu;
                if (state > 2 || level > 10) continue; // 拒绝错误/非法状态字节
                res.ok = true;
                res.charging = (state == 1);
                res.percent = static_cast<uint8_t>(std::min(100, static_cast<int>(level) * 10 + 5));
                if (state == 2) { res.percent = 100; res.charging = false; }
                if (verbose) std::printf("[DualSense] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
                return res;
            }
        } else {
            // DS4 无线适配器 054C:0BA0: byte 31 bit 2 置位表示手柄已断开
            if (info.pid == 0x0BA0 && resp[0] == 0x01 && n > 31 && (resp[31] & 0x04u) != 0) {
                return res;
            }
            size_t idx = (resp[0] == 0x01 && n > 30) ? 30u : ((resp[0] == 0x11 && n > 32) ? 32u : 0u);
            if (idx > 0) {
                uint8_t b = resp[idx];
                bool cable = (b & 0x10u) != 0;
                uint8_t level = b & 0x0Fu;
                if (level > 11) continue;
                int pct = cable ? std::min(100, static_cast<int>(level) * 10)
                                : std::min(100, static_cast<int>(level) * 10 + 5);
                res.ok = true;
                res.charging = cable && (level < 11);
                res.percent = static_cast<uint8_t>(pct);
                if (verbose) std::printf("[DS4] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
                return res;
            }
        }
    }
    return res;
}

// 迈从 MCHOSE V3 (0x4D 0x0900 / 0x0904) + V2 反码 Feature (0x11/0x12) + GLW 键盘 (0x55 0x04/0x05)
ProtocolQueryResult run_mchose_v3(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    if (info.vid == 0x3837 && info.pid == 0x6008) return res; // 跳过 V9 充电底座

    HidDevice dev;
    if (!dev.open(info.path, true) && !dev.open_features_only(info.path)) {
        if (verbose) std::printf("[MCHOSE-V3] open failed %04X:%04X (err=%lu)\n", info.vid, info.pid, GetLastError());
        return res;
    }

    // 1. MCHOSE GLW 键盘（如 K99 V3 / G87 V2 8K / G75 V2 8K / K87S: 3837:3033, FF00 65B）
    if (info.vid == 0x3837 && info.usage_page == 0xFF00 && dev.output_report_len() >= 64) {
        const bool pad0 = (dev.output_report_len() == 65);
        auto make_glw = [&](uint8_t cmd, uint16_t offset, uint8_t count) {
            std::vector<uint8_t> f(pad0 ? 65u : 64u, 0);
            size_t o = pad0 ? 1u : 0u;
            f[o + 0] = 0x55;
            f[o + 1] = cmd;
            f[o + 2] = 0x00;
            f[o + 3] = static_cast<uint8_t>((count + (offset & 0xFFu) + ((offset >> 8) & 0xFFu)) & 0xFFu);
            f[o + 4] = count;
            f[o + 5] = static_cast<uint8_t>(offset & 0xFFu);
            f[o + 6] = static_cast<uint8_t>((offset >> 8) & 0xFFu);
            return f;
        };
        uint8_t slot = 0;
        dev.flush_input(4);
        if (dev.write(make_glw(0x04, 0x0038, 0x38), 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 4; ++t) {
                size_t n = dev.read(r, 150);
                if (n < 14) break;
                size_t o = (r[0] == 0x00 && n >= 15 && r[1] == 0xAA) ? 1u : 0u;
                if (o + 14 <= n && r[o] == 0xAA && r[o + 1] == 0x04 && r[o + 4] >= 6 && o + 8 + r[o + 4] <= n) {
                    uint8_t s = 0;
                    for (size_t i = 4; i < static_cast<size_t>(8 + r[o + 4]); ++i) s = static_cast<uint8_t>(s + r[o + i]);
                    if (s == r[o + 3] && r[o + 8] <= 3) {
                        slot = r[o + 8];
                        bool perm = true;
                        bool seen[4] = {};
                        for (int k = 0; k < 4; ++k) {
                            uint8_t v = r[o + 10 + k];
                            if (v > 3 || seen[v]) { perm = false; break; }
                            seen[v] = true;
                        }
                        if (perm) slot = r[o + 10 + slot];
                        break;
                    }
                }
            }
        }
        uint16_t off_slot = static_cast<uint16_t>(slot * 64u);
        dev.flush_input(4);
        if (dev.write(make_glw(0x05, off_slot, 0x38), 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 5; ++t) {
                size_t n = dev.read(r, 160);
                if (n < 4) break;
                size_t o = (r[0] == 0x00 && n >= 5 && (r[1] == 0xAA || r[1] == 0xFA)) ? 1u : 0u;
                if (o + 4 <= n && r[o] == 0xFA && r[o + 1] == 0xFB && r[o + 2] == 0x07 && r[o + 3] >= 1 && r[o + 3] <= 100) {
                    res.ok = true; res.percent = r[o + 3]; return res;
                }
                if (o + 41 <= n && r[o] == 0xAA && r[o + 1] == 0x05) {
                    uint8_t sz = r[o + 4];
                    uint16_t roff = static_cast<uint16_t>(r[o + 5] | (static_cast<uint16_t>(r[o + 6]) << 8));
                    if (sz >= 33 && roff == off_slot && o + 8 + sz <= n) {
                        uint8_t s = 0;
                        for (size_t i = 4; i < static_cast<size_t>(8 + sz); ++i) s = static_cast<uint8_t>(s + r[o + i]);
                        if (s == r[o + 3]) {
                            uint8_t raw = r[o + 40];
                            uint8_t pct = raw & 0x7Fu;
                            if (pct >= 1 && pct <= 100) {
                                res.ok = true;
                                res.percent = pct;
                                res.charging = (raw & 0x80u) != 0 && pct < 100;
                                if (verbose) std::printf("[MCHOSE-GLW] %04X:%04X slot=%u -> %u%% chg=%d\n", info.vid, info.pid, slot, pct, res.charging ? 1 : 0);
                                return res;
                            }
                        }
                    }
                }
            }
        }
        return res;
    }

    // 2. MCHOSE V3 Report 0x4D（主查询 0x0900 + QHW 键盘 0x0904 + 旧版 0x0600 兜底）
    auto make_v3_pkt = [](uint16_t cmd_le, uint8_t flags) {
        std::array<uint8_t, 64> pkt{};
        pkt[0] = 0x4D;
        pkt[1] = 0x01;
        pkt[2] = flags;
        pkt[3] = 0x00;
        pkt[4] = static_cast<uint8_t>(cmd_le & 0xFF);
        pkt[5] = static_cast<uint8_t>((cmd_le >> 8) & 0xFF);
        pkt[6] = 0x00;
        pkt[7] = 0x00;
        uint8_t x = 0;
        for (size_t i = 2; i <= 7; ++i) x ^= pkt[i];
        pkt[8] = x;
        return pkt;
    };

    bool saw_asleep = false;
    auto parse_v3_resp = [&](const std::vector<uint8_t>& resp, uint16_t expected_cmd) -> bool {
        if (resp.size() < 11) return false;
        size_t o = (resp[0] == 0x4D) ? 1u : 0u;
        size_t n = resp.size() - o;
        if (n < 10) return false;
        const uint8_t* p = resp.data() + o;
        if (p[0] != 0x01 || (p[1] != 0x01 && p[1] != 0x03 && p[1] != 0x00)) return false;
        uint8_t dlen = p[2];
        if (dlen == 0 || static_cast<size_t>(dlen) + 8u > n) return false;
        uint16_t cmd = static_cast<uint16_t>(p[3] | (static_cast<uint16_t>(p[4]) << 8));
        if (cmd != expected_cmd || p[5] != 0x00) return false;
        if (p[1] == 0x01 || p[1] == 0x03) {
            uint8_t x = 0;
            for (size_t i = 1; i < static_cast<size_t>(7 + dlen); ++i) x ^= p[i];
            if (x != p[7 + dlen]) return false;
        }
        if (cmd == 0x0900) {
            if (dlen < 13) return false;
            uint8_t conn = p[17]; // 0=offline/asleep, 1=wired, 2=wireless
            uint8_t chg  = p[18];
            uint8_t lvl  = p[19];
            if (conn == 0) { saw_asleep = true; return false; }
            if (chg > 2 || lvl == 0 || lvl > 100) return false;
            res.ok = true;
            res.percent = lvl;
            res.charging = (chg == 1);
            if (verbose) std::printf("[MCHOSE-V3/0900] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, lvl, res.charging ? 1 : 0);
            return true;
        }
        if (cmd == 0x0904) {
            if (dlen < 2) return false;
            uint8_t chg = p[7];
            uint8_t lvl = p[8];
            if (chg > 2 || lvl == 0 || lvl > 100) return false;
            res.ok = true;
            res.percent = lvl;
            res.charging = (chg == 1);
            if (verbose) std::printf("[MCHOSE-V3/0904] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, lvl, res.charging ? 1 : 0);
            return true;
        }
        if (cmd == 0x0600 && dlen >= 5 && p[10] <= 2 && p[11] >= 1 && p[11] <= 100) {
            res.ok = true;
            res.percent = p[11];
            res.charging = (p[10] == 1);
            return true;
        }
        return false;
    };

    if (dev.input_report_len() == 64 || dev.output_report_len() == 64) {
        const std::pair<uint16_t, uint8_t> tries[] = {
            {0x0900, 0x01}, {0x0904, 0x03}, {0x0600, 0x01}
        };
        for (auto [cmd, flg] : tries) {
            if (saw_asleep) break;
            auto pkt = make_v3_pkt(cmd, flg);
            dev.flush_input(4);
            if (dev.write(pkt, 200)) {
                std::vector<uint8_t> resp;
                for (int t = 0; t < 4 && !saw_asleep; ++t) {
                    if (dev.read(resp, 140) == 0) break;
                    if (parse_v3_resp(resp, cmd)) return res;
                }
            }
            if (!saw_asleep && info.feature_report_len >= 64 && dev.set_feature(pkt)) {
                Sleep(25);
                std::vector<uint8_t> resp;
                if (dev.get_feature(resp, 0x4D) && parse_v3_resp(resp, cmd)) return res;
            }
        }
        if (saw_asleep) return res;
    }

    // 3. V2 反码 Feature 兜底（MCHOSE M7/L7/A7/G3 等 3837/41E4/5253 on FF01:0001）：先试 0x11 再试 0x12
    if (info.feature_report_len >= 21) {
        const uint8_t rids[2] = {0x11, 0x12};
        for (uint8_t rid : rids) {
            std::vector<uint8_t> req(info.feature_report_len, 0xFF);
            req[0] = rid;
            req[1] = static_cast<uint8_t>(0x06u ^ 0xFFu); // ~0x06 = 0xF9
            if (!dev.set_feature(req)) continue;
            Sleep(35);
            std::vector<uint8_t> r;
            if (!dev.get_feature(r, rid) || r.size() < 13) continue;
            uint8_t inv_cmd = static_cast<uint8_t>(0x06u ^ 0xFFu);
            size_t base = 0;
            if ((r[0] == 0x11 || r[0] == 0x12) && r[1] == inv_cmd) base = 2;
            else if (r[0] == inv_cmd) base = 1;
            else continue;
            if (base + 11 > r.size()) continue;
            uint8_t dec[20]{};
            size_t dlen = std::min<size_t>(sizeof(dec), r.size() - base);
            bool all_zero = true;
            for (size_t i = 0; i < dlen; ++i) {
                dec[i] = static_cast<uint8_t>(r[base + i] ^ 0xFFu);
                if (dec[i] != 0) all_zero = false;
            }
            if (all_zero) return res;
            uint8_t lvl = dec[9];
            if (lvl == 0 || lvl > 100) {
                if (dlen < 13 || dec[12] == 0 || dec[12] > 100) continue;
                lvl = dec[12];
            }
            res.ok = true;
            res.percent = lvl;
            res.charging = (dec[10] == 1);
            if (verbose) std::printf("[MCHOSE-Inv] %04X:%04X rid=0x%02X -> %u%% chg=%d\n", info.vid, info.pid, rid, lvl, res.charging ? 1 : 0);
            return res;
        }
    }
    return res;
}

// 华硕 ASUS ROG 无线键盘 / 鼠标协议（VID 0B05, FF00:0001, 65B）
// 华硕 ASUS ROG 无线键盘 / 鼠标 / Omni / SpeedNova / Cetra Open / Strix Go 2.4（VID 0B05）
ProtocolQueryResult run_asus_rog(const DeviceProtocolRule& rule, const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) {
        if (verbose) std::printf("[ASUS-ROG] open failed %04X:%04X (err=%lu)\n", info.vid, info.pid, GetLastError());
        return res;
    }

    // 1. ROG Strix Go 2.4 (0B05:18D6 / 18D7): FF 1B mV 查询
    if (info.pid == 0x18D6 || info.pid == 0x18D7) {
        std::array<uint8_t, 65> req{};
        req[0] = 0x00; req[1] = 0xFF; req[2] = 0x1B;
        dev.flush_input(4);
        if (!dev.write(req, 200)) return res;
        std::vector<uint8_t> r;
        for (int t = 0; t < 5; ++t) {
            size_t n = dev.read(r, 180);
            if (n < 10) continue;
            size_t off = (r[0] == 0x00 && n >= 11 && r[1] == 0xFF) ? 1u : 0u;
            if (off + 10 > n || r[off] != 0xFF) continue;
            if (r[off + 1] == 0x00) return res;
            if (r[off + 1] != 0x1B) continue;
            int raw = (static_cast<int>(r[off + 2]) << 8) | static_cast<int>(r[off + 3]);
            if (raw < 2500 || raw > 4500) return res;
            bool chg = (r[off + 9] == 0x0A) || (info.pid == 0x18D7);
            int mv = raw - (chg ? 160 : 0);
            uint8_t pct = (mv >= 4100) ? 100u : (mv >= 3800) ? 75u : (mv >= 3700) ? 50u : (mv >= 3500) ? 25u : 10u;
            res.ok = true;
            res.percent = pct;
            res.charging = chg;
            if (verbose) std::printf("[ASUS-StrixGo] %04X:%04X %dmV -> %u%% chg=%d\n", info.vid, info.pid, mv, pct, chg ? 1 : 0);
            return res;
        }
        return res;
    }

    // 2. ROG Cetra Open (0B05:1CAC): CC 12 12 ([5]=L, [6]=R, [7]=case) + CC 12 11 chg
    if (info.pid == 0x1CAC) {
        std::array<uint8_t, 64> req{};
        req[0] = 0xCC; req[1] = 0x12; req[2] = 0x12;
        dev.flush_input(4);
        if (dev.write(req, 200)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 5; ++t) {
                size_t n = dev.read(r, 180);
                if (n < 8) continue;
                size_t off = (r[0] == 0xCC && r[1] == 0x12 && r[2] == 0x12) ? 0u
                           : ((n >= 9 && r[1] == 0xCC && r[2] == 0x12 && r[3] == 0x12) ? 1u : static_cast<size_t>(-1));
                if (off == static_cast<size_t>(-1) || off + 7 >= n) continue;
                int min_b = 101;
                if (r[off + 5] >= 1 && r[off + 5] <= 100) min_b = std::min(min_b, static_cast<int>(r[off + 5]));
                if (r[off + 6] >= 1 && r[off + 6] <= 100) min_b = std::min(min_b, static_cast<int>(r[off + 6]));
                if (min_b > 100 && r[off + 7] >= 1 && r[off + 7] <= 100) min_b = r[off + 7];
                if (min_b <= 100) {
                    res.ok = true;
                    res.percent = static_cast<uint8_t>(min_b);
                    req[2] = 0x11;
                    if (dev.write(req, 160)) {
                        for (int k = 0; k < 3; ++k) {
                            size_t cn = dev.read(r, 140);
                            if (cn >= 7 && r[0] == 0xCC && r[1] == 0x12 && r[2] == 0x11) {
                                res.charging = (r[5] != 0 || r[6] != 0);
                                break;
                            }
                        }
                    }
                    return res;
                }
            }
        }
        return res;
    }

    // 3. Omni (1ACE) / SpeedNova 8K (1AD0) 复合接收器与独立 ROG 鼠键
    const bool is_omni = (info.pid == 0x1ACE || info.pid == 0x1AD0);
    const bool is_falchion = (info.pid == 0x193E || info.pid == 0x193C || info.pid == 0x1B04);
    const bool is_strix_carry = (info.pid == 0x18B4);
    const bool is_step_mouse = (info.pid == 0x18E5 || info.pid == 0x18E3 ||
                                info.pid == 0x1960 || info.pid == 0x195E ||
                                info.pid == 0x1A59 || info.pid == 0x1A57 ||
                                info.pid == 0x1908 || info.pid == 0x1906 ||
                                info.pid == 0x1949 || info.pid == 0x1947);

    uint8_t rid = 0x00;
    std::vector<uint8_t> subcmds;
    if (is_omni) {
        if (info.usage_page == 0xFF01 || rule.kind == DeviceKind::Mouse) {
            rid = 0x03;
            subcmds = {0x07};
        } else {
            rid = 0x02;
            subcmds = {0x01};
        }
    } else if (rule.kind == DeviceKind::Mouse || info.usage_page == 0xFF01) {
        subcmds = {0x07, 0x01};
    } else {
        subcmds = {0x01, 0x07};
    }

    for (uint8_t sub : subcmds) {
        std::array<uint8_t, 65> pkt{};
        pkt[0] = rid;
        pkt[1] = 0x12;
        pkt[2] = sub;

        for (int attempt = 0; attempt < (sub == 0x07 ? 2 : 1); ++attempt) {
            dev.flush_input(4);
            if (!dev.write(pkt, 220)) break;

            std::vector<uint8_t> resp;
            for (int t = 0; t < 5; ++t) {
                size_t n = dev.read(resp, 180);
                if (n < 10) continue;

                // 跳过 FF AA（鼠标休眠/错误应答）
                if ((resp[0] == 0xFF && resp[1] == 0xAA) ||
                    (n >= 3 && (resp[0] == rid) && resp[1] == 0xFF && resp[2] == 0xAA)) {
                    break;
                }

                size_t off = (resp[0] == 0x12 && resp[1] == sub) ? 0u
                           : ((n >= 11 && resp[1] == 0x12 && resp[2] == sub) ? 1u : static_cast<size_t>(-1));
                if (off == static_cast<size_t>(-1)) continue;

                if (sub == 0x07) {
                    // 鼠标 12 07：电量在 off+4（Strix Carry 在 off+6），充电在 off+9 != 0
                    if (off + 9 >= n) continue;
                    uint8_t raw = is_strix_carry ? resp[off + 6] : resp[off + 4];
                    if (raw == 0xFE || raw == 0xFF) continue;
                    bool chg = (resp[off + 9] != 0);
                    int pct = -1;
                    if (is_step_mouse) {
                        if (raw <= 4) pct = static_cast<int>(raw) * 25;
                    } else if (raw <= 100) {
                        pct = (raw <= 4 && !is_omni && !is_strix_carry && info.pid < 0x1970)
                            ? (static_cast<int>(raw) * 25)
                            : static_cast<int>(raw);
                    }
                    if (pct >= 0 && pct <= 100 && (pct > 0 || chg)) {
                        res.ok = true;
                        res.percent = static_cast<uint8_t>(pct);
                        res.charging = chg;
                        if (verbose) std::printf("[ASUS-ROG-Mouse] %04X:%04X rid=%02X -> %u%% chg=%d\n", info.vid, info.pid, rid, *res.percent, chg ? 1 : 0);
                        return res;
                    }
                    if (raw == 0 && !chg) break; // 鼠标休眠，重试一次后退出
                } else {
                    // 键盘 12 01：Falchion 精确电量在 off+10 / 粗档在 off+5，其他键盘在 off+5，充电在 off+8 == 1
                    if (is_falchion && off + 10 < n) {
                        uint8_t exact = resp[off + 10];
                        uint8_t coarse = resp[off + 5];
                        bool chg = (resp[off + 8] == 1);
                        int pct = (exact > 0 && exact <= 100) ? exact
                                : (coarse <= 10 ? static_cast<int>(coarse) * 10 : -1);
                        if (pct >= 0 && pct <= 100 && (pct > 0 || chg)) {
                            res.ok = true;
                            res.percent = static_cast<uint8_t>(pct);
                            res.charging = chg;
                            return res;
                        }
                    } else if (off + 8 < n) {
                        uint8_t b5 = resp[off + 5];
                        if (b5 == 0xFE || b5 == 0xFF) continue;
                        bool chg = (resp[off + 8] == 1);
                        if (b5 <= 100 && (b5 > 0 || chg)) {
                            res.ok = true;
                            res.percent = b5;
                            res.charging = chg;
                            if (verbose) std::printf("[ASUS-ROG-KB] %04X:%04X rid=%02X -> %u%% chg=%d\n", info.vid, info.pid, rid, b5, chg ? 1 : 0);
                            return res;
                        }
                    }
                }
            }
        }
    }
    return res;
}

// CompX / 北盈 20 字节 Report 0x13 键盘协议（狼蛛 F87/F99 Pro、灵豹 K98、迈从 G75/K87/G98/G87 V2、VGN、RK 等）
// P0 安全保护：对 3554:FA09 先通过零写入 GetFeature(0x06) on FF04:0002 分类，
// 对 KZZI K98 / i75 / iLovbee B98 严禁主动写入，自动降级为纯被动只听！
ProtocolQueryResult run_mchose_legacy(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;

    // 0. 3554:FA09 安全指纹分类（零写入 GetFeature(0x06)）
    bool passive_only = false;
    if (info.vid == 0x3554 && info.pid == 0xFA09) {
        std::string mfr = wide_to_utf8(info.manufacturer);
        std::string prod = wide_to_utf8(info.product);
        for (char& c : mfr) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (char& c : prod) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

        if (prod.find("ilovbee") != std::string::npos || prod.find("b98") != std::string::npos ||
            prod.find("kzzi") != std::string::npos) {
            passive_only = true;
        } else if (mfr == "cx") {
            passive_only = true; // 保守默认：CX 厂 3554:FA09 仅对确切已知活跃指纹放行主动写
            auto siblings = HidDevice::enumerate(0x3554, 0xFA09);
            for (const auto& s : siblings) {
                if (!info.container_id.empty() && !s.container_id.empty() && s.container_id != info.container_id) continue;
                if (s.usage_page == 0xFF04 && s.usage == 0x0002 && s.feature_report_len == 8) {
                    HidDevice fdev;
                    std::vector<uint8_t> feat;
                    if (fdev.open_features_only(s.path) && fdev.get_feature_len(feat, 0x06, 8) && feat.size() == 8) {
                        static constexpr uint8_t kCxActive[8] = {0x06, 0x00, 0x02, 0x00, 0xE2, 0x00, 0x91, 0x4F};
                        if (std::memcmp(feat.data(), kCxActive, 8) == 0) {
                            passive_only = false;
                        }
                    }
                    break;
                }
            }
        }
    }

    auto parse = [&](const std::vector<uint8_t>& r) -> bool {
        if (r.size() < 20) return false;
        size_t off = (r[0] == 0x13) ? 0u
                   : ((r.size() >= 21 && r[1] == 0x13) ? 1u : static_cast<size_t>(-1));
        if (off == static_cast<size_t>(-1) || off + 20 > r.size()) return false;
        uint32_t s = 0;
        for (size_t i = 0; i < 19; ++i) s += r[off + i];
        // 允许 MCHOSE/AULA 单包末字节为 0x00 或标准 sum8
        if (r[off + 19] != 0x00 && static_cast<uint8_t>(s & 0xFFu) != r[off + 19]) return false;

        uint8_t level = 0;
        uint8_t flags = 0;
        bool valid_batt = false;
        if ((r[off + 1] & 0x7Fu) == 0x4A && (r[off + 2] == 0x01 || r[off + 2] == 0x00) &&
            r[off + 3] == 0x00 && r[off + 4] == 0x02) {
            level = r[off + 5];
            flags = r[off + 6];
            valid_batt = true;
        } else if (r[off + 1] == 0x0A && (r[off + 2] == 0x01 || r[off + 2] == 0x00) &&
                   r[off + 4] == 0x04 && r[off + 5] == 0x05) {
            level = r[off + 6];
            flags = r[off + 7];
            valid_batt = true;
        }
        if (!valid_batt || level == 0 || level > 100) return false;

        res.ok = true;
        res.percent = level;
        res.charging = ((flags >> 4) == 1u && (flags & 0x0Fu) == 0u);
        if (verbose) std::printf("[Beiying-13] %04X:%04X%s -> %u%% chg=%d\n", info.vid, info.pid, passive_only ? " (passive)" : "", level, res.charging ? 1 : 0);
        return true;
    };

    if (passive_only) {
        HidDevice dev;
        if (!dev.open(info.path, false)) return res;
        std::vector<uint8_t> r;
        DWORD dl = GetTickCount() + 900u;
        while (GetTickCount() < dl) {
            if (dev.read(r, std::min<DWORD>(dl - GetTickCount(), 220u)) >= 20 && parse(r)) return res;
        }
        return res;
    }

    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    auto make_frame = [](uint8_t cmd, uint8_t arg) {
        std::array<uint8_t, 20> f{};
        f[0] = 0x13;
        f[1] = cmd;
        f[2] = arg;
        uint32_t s = 0;
        for (size_t i = 0; i < 19; ++i) s += f[i];
        f[19] = static_cast<uint8_t>(s & 0xFFu);
        return f;
    };

    const auto f_sess = make_frame(0x05, 0x01);
    const auto f_q1   = make_frame(0x4A, 0x01);
    const auto f_q0   = make_frame(0x4A, 0x00);

    dev.flush_input(4);
    dev.write(f_sess, 150);
    if (dev.write(f_q1, 180)) {
        std::vector<uint8_t> r;
        for (int t = 0; t < 5; ++t) {
            if (dev.read(r, 120) == 0) break;
            if (parse(r)) return res;
        }
    }
    if (dev.write(f_q0, 180)) {
        std::vector<uint8_t> r;
        for (int t = 0; t < 4; ++t) {
            if (dev.read(r, 120) == 0) break;
            if (parse(r)) return res;
        }
    }
    if (info.feature_report_len >= 20 && dev.set_feature(f_q1)) {
        Sleep(25);
        std::vector<uint8_t> r;
        if (dev.get_feature(r, 0x13) && parse(r)) return res;
    }
    return res;
}

// 赛睿 SteelSeries 无线鼠标（Aerox 3/3 Gen2/5/9, Rival 3 WL/Gen2, Rival 650, Rival Pro, Prime）
ProtocolQueryResult run_steelseries_mouse(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    // 1. Rival 3 Wireless (1830/1872) & Rival 650 (1726/172B): 00 AA 01 -> [0]=pct, [2]=chg
    if (info.pid == 0x1830 || info.pid == 0x1872 || info.pid == 0x1726 || info.pid == 0x172B) {
        std::array<uint8_t, 65> pkt{};
        pkt[0] = 0x00; pkt[1] = 0xAA; pkt[2] = 0x01;
        dev.flush_input(4);
        if (dev.write(pkt, 180)) {
            std::vector<uint8_t> r;
            if (dev.read(r, 250) >= 3) {
                size_t off = (r[0] == 0x00 && r.size() >= 4) ? 1u : 0u;
                uint8_t pct = r[off];
                bool chg = (r[off + 2] != 0);
                if (pct <= 100 && (pct > 0 || chg)) {
                    res.ok = true;
                    res.percent = pct;
                    res.charging = chg;
                    if (verbose) std::printf("[SteelSeries-Rival] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, pct, chg ? 1 : 0);
                    return res;
                }
            }
        }
        return res;
    }

    // 2. Aerox 3 Wireless Gen 2 (1890 / 1892): [cmd, state(0=bat,1=chg,2=full), pct]
    const bool is_aerox3_gen2 = (info.pid == 0x1890 || info.pid == 0x1892);
    const uint8_t cmds[] = {(info.pid == 0x1892) ? static_cast<uint8_t>(0x92) : static_cast<uint8_t>(0xD2),
                            (info.pid == 0x1892) ? static_cast<uint8_t>(0xD2) : static_cast<uint8_t>(0x92)};
    for (uint8_t cmd : cmds) {
        std::array<uint8_t, 65> pkt{};
        pkt[0] = 0x00;
        pkt[1] = cmd;
        dev.flush_input(4);
        if (!dev.write(pkt, 180)) continue;

        std::vector<uint8_t> r;
        for (int t = 0; t < 4; ++t) {
            if (dev.read(r, 150) < 3) break;
            size_t off = (r[0] == cmd) ? 0u : ((r[1] == cmd) ? 1u : static_cast<size_t>(-1));
            if (off == static_cast<size_t>(-1) || off + 2 >= r.size()) continue;
            if (is_aerox3_gen2) {
                uint8_t st = r[off + 1];
                uint8_t pct = r[off + 2];
                if (st > 2 || pct > 100) continue;
                if (info.pid == 0x1890 && st == 0 && pct == 0) continue;
                res.ok = true;
                res.percent = (st == 2) ? 100u : pct;
                res.charging = (st == 1);
                if (verbose) std::printf("[SteelSeries-Aerox3G2] %04X:%04X -> %u%% st=%u\n", info.vid, info.pid, *res.percent, st);
                return res;
            }
            // Rival Pro: 92 00 <pct>
            if (cmd == 0x92 && r[off + 1] == 0x00 && r[off + 2] >= 1 && r[off + 2] <= 100 && info.pid == 0x1866) {
                res.ok = true;
                res.percent = r[off + 2];
                return res;
            }
            uint8_t b = r[off + 1];
            bool chg = (b & 0x80u) != 0;
            uint8_t raw = b & 0x7Fu;
            if (raw == 0) continue;
            int pct = (raw <= 21) ? std::clamp((static_cast<int>(raw) - 1) * 5, 0, 100)
                                  : std::clamp(static_cast<int>(raw), 0, 100);
            res.ok = true;
            res.percent = static_cast<uint8_t>(pct);
            res.charging = chg;
            if (verbose) std::printf("[SteelSeries-Mouse] %04X:%04X cmd=0x%02X -> %u%% chg=%d\n", info.vid, info.pid, cmd, *res.percent, chg ? 1 : 0);
            return res;
        }
    }
    return res;
}

// 赛睿 SteelSeries 无线耳机（Arctis 1/7/7+/9/Pro WL / Nova 3P/5/7/Pro/Elite/Omni / GameBuds）
ProtocolQueryResult run_steelseries_headset(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    // 1. Arctis 1 Wireless (12B3/12B6/12D5/12D7): 06 12 -> [2]!=01 online, [3]=pct
    if (info.pid == 0x12B3 || info.pid == 0x12B6 || info.pid == 0x12D5 || info.pid == 0x12D7) {
        std::array<uint8_t, 64> pkt{};
        pkt[0] = 0x06; pkt[1] = 0x12;
        dev.flush_input(4);
        if (dev.write(pkt, 180)) {
            std::vector<uint8_t> r;
            if (dev.read(r, 300) >= 4) {
                size_t off = (r[0] == 0x06 && r[1] == 0x12) ? 0u : ((r.size() >= 5 && r[1] == 0x06 && r[2] == 0x12) ? 1u : 0u);
                if (off + 3 < r.size() && r[off + 2] != 0x01 && r[off + 3] <= 100 && r[off + 3] > 0) {
                    res.ok = true;
                    res.percent = r[off + 3];
                    return res;
                }
            }
        }
        return res;
    }

    // 2. Arctis Pro Wireless (1290): 41 AA -> [0]!=02 online; 40 AA -> [0]=0..4 * 25%
    if (info.pid == 0x1290) {
        auto pro_cmd = [&](uint8_t cmd, std::vector<uint8_t>& r) -> bool {
            std::array<uint8_t, 33> p1{}; p1[0] = 0x00; p1[1] = cmd; p1[2] = 0xAA;
            std::array<uint8_t, 32> p2{}; p2[0] = cmd;  p2[1] = 0xAA;
            dev.flush_input(4);
            if (!dev.write(p1, 180) && !dev.write(p2, 180)) return false;
            return dev.read(r, 300) >= 2;
        };
        std::vector<uint8_t> r;
        if (!pro_cmd(0x41, r)) return res;
        size_t o1 = (r[0] == 0x00 && r.size() >= 2) ? 1u : 0u;
        if (r[o1] == 0x02) return res;
        if (pro_cmd(0x40, r)) {
            size_t o2 = (r[0] == 0x00 && r.size() >= 2) ? 1u : 0u;
            if (r[o2] <= 4) {
                res.ok = true;
                res.percent = static_cast<uint8_t>(r[o2] * 25u);
                return res;
            }
        }
        return res;
    }

    // 3. Arctis 9 (12C2 / 12C4): 00 20 -> AA 01 .. <raw 0x64..0x9A> <chg>
    if (info.pid == 0x12C2 || info.pid == 0x12C4) {
        std::array<uint8_t, 65> pkt{};
        pkt[0] = 0x00; pkt[1] = 0x20;
        dev.flush_input(4);
        if (dev.write(pkt, 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 4; ++t) {
                size_t n = dev.read(r, 150);
                if (n < 5) break;
                size_t off = (r[0] == 0xAA) ? 0u : ((n >= 6 && r[1] == 0xAA) ? 1u : static_cast<size_t>(-1));
                if (off == static_cast<size_t>(-1) || off + 4 >= n) continue;
                if (r[off + 1] != 0x01 || r[off + 4] == 0xFF) return res;
                int raw = static_cast<int>(r[off + 3]);
                int pct = std::clamp(((raw - 0x64) * 100 + 27) / (0x9A - 0x64), 1, 100);
                res.ok = true;
                res.percent = static_cast<uint8_t>(pct);
                res.charging = (r[off + 4] == 0x01);
                return res;
            }
        }
        return res;
    }

    // 4. Nova Elite (2244) & Nova Pro Omni (2290): 01 B0 -> [6]=pct, [14]==0x08, [15]=01 off / 02 chg
    if (info.pid == 0x2244 || info.pid == 0x2290) {
        std::array<uint8_t, 64> pkt{};
        pkt[0] = 0x01; pkt[1] = 0xB0;
        dev.flush_input(4);
        if (dev.write(pkt, 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 4; ++t) {
                size_t n = dev.read(r, 180);
                if (n < 17) break;
                if (r[0] != 0x01 || r[1] != 0xB0) continue;
                if (r[14] != 0x08 || r[15] == 0x01) return res;
                uint8_t pct = std::min<uint8_t>(r[6], 100);
                if (pct == 99) pct = 100;
                res.ok = true;
                res.percent = pct;
                res.charging = (r[15] == 0x02);
                if (verbose) std::printf("[SteelSeries-Omni] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, pct, res.charging ? 1 : 0);
                return res;
            }
        }
        return res;
    }

    // 5. Nova Pro Wireless (12E0 / 12E5 / 225D): 06 B0 -> [6]=0..8, [15]=01 off / 02 chg
    if (info.pid == 0x12E0 || info.pid == 0x12E5 || info.pid == 0x225D) {
        std::array<uint8_t, 64> pkt{};
        pkt[0] = 0x06; pkt[1] = 0xB0;
        dev.flush_input(4);
        if (dev.write(pkt, 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 4; ++t) {
                size_t n = dev.read(r, 150);
                if (n < 16) break;
                size_t off = (r[0] == 0x06 && r[1] == 0xB0) ? 0u
                           : ((n >= 17 && r[1] == 0x06 && r[2] == 0xB0) ? 1u : static_cast<size_t>(-1));
                if (off == static_cast<size_t>(-1) || off + 15 >= n) continue;
                if (r[off + 15] == 0x01) return res;
                if (r[off + 6] <= 8 && (r[off + 6] > 0 || r[off + 15] == 0x02)) {
                    res.ok = true;
                    res.percent = static_cast<uint8_t>((static_cast<int>(r[off + 6]) * 100 + 4) / 8);
                    res.charging = (r[off + 15] == 0x02);
                    return res;
                }
            }
        }
        return res;
    }

    const bool is_gamebuds = (info.pid == 0x230A || info.pid == 0x2317);
    const bool is_arctis7p = (info.pid == 0x220E || info.pid == 0x2212 || info.pid == 0x2216 || info.pid == 0x2236);
    const bool is_nova_3p_5 = (info.pid == 0x2269 || info.pid == 0x226D || info.pid == 0x2232 ||
                               info.pid == 0x2253 || info.pid == 0x2255 || info.pid == 0x2264);
    const bool is_nova_discrete = (info.pid == 0x2202 || info.pid == 0x2206 || info.pid == 0x220A ||
                                   info.pid == 0x223A || info.pid == 0x227A || info.pid == 0x22A4);

    // 6. Nova 3P / Nova 5 / Nova 7 / Arctis 7+ / GameBuds (00 B0) 与 Arctis 7 (06 18)
    const std::array<std::pair<uint8_t, uint8_t>, 2> probes = {{
        {0x00, 0xB0},
        {0x06, 0x18},
    }};

    for (auto [b0, b1] : probes) {
        std::array<uint8_t, 65> pkt{};
        pkt[0] = b0;
        pkt[1] = b1;
        dev.flush_input(4);
        if (!dev.write(pkt, 180)) continue;

        std::vector<uint8_t> r;
        for (int t = 0; t < 4; ++t) {
            size_t n = dev.read(r, 150);
            if (n < 5) break;

            if (b1 == 0xB0) {
                size_t off = (r[0] == 0xB0) ? 0u : ((r[1] == 0xB0) ? 1u : static_cast<size_t>(-1));
                if (off == static_cast<size_t>(-1) || off + 4 >= n) continue;

                if (is_gamebuds) {
                    if (off + 6 >= n) continue;
                    int lvl = -1;
                    if (r[off + 3] == 0x03 && r[off + 5] <= 100) lvl = r[off + 5];
                    if (r[off + 4] == 0x03 && r[off + 6] <= 100) {
                        lvl = (lvl < 0) ? static_cast<int>(r[off + 6]) : std::min(lvl, static_cast<int>(r[off + 6]));
                    }
                    if (lvl < 0) return res;
                    res.ok = true;
                    res.percent = static_cast<uint8_t>(lvl);
                    return res;
                }
                if (is_nova_3p_5) {
                    if (r[off + 1] != 0x03) return res;
                    uint8_t pct = std::min<uint8_t>(r[off + 3], 100);
                    if (pct > 0 || r[off + 4] == 0x01) {
                        res.ok = true;
                        res.percent = pct;
                        res.charging = (r[off + 4] == 0x01);
                        return res;
                    }
                    continue;
                }
                if (is_arctis7p) {
                    if (r[off + 1] == 0x01) return res;
                    if (r[off + 2] <= 4) {
                        res.ok = true;
                        res.percent = static_cast<uint8_t>(r[off + 2] * 25u);
                        res.charging = (r[off + 3] == 0x01); // 0x03 为正常放电，严禁误判充电！
                        return res;
                    }
                    continue;
                }
                // Nova 7 / 7X / 7P：r[3]==0x00 离线，0x01|0x02 充电，0x03 正常放电！
                uint8_t conn = r[off + 1];
                uint8_t raw  = r[off + 2];
                uint8_t chg  = r[off + 3];
                if (chg == 0x00 || conn == 0x01 || conn == 0x02) return res;
                int pct = (is_nova_discrete && raw <= 4)
                    ? (static_cast<int>(raw) * 25)
                    : (raw <= 4 ? (static_cast<int>(raw) * 25) : (raw <= 100 ? static_cast<int>(raw) : -1));
                if (pct >= 0 && (pct > 0 || chg == 1 || chg == 2)) {
                    res.ok = true;
                    res.percent = static_cast<uint8_t>(pct);
                    res.charging = (chg == 1 || chg == 2);
                    if (verbose) std::printf("[SteelSeries-Nova] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
                    return res;
                }
            } else if (b1 == 0x18) {
                size_t off = (r[0] == 0x06 && r[1] == 0x18) ? 0u
                           : ((r[1] == 0x06 && r[2] == 0x18) ? 1u : static_cast<size_t>(-1));
                if (off == static_cast<size_t>(-1) || off + 2 >= n) continue;
                uint8_t bat = r[off + 2];
                if (bat > 0 && bat <= 100) {
                    res.ok = true;
                    res.percent = bat;
                    res.charging = (off + 3 < n && r[off + 3] == 1);
                    if (verbose) std::printf("[SteelSeries-Arctis] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, bat, res.charging ? 1 : 0);
                    return res;
                }
            }
        }
    }
    return res;
}

// 极度未知 HyperX 无线耳机（Cloud II Core / III / III S / Stinger 3 / II / Alpha / Flight / Flight 2 / Stinger Core）
ProtocolQueryResult run_hyperx_headset(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;

    // 0. Cloud Flight 2 (03F0:0AC1, FF90): 纯被动零写入监听（严禁发 50 02！）
    if (info.vid == 0x03F0 && info.pid == 0x0AC1) {
        HidDevice pdev;
        if (!pdev.open(info.path, false)) return res;
        DWORD dl = GetTickCount() + 1800u;
        std::vector<uint8_t> r;
        bool saw_chg = false;
        while (GetTickCount() < dl) {
            size_t n = pdev.read(r, std::min<DWORD>(dl - GetTickCount(), 220u));
            if (n < 3) continue;
            size_t off = (r[0] == 0x00 && n >= 4) ? 1u : 0u;
            if (r[off] == 0x45) continue; // 心跳忽略
            if (r[off] == 0xFB && off + 2 < n) {
                if (r[off + 1] == 0x09 && r[off + 2] <= 1) { saw_chg = (r[off + 2] == 1); continue; }
                if (r[off + 1] == 0x0A && r[off + 2] == 0) return res;
                if (r[off + 1] == 0x13 && off + 3 < n && r[off + 3] <= 100) {
                    res.ok = true; res.percent = r[off + 3]; res.charging = saw_chg;
                    if (verbose) std::printf("[HyperX-Flight2] -> %u%% chg=%d\n", *res.percent, saw_chg ? 1 : 0);
                    return res;
                }
            } else if (r[off] == 0x51 && off + 2 < n && r[off + 1] == 0x02 && r[off + 2] <= 100) {
                res.ok = true; res.percent = r[off + 2]; res.charging = saw_chg;
                return res;
            }
        }
        return res;
    }

    // 0b. Cloud Stinger Core / Core DTS (FF00:0001 Feature 0xFF)
    if (info.usage_page == 0xFF00 && info.feature_report_len >= 13 &&
        ((info.vid == 0x0951 && (info.pid == 0x170B || info.pid == 0x1713 || info.pid == 0x173F)) ||
         (info.vid == 0x03F0 && (info.pid == 0x0A8E || info.pid == 0x0A93 || info.pid == 0x0B93)))) {
        HidDevice fdev;
        if (!fdev.open_features_only(info.path) && !fdev.open(info.path, true)) return res;
        static constexpr uint8_t kConn[20] = {0xFF, 0x07, 0x00, 0xFD, 0x04, 0x00, 0x00, 0x02, 0x82, 0x03, 0x05, 0x29, 0x0F, 0x00, 0x00, 0x03, 0x68, 0x10, 0x00, 0x00};
        static constexpr uint8_t kBat[12]  = {0xFF, 0x07, 0x00, 0xFD, 0x04, 0x0C, 0xF1, 0x02, 0x01, 0x04, 0xF0, 0x0C};
        std::vector<uint8_t> lr;
        if (!fdev.set_feature(kConn)) return res;
        Sleep(25);
        if (!fdev.get_feature(lr, 0xFF) || lr.size() < 13 || lr[11] != 0x01) return res;
        if (!fdev.set_feature(kBat)) return res;
        std::vector<uint8_t> br;
        for (int t = 0; t < 8; ++t) {
            Sleep(25);
            if (!fdev.get_feature(br, 0xFF) || br.size() < 13) continue;
            if (br[0] != 0xFF || (br[9] != 0x03 && br[9] != 0x05 && br[9] != 0x06)) continue;
            int mv = static_cast<int>(br[11]) | (static_cast<int>(br[12]) << 8);
            if (mv < 3000 || mv > 4500) continue;
            static constexpr std::pair<int, int> kChg[] = {
                {4130, 100}, {4090, 90}, {4050, 80}, {4000, 70}, {3967, 60}, {3946, 50},
                {3930, 40}, {3916, 30}, {3871, 20}, {3831, 10}, {3400, 0}
            };
            static constexpr std::pair<int, int> kDis[] = {
                {4121, 100}, {4042, 90}, {3954, 80}, {3905, 70}, {3838, 60}, {3785, 50},
                {3763, 40}, {3738, 30}, {3700, 20}, {3651, 10}, {3517, 0}
            };
            res.ok = true;
            res.charging = (br[9] == 0x05);
            res.percent = (br[9] == 0x06) ? 100u
                : (br[9] == 0x05 ? mv_curve_to_percent(mv, kChg, std::size(kChg))
                                 : mv_curve_to_percent(mv, kDis, std::size(kDis)));
            return res;
        }
        return res;
    }

    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    auto write_any = [&](std::span<const uint8_t> pkt) -> bool {
        if (dev.write(pkt, 200)) return true;
        if (dev.set_output_report(pkt)) return true;
        return dev.set_feature(pkt);
    };

    // 1. Cloud II Core Wireless & Cloud III Wireless (UP=FF13, 52B/62B: 66 89 / 66 0D + 66 8A + 66 82)
    if (info.usage_page == 0xFF13 && dev.output_report_len() >= 52 && info.vid == 0x03F0) {
        std::array<uint8_t, 52> pkt{};
        pkt[0] = 0x66;
        pkt[1] = 0x89;
        dev.flush_input(4);
        if (write_any(pkt)) {
            std::vector<uint8_t> r;
            bool got_level = false;
            for (int t = 0; t < 6; ++t) {
                size_t n = dev.read(r, 160);
                if (n < 5) break;
                size_t off = (r[0] == 0x66 && (r[1] == 0x89 || r[1] == 0x0D)) ? 0u
                           : ((n >= 6 && r[1] == 0x66 && (r[2] == 0x89 || r[2] == 0x0D)) ? 1u : static_cast<size_t>(-1));
                if (off == static_cast<size_t>(-1) || off + 4 >= n) continue;
                if (r[off + 2] == 0 && r[off + 3] == 0 && r[off + 4] == 0) continue;
                if (r[off + 4] > 100) return res;
                res.ok = true;
                res.percent = r[off + 4];
                got_level = true;
                break;
            }
            if (got_level) {
                std::array<uint8_t, 52> cpkt{};
                cpkt[0] = 0x66;
                cpkt[1] = 0x8A;
                if (write_any(cpkt)) {
                    for (int t = 0; t < 3; ++t) {
                        size_t n = dev.read(r, 140);
                        if (n < 3) break;
                        size_t off = (r[0] == 0x66 && (r[1] == 0x8A || r[1] == 0x0C)) ? 0u
                                   : ((n >= 4 && r[1] == 0x66 && (r[2] == 0x8A || r[2] == 0x0C)) ? 1u : static_cast<size_t>(-1));
                        if (off != static_cast<size_t>(-1) && off + 2 < n) {
                            // 1 = 充电中, 2 = 外接供电/已充满
                            if (r[off + 2] == 1) { res.charging = true; break; }
                            if (r[off + 2] == 2) { res.charging = (*res.percent < 100); break; }
                            if (r[off + 2] == 0) { res.charging = false; break; }
                        }
                    }
                }
                if (verbose) std::printf("[HyperX-6689] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
                return res;
            }
        }
    }

    // 2. Cloud Alpha Wireless (03F0:098D, 0951:1743/1765, UP=FF43:0202): 先查 21 BB 03 链接 -> 21 BB 0B 电量 -> 21 BB 0C 充电
    if (info.usage_page == 0xFF43 || info.pid == 0x098D || info.pid == 0x1743 || info.pid == 0x1765) {
        auto alpha_ask = [&](uint8_t cmd, uint8_t& out_v) -> bool {
            std::array<uint8_t, 31> pkt{};
            pkt[0] = 0x21; pkt[1] = 0xBB; pkt[2] = cmd;
            dev.flush_input(4);
            if (!dev.write(pkt, 180)) return false;
            std::vector<uint8_t> r;
            for (int t = 0; t < 5; ++t) {
                size_t n = dev.read(r, 150);
                if (n < 4) break;
                size_t off = (r[0] == 0x21 && r[2] == cmd) ? 0u
                           : ((n >= 5 && r[1] == 0x21 && r[3] == cmd) ? 1u : static_cast<size_t>(-1));
                if (off != static_cast<size_t>(-1) && off + 3 < n) {
                    out_v = r[off + 3];
                    return true;
                }
            }
            return false;
        };
        uint8_t link = 0, lvl = 0, chg = 0;
        if (alpha_ask(0x03, link) && link == 0x01) return res; // 0x01 = 未连接
        if (alpha_ask(0x0B, lvl) && lvl >= 1 && lvl <= 100) {
            if (alpha_ask(0x03, link) && link == 0x01) return res;
            res.ok = true;
            res.percent = lvl;
            if (alpha_ask(0x0C, chg)) res.charging = (chg == 0x01);
            if (verbose) std::printf("[HyperX-Alpha] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, lvl, res.charging ? 1 : 0);
            return res;
        }
        return res;
    }

    // 3. Cloud II Wireless (03F0:0696 / 018B / 0C8C / 0D93, 0951:1718): Kingston 1718 需先 GetInputReport(0x06) 唤醒
    if (dev.output_report_len() >= 20 && info.usage_page != 0x01C0) {
        if (info.vid == 0x0951 && info.pid == 0x1718) {
            std::vector<uint8_t> wake;
            dev.get_input_report(wake, 0x06);
        }
        std::array<uint8_t, 52> pkt{};
        pkt[0] = 0x06; pkt[1] = 0xFF; pkt[2] = 0xBB; pkt[3] = 0x02;
        dev.flush_input(4);
        if (dev.write(pkt, 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 4; ++t) {
                size_t n = dev.read(r, 180);
                if (n < 8) break;
                size_t off = (r[0] == 0x06 && r[1] == 0xFF && r[2] == 0xBB && r[3] == 0x02) ? 0u
                           : ((n >= 9 && r[1] == 0x06 && r[2] == 0xFF && r[3] == 0xBB && r[4] == 0x02) ? 1u : static_cast<size_t>(-1));
                if (off == static_cast<size_t>(-1) || off + 7 >= n) continue;
                if (r[off + 5] == 0 && r[off + 6] == 0 && r[off + 7] == 0) continue;
                if (r[off + 7] <= 100) {
                    res.ok = true;
                    res.percent = r[off + 7];
                    std::array<uint8_t, 52> cpkt{};
                    cpkt[0] = 0x06; cpkt[1] = 0xFF; cpkt[2] = 0xBB; cpkt[3] = 0x03;
                    if (dev.write(cpkt, 160)) {
                        for (int k = 0; k < 3; ++k) {
                            size_t cn = dev.read(r, 140);
                            if (cn < 5) break;
                            size_t coff = (r[0] == 0x06 && r[1] == 0xFF && r[2] == 0xBB && r[3] == 0x03) ? 0u
                                        : ((cn >= 6 && r[1] == 0x06 && r[2] == 0xFF && r[3] == 0xBB && r[4] == 0x03) ? 1u : static_cast<size_t>(-1));
                            if (coff != static_cast<size_t>(-1) && coff + 4 < cn) {
                                res.charging = (r[coff + 4] == 1);
                                break;
                            }
                        }
                    }
                    if (verbose) std::printf("[HyperX-Cloud2] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
                    return res;
                }
            }
        }
    }

    // 4. Cloud Flight (0951:16C4/1723/1749, 03F0:0E90): 21 FF 05 -> BE mV [3..4]
    if ((info.vid == 0x0951 && (info.pid == 0x16C4 || info.pid == 0x1723 || info.pid == 0x1749)) ||
        (info.vid == 0x03F0 && info.pid == 0x0E90)) {
        std::array<uint8_t, 20> pkt{};
        pkt[0] = 0x21; pkt[1] = 0xFF; pkt[2] = 0x05;
        dev.flush_input(4);
        if (dev.write(pkt, 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 4; ++t) {
                size_t n = dev.read(r, 180);
                if (n < 5) break;
                if (r[0] != 0x21 || r[1] != 0xFF || r[2] != 0x05) continue;
                int mv = (static_cast<int>(r[3]) << 8) | static_cast<int>(r[4]);
                if (mv >= 3000 && mv <= 4600) {
                    static constexpr std::pair<int, int> kFlightCurve[] = {
                        {3975, 100}, {3900, 80}, {3800, 50}, {3700, 25}, {3648, 8}, {3300, 0}
                    };
                    res.ok = true;
                    res.charging = (mv > 0x100B);
                    if (!res.charging) {
                        res.percent = mv_curve_to_percent(mv, kFlightCurve, std::size(kFlightCurve));
                    }
                    return res;
                }
            }
        }
        return res;
    }

    // 5. Cloud Flight S / Kingston Cloud II (0951:16EA/16EB/1718/0B92): 06 00 02 ... BB 02
    if (info.vid == 0x0951 && info.usage_page == 0xFF13 && dev.output_report_len() >= 62) {
        std::array<uint8_t, 62> pkt{};
        pkt[0] = 0x06; pkt[2] = 0x02; pkt[4] = 0x9A; pkt[7] = 0x68;
        pkt[8] = 0x4A; pkt[9] = 0x8E; pkt[10] = 0x0A; pkt[14] = 0xBB; pkt[15] = 0x02;
        dev.flush_input(4);
        if (dev.write(pkt, 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 4; ++t) {
                size_t n = dev.read(r, 160);
                if (n < 8) break;
                if (r[0] != 0x0A && r[2] == 0xBB && r[3] == 0x02 && r[7] > 0 && r[7] <= 100) {
                    res.ok = true;
                    res.percent = r[7];
                    pkt[15] = 0x03;
                    if (dev.write(pkt, 160)) {
                        for (int k = 0; k < 3; ++k) {
                            size_t cn = dev.read(r, 140);
                            if (cn < 5) break;
                            if (r[0] != 0x0A && r[2] == 0xBB && r[3] == 0x03 && (r[4] == 1 || r[4] == 2)) {
                                res.charging = (r[4] == 1);
                                break;
                            }
                        }
                    }
                    return res;
                }
            }
        }
    }

    // 6. Cloud III S / Stinger 3 / MIX 2 (03F0:02CC/06BE/03C6/0FAE, UP=01C0): 仅发 06，顺带解析被动 0D 事件
    if (info.usage_page == 0x01C0) {
        std::array<uint8_t, 64> pkt{};
        pkt[0] = 0x0C; pkt[1] = 0x02; pkt[2] = 0x03; pkt[3] = 0x01; pkt[4] = 0x00; pkt[5] = 0x06;
        dev.flush_input(4);
        if (dev.write(pkt, 180)) {
            std::vector<uint8_t> r;
            bool saw_chg = false;
            for (int t = 0; t < 6; ++t) {
                size_t n = dev.read(r, 180);
                if (n < 6) break;
                if (r[0] == 0x0D && r[1] == 0x02 && r[2] == 0x03 && r[3] == 0x00) {
                    if (r[4] == 0x0A && r[5] <= 1) saw_chg = (r[5] == 1);
                    if (r[4] == 0x0C && r[5] == 0) return res;
                    continue;
                }
                if (n < 7) continue;
                size_t off = (r[0] == 0x0C && r[1] == 0x02 && r[5] == 0x06) ? 0u
                           : ((n >= 8 && r[1] == 0x0C && r[2] == 0x02 && r[6] == 0x06) ? 1u : static_cast<size_t>(-1));
                if (off != static_cast<size_t>(-1)) {
                    if (r[off + 6] > 100) return res;
                    if (r[off + 6] == 0 && off + 8 < n && r[off + 7] == 0 && r[off + 8] == 0) continue;
                    res.ok = true;
                    res.percent = r[off + 6];
                    res.charging = saw_chg;
                    if (verbose) std::printf("[HyperX-Cloud3S] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
                    return res;
                }
            }
        }
    }
    return res;
}

// 海盗船 Corsair 无线耳机与 Slipstream（Bragi FF42 含 0x10 充电 + 0x36 多槽位 + 双读防 iCUE 抢包；VOID FFC5）
ProtocolQueryResult run_corsair_headset(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    // 1. Corsair Bragi / Slipstream（UP=FF42）
    if (info.usage_page == 0xFF42) {
        const bool numbered = (dev.output_report_len() == 64 && dev.input_report_len() == 64);

        auto bragi_once = [&](uint8_t tgt, uint8_t prop, uint32_t& out_v, bool& err_status) -> bool {
            err_status = false;
            const uint8_t src = static_cast<uint8_t>(tgt - 0x08u);
            if (numbered) {
                std::array<uint8_t, 64> pkt{};
                pkt[0] = 0x02; pkt[1] = tgt; pkt[2] = 0x02; pkt[3] = prop;
                dev.flush_input(4);
                if (!dev.write(pkt, 180)) return false;
                std::vector<uint8_t> r;
                for (int t = 0; t < 4; ++t) {
                    size_t n = dev.read(r, 140);
                    if (n < 8) break;
                    if ((r[0] == 0x01 || r[0] == 0x02) && r[1] == src && r[2] == 0x02) {
                        if (r[3] != 0x00) { err_status = true; return false; }
                        out_v = static_cast<uint32_t>(r[4]) |
                                (static_cast<uint32_t>(r[5]) << 8) |
                                (static_cast<uint32_t>(r[6]) << 16) |
                                (static_cast<uint32_t>(r[7]) << 24);
                        return true;
                    }
                }
            } else {
                std::array<uint8_t, 65> pkt{};
                pkt[0] = 0x00; pkt[1] = tgt; pkt[2] = 0x02; pkt[3] = prop;
                dev.flush_input(4);
                if (!dev.write(pkt, 180)) return false;
                std::vector<uint8_t> r;
                for (int t = 0; t < 4; ++t) {
                    size_t n = dev.read(r, 140);
                    if (n < 5) break;
                    size_t off = (r[0] == 0x00 && n >= 6) ? 1u : 0u;
                    if (r[off] == src && r[off + 1] == 0x02) {
                        if (r[off + 2] != 0x00) { err_status = true; return false; }
                        out_v = static_cast<uint32_t>(r[off + 3]) | (static_cast<uint32_t>(r[off + 4]) << 8);
                        return true;
                    }
                }
            }
            return false;
        };

        // 连续两次读数一致，防止与后台 iCUE 抢包读串属性
        auto bragi_agreed = [&](uint8_t tgt, uint8_t prop, uint32_t& out_v) -> bool {
            bool err = false;
            uint32_t last = 0;
            if (!bragi_once(tgt, prop, last, err)) return false;
            for (int k = 0; k < 3; ++k) {
                uint32_t cur = 0;
                if (!bragi_once(tgt, prop, cur, err)) return false;
                if (cur == last) { out_v = cur; return true; }
                last = cur;
            }
            return false;
        };

        std::vector<uint8_t> targets;
        uint32_t mask = 0;
        if (bragi_agreed(0x08, 0x36, mask) && mask != 0) {
            for (uint8_t bit = 1; bit <= 7; ++bit) {
                if ((mask & (1u << bit)) != 0) targets.push_back(static_cast<uint8_t>(0x08u + bit));
            }
        }
        if (targets.empty()) targets = {0x09, 0x08};

        for (uint8_t tgt : targets) {
            uint32_t raw_bat = 0;
            if (!bragi_agreed(tgt, 0x0F, raw_bat)) continue;
            if (raw_bat == 0) {
                uint32_t retry_bat = 0;
                if (bragi_agreed(tgt, 0x0F, retry_bat)) raw_bat = retry_bat;
            }
            if (raw_bat < 10 || raw_bat > 1000) continue;
            res.ok = true;
            res.percent = static_cast<uint8_t>(std::clamp((static_cast<int>(raw_bat) + 5) / 10, 1, 100));
            uint32_t chg_st = 0;
            if (bragi_agreed(tgt, 0x10, chg_st)) {
                res.charging = (chg_st == 1);
                if (chg_st == 3) { res.percent = 100; res.charging = false; }
            }
            if (verbose) std::printf("[Corsair-Bragi] %04X:%04X tgt=0x%02X -> %u%% chg=%d\n", info.vid, info.pid, tgt, *res.percent, res.charging ? 1 : 0);
            return res;
        }
        return res;
    }

    // 2. Corsair VOID / HS70 系列（UP=FFC5/FF00, C9 64 -> 仅匹配 r[0]==0x64 且校验 r[3]==0xB1）
    {
        std::array<uint8_t, 64> pkt{};
        pkt[0] = 0xC9;
        pkt[1] = 0x64;
        dev.flush_input(4);
        if (dev.write(pkt, 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 4; ++t) {
                size_t n = dev.read(r, 150);
                if (n < 5) break;
                size_t off = (r[0] == 0x64) ? 0u : ((n >= 6 && r[1] == 0x64) ? 1u : static_cast<size_t>(-1));
                if (off == static_cast<size_t>(-1) || off + 4 >= n) continue;
                // r[3] == 0xB1 为在线有效帧（0x49/0x51/0x52 为未连接），r[4]==0 为关机
                if (r[off + 3] != 0xB1 || r[off + 4] == 0) continue;
                uint8_t state = r[off + 4];
                uint8_t bat = r[off + 2] & 0x7Fu;
                if (bat <= 100) {
                    res.ok = true;
                    res.percent = bat;
                    res.charging = (state == 4 || state == 5);
                    if (verbose) std::printf("[Corsair-VOID] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, bat, res.charging ? 1 : 0);
                    return res;
                }
            }
        }
    }
    return res;
}

// Nintendo Switch Pro / Joy-Con L/R 手柄（057E:2009 / 2006 / 2007，含 Switch 模式第三方 2.4G 手柄）
ProtocolQueryResult run_switch_pro(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, false)) {
        if (!dev.open(info.path, true)) return res;
    }

    std::vector<uint8_t> r;
    for (int t = 0; t < 6; ++t) {
        size_t n = dev.read(r, 120);
        if (n < 4) continue;
        if (r[0] == 0x30 || r[0] == 0x21) {
            uint8_t hi = (r[2] >> 4) & 0x0Fu;
            bool chg = (hi & 0x01u) != 0;
            uint8_t tier = hi & 0x0Eu; // 8=Full, 6=Med, 4=Low, 2=Crit, 0=Empty
            uint8_t pct = 5;
            if (tier >= 8) pct = 100;
            else if (tier >= 6) pct = 75;
            else if (tier >= 4) pct = 50;
            else if (tier >= 2) pct = 25;

            res.ok = true;
            res.charging = chg;
            // 蓝牙充电顶档常虚标满电，保留充电态但不展示虚假 100%
            if (chg && tier >= 8) {
                res.percent = std::nullopt;
            } else {
                res.percent = pct;
            }
            if (verbose) std::printf("[SwitchPro] %04X:%04X -> tier=%u chg=%d\n", info.vid, info.pid, tier, chg ? 1 : 0);
            return res;
        }
    }
    return res;
}

// 北通 BETOP 无线手柄 2.4G 协议（VID 20BC：支持明文 02 15 与 KP20/KP40A/B/D 半字节置换密文 02 AD）
ProtocolQueryResult run_betop_24g(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    static constexpr uint8_t kNib[16] = {
        0x0, 0xA, 0x6, 0xF, 0x1, 0xC, 0x2, 0x9, 0xE, 0x3, 0x7, 0xD, 0x4, 0xB, 0x5, 0x8
    };
    auto enc_b = [](uint8_t x) -> uint8_t {
        return static_cast<uint8_t>((kNib[x >> 4] << 4) | ((x & 0x0Fu) ^ 0x08u));
    };
    auto dec_b = [](uint8_t x) -> uint8_t {
        uint8_t hi = 0;
        for (uint8_t i = 0; i < 16; ++i) if (kNib[i] == (x >> 4)) { hi = i; break; }
        return static_cast<uint8_t>((hi << 4) | ((x & 0x0Fu) ^ 0x08u));
    };

    const bool prefer_cipher =
        (info.pid == 0x5128 || info.pid == 0x515C || info.pid == 0x516A ||
         info.pid == 0x5145 || info.pid == 0x5146 || info.pid == 0x5154 ||
         info.pid == 0x5155 || info.pid == 0x515D || info.pid == 0x515E ||
         info.pid == 0x5169 || info.pid == 0x5127);

    auto try_mode = [&](bool cipher) -> bool {
        dev.flush_input(16);
        std::array<uint8_t, 64> pkt{};
        pkt[0] = 0x02;
        pkt[1] = cipher ? enc_b(0x15) : 0x15; // cipher => 0xAD
        if (!dev.write(pkt, 220)) {
            pkt[0] = 0x00;
            if (!dev.write(pkt, 220)) return false;
        }
        std::vector<uint8_t> r;
        for (int t = 0; t < 16; ++t) {
            size_t n = dev.read(r, 85);
            if (n < 5) break;
            if (r[0] != 0x02 && r[0] != 0x00) continue;
            if (cipher) {
                if (r[2] == 0 && r[3] == 0 && r[4] == 0) continue; // 请求回显过滤
                if (dec_b(r[1]) != 0x15) continue;
                uint8_t lvl = dec_b(r[2]);
                uint8_t st  = dec_b(r[4]);
                if (lvl > 100 || (lvl == 0 && (st & 0x0Fu) == 0)) continue;
                res.ok = true;
                res.percent = lvl;
                res.charging = (info.pid == 0x5128) ? (st == 1) : ((st & 0x0Fu) != 0);
                if (verbose) std::printf("[BETOP-Cipher] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, lvl, res.charging ? 1 : 0);
                return true;
            } else {
                if (r[1] == 0x15 && r[2] <= 100 && !(r[2] == 0 && r[4] == 0)) {
                    res.ok = true;
                    res.percent = r[2];
                    res.charging = (r[4] & 0x0Fu) != 0;
                    if (verbose) std::printf("[BETOP-Plain] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, r[2], res.charging ? 1 : 0);
                    return true;
                }
            }
        }
        return false;
    };

    if (prefer_cipher) {
        if (try_mode(true)) return res;
        try_mode(false);
    } else {
        if (try_mode(false)) return res;
        try_mode(true);
    }
    return res;
}

#ifdef BL_BUILD_SETUP
DeviceKind infer_device_kind(const HidDeviceInfo& info, DeviceKind fallback) {
    std::string p = wide_to_utf8(info.product);
    for (char& c : p) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    if (p.find("mouse") != std::string::npos || p.find("mice") != std::string::npos) return DeviceKind::Mouse;
    if (p.find("headset") != std::string::npos || p.find("headphone") != std::string::npos ||
        p.find("audio") != std::string::npos || p.find("ear") != std::string::npos ||
        p.find("buds") != std::string::npos) return DeviceKind::Headset;
    if (p.find("keyboard") != std::string::npos || p.find("keychron") != std::string::npos ||
        p.find("kb") != std::string::npos) return DeviceKind::Keyboard;
    if (p.find("gamepad") != std::string::npos || p.find("controller") != std::string::npos ||
        p.find("joy") != std::string::npos || p.find("pad") != std::string::npos) return DeviceKind::Gamepad;

    if (info.usage_page == 0x0001 && info.usage == 0x0002) return DeviceKind::Mouse;
    if (info.usage_page == 0x0001 && info.usage == 0x0006) return DeviceKind::Keyboard;
    if (info.usage_page == 0x0001 && info.usage == 0x0005) return DeviceKind::Gamepad;
    return fallback;
}

bool is_vendor_up_any_endian(uint16_t up) {
    return up >= 0xFF00 || (up & 0x00FFu) == 0x00FFu;
}
#endif

std::optional<int> extract_json_int(const std::string& json, const char* key) {
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return std::nullopt;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return std::nullopt;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    if (pos >= json.size()) return std::nullopt;
    if (json.compare(pos, 4, "true") == 0) return 1;
    if (json.compare(pos, 5, "false") == 0) return 0;

    bool neg = false;
    if (json[pos] == '-') { neg = true; ++pos; }
    if (pos >= json.size() || !std::isdigit(static_cast<unsigned char>(json[pos]))) return std::nullopt;
    int val = 0;
    while (pos < json.size() && std::isdigit(static_cast<unsigned char>(json[pos]))) {
        val = val * 10 + (json[pos] - '0');
        ++pos;
    }
    return neg ? -val : val;
}

std::optional<std::string> extract_json_string(const std::string& json, const char* key) {
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return std::nullopt;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return std::nullopt;
    size_t q1 = json.find('"', pos + 1);
    if (q1 == std::string::npos) return std::nullopt;
    size_t q2 = json.find('"', q1 + 1);
    if (q2 == std::string::npos) return std::nullopt;
    return json.substr(q1 + 1, q2 - q1 - 1);
}

std::array<uint8_t, 65> build_rawm_query_packet(bool channel0) {
    std::array<uint8_t, 65> pkt{};
    uint64_t ts = static_cast<uint64_t>(unix_now_sec());
    size_t off = 1;
    pkt[0] = 0x00;
    if (channel0) pkt[off++] = 0xC0; // PACKET_TYPE_EXTENDED | channel 0 (鼠标)
    pkt[off++] = 0x8D;               // PACKET_TYPE_EVENT_DATA | 13 bytes
    pkt[off++] = 0x01;               // CMD_QUERY
    pkt[off++] = 0x0D;
    pkt[off++] = 0x03;               // OS = PC
    pkt[off++] = 0x00;
    pkt[off++] = 0x00;
    for (int i = 0; i < 8; ++i) {
        pkt[off + i] = static_cast<uint8_t>((ts >> (i * 8)) & 0xFF);
    }
    return pkt;
}

std::array<uint8_t, 65> build_rawm_ping_packet(bool channel0) {
    std::array<uint8_t, 65> pkt{};
    size_t off = 1;
    pkt[0] = 0x00;
    if (channel0) pkt[off++] = 0xC0;
    pkt[off++] = 0x84; // PACKET_TYPE_EVENT_DATA | 4 bytes
    pkt[off++] = 0x0E;
    pkt[off++] = 0x04;
    pkt[off++] = 0x00;
    pkt[off++] = 0x00;
    return pkt;
}

void dump_rawm_hex_line(const char* prefix, const std::vector<uint8_t>& buf) {
    std::printf("%s (%zuB):", prefix, buf.size());
    size_t limit = std::min<size_t>(buf.size(), 36);
    for (size_t i = 0; i < limit; ++i) std::printf(" %02X", buf[i]);
    if (buf.size() > limit) std::printf(" ...");
    std::printf("\n");
}

void extract_rawm_event_bytes(const std::vector<uint8_t>& resp, std::string& stream,
                              ProtocolQueryResult& out) {
    if (resp.size() < 3) return;
    const size_t limit = std::min<size_t>(resp.size(), 33);
    size_t i = 1; // 跳过 Report ID 0x00
    while (i < limit) {
        uint8_t hdr = resp[i];
        if (hdr == 0x00) break;

        uint8_t ptype = hdr & 0xC0;
        if (ptype == 0xC0) {
            ++i;
            continue;
        }
        if (ptype == 0x40) break; // PACKET_TYPE_BUFFER_SIZE (流控包)
        if (ptype == 0x80) {
            size_t len = hdr & 0x3F;
            ++i;
            if (len == 0 || i + len > limit) break;

            // 检测实时推送事件 CMD_NOTIFY: [0x0B, ..., 17, percent, charging]
            if (len >= 5 && resp[i] == 0x0B) {
                for (size_t k = i + 1; k + 2 < i + len; ++k) {
                    if (resp[k] == 17 && resp[k + 1] <= 100 && resp[k + 2] <= 1) {
                        out.ok = true;
                        out.percent = resp[k + 1];
                        out.charging = (resp[k + 2] == 1);
                    }
                }
            }
            stream.append(reinterpret_cast<const char*>(resp.data() + i), len);
            break;
        }
        break;
    }
}

bool try_parse_rawm_json(const std::string& stream, ProtocolQueryResult& out, bool verbose) {
    size_t pos = 0;
    while ((pos = stream.find('{', pos)) != std::string::npos) {
        int depth = 0;
        size_t end = std::string::npos;
        for (size_t j = pos; j < stream.size(); ++j) {
            if (stream[j] == '{') ++depth;
            else if (stream[j] == '}') {
                --depth;
                if (depth == 0) {
                    end = j;
                    break;
                }
            }
        }
        if (end == std::string::npos) break;

        std::string obj = stream.substr(pos, end - pos + 1);
        if (verbose) std::printf("[RAWM] JSON payload: %s\n", obj.c_str());

        auto bat = extract_json_int(obj, "battery");
        if (!bat.has_value()) bat = extract_json_int(obj, "bat");
        if (!bat.has_value()) bat = extract_json_int(obj, "bl");

        auto dn = extract_json_string(obj, "dn");
        if (dn.has_value() && !dn->empty()) {
            out.device_name = *dn;
        }

        if (bat.has_value() && *bat >= 0 && *bat <= 100) {
            out.ok = true;
            out.percent = static_cast<uint8_t>(*bat);
            auto chr = extract_json_int(obj, "chr");
            if (!chr.has_value()) chr = extract_json_int(obj, "charging");
            out.charging = (chr.value_or(0) != 0);
            return true;
        }
        pos = end + 1;
    }
    return false;
}

ProtocolQueryResult query_rawm_channel(HidDevice& dev, bool channel0, bool verbose) {
    ProtocolQueryResult res;
    dev.flush_input();

    auto q = build_rawm_query_packet(channel0);
    auto ping = build_rawm_ping_packet(channel0);
    if (!dev.write(q, 200)) {
        if (verbose) std::printf("[RAWM] write CMD_QUERY (ch0=%d) failed\n", channel0 ? 1 : 0);
        return res;
    }

    std::string stream;
    stream.reserve(1024);
    std::vector<uint8_t> resp;
    int empty_rounds = 0;

    for (int round = 0; round < 100; ++round) {
        size_t n = dev.read(resp, 55);
        if (n > 0) {
            empty_rounds = 0;
            if (verbose && round < 6) {
                dump_rawm_hex_line(channel0 ? "[RAWM/ch0 RX]" : "[RAWM/rx RX]", resp);
            }
            extract_rawm_event_bytes(resp, stream, res);
            if (try_parse_rawm_json(stream, res, verbose) || res.ok) {
                break;
            }
        } else {
            ++empty_rounds;
            if (empty_rounds >= 5 && stream.empty()) break;
        }
        dev.write(ping, 120);
    }

    if (verbose && !res.ok && !stream.empty()) {
        std::printf("[RAWM] Accumulated %zu raw stream bytes (no battery key found yet)\n", stream.size());
    }
    return res;
}

// ---------------------------------------------------------------------------
// 13. RAWM / SADES 2.4G 无线鼠标（Nordic ESB JSON 分片协议，按需写入 devices.conf 后激活）
// ---------------------------------------------------------------------------
ProtocolQueryResult run_rawm_esb(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) {
        if (verbose) std::printf("[RAWM] Failed to open HID handle (err=%lu)\n", GetLastError());
        return res;
    }
    // 先查 Channel 0（无线接收器背后的鼠标本体），未收到再回退直连查询
    res = query_rawm_channel(dev, true, verbose);
    if (!res.ok) {
        res = query_rawm_channel(dev, false, verbose);
    }
    if (!res.percent.has_value()) {
        res.ok = false;
    }
    return res;
}

// ---------------------------------------------------------------------------
// 14. BY Tech / 原相 PIX v1 公版鼠标
//     - 变体 A (IPI 浮光/PIAO 372E:1014、前行者 EWEADN S9 Pro 372E/374A/331A):
//       Feature Report 0x03 (64B) [03 20 50 00 00 4F 81 ...] -> 回包 r[0]==03, r[1]==50, r[6]低7位电量/bit7充电
//     - 变体 B (迈从 G7 Max 41E4:1001/1003/1204、瓦尔基里 VK 374A:A301/A322):
//       Feature Report 0x03 (64B) [03 22 50 00 02 4F 81 ...] -> 回包 r[0]==03, r[4]==02 (或 r[1]==50)
// ---------------------------------------------------------------------------
ProtocolQueryResult run_bytech_mouse(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true) && !dev.open(info.path, false)) return res;

    auto try_variant = [&](uint8_t sum_byte, uint8_t target_byte, bool match_r1_50) -> bool {
        std::array<uint8_t, 64> req{};
        req[0] = 0x03;
        req[1] = sum_byte;
        req[2] = 0x50;
        req[3] = 0x00;
        req[4] = target_byte;
        req[5] = 0x4F;
        req[6] = 0x81;
        if (!dev.set_feature(req)) return false;

        constexpr DWORD waits[] = {35, 55, 60, 80, 140};
        std::vector<uint8_t> r;
        for (DWORD w : waits) {
            Sleep(w);
            if (!dev.get_feature(r, 0x03) || r.size() < 7) continue;
            if (r[0] != 0x03) continue;
            if (r[2] == 0x50 && r[5] == 0x4F) continue; // 仍为请求回显，继续等待设备回包
            const bool hdr_ok = match_r1_50 ? (r[1] == 0x50 || r[4] == 0x02)
                                            : (r[4] == 0x02 || r[1] == 0x50);
            if (!hdr_ok) continue;
            uint8_t level = r[6] & 0x7F;
            if (level >= 1 && level <= 100) {
                res.ok = true;
                res.percent = level;
                res.charging = ((r[6] & 0x80) != 0) && (level < 100);
                if (verbose) {
                    std::printf("[BYTech-Mouse] %04X:%04X (tgt=%02X) -> %u%% chg=%d\n",
                                info.vid, info.pid, target_byte, level, res.charging ? 1 : 0);
                }
                return true;
            }
        }
        return false;
    };

    if (info.vid == 0x41E4) {
        if (try_variant(0x22, 0x02, false)) return res;
        try_variant(0x20, 0x00, true);
    } else {
        if (try_variant(0x20, 0x00, true)) return res;
        try_variant(0x22, 0x02, false);
    }
    return res;
}

// ---------------------------------------------------------------------------
// 15. 北盈 8K 键盘接收器（372E:106C AULA HERO 68 Air/XS、ATK 8K 373B:1242/1244/1255）
//     UP=0xFF60/0x0061, 20B Report 0x09 分包协议（CMD 0x87 + 逐帧 ACK + FE 05 推送）
// ---------------------------------------------------------------------------
ProtocolQueryResult run_bytech_8k(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    constexpr uint8_t kRep = 0x09;
    auto low_sum = [](const uint8_t* p, size_t n) -> uint8_t {
        uint32_t s = 0;
        for (size_t i = 0; i < n; ++i) s += p[i];
        return static_cast<uint8_t>(s & 0xFF);
    };
    auto valid_frame = [&](const std::vector<uint8_t>& f) -> bool {
        if (f.size() < 6 || f[0] != kRep || f[1] != 0x66) return false;
        size_t len = f[4] & 0x7F;
        return len <= 14 && f.size() > 5 + len && f[5 + len] == low_sum(f.data() + 1, 4 + len);
    };
    auto send_ack = [&](const std::vector<uint8_t>& f) {
        std::array<uint8_t, 20> ack{};
        ack[0] = kRep;
        ack[1] = f[1];
        ack[2] = f[2];
        ack[3] = f[3];
        ack[4] = f[4] & 0x80;
        ack[5] = static_cast<uint8_t>((ack[1] + ack[2] + ack[3] + ack[4]) & 0xFF);
        dev.write(ack, 120);
    };
    auto parse_level = [&](uint8_t val, uint8_t flags) -> bool {
        if (val < 1 || val > 100) return false;
        res.ok = true;
        if (flags & 0x0F) {
            res.percent = 100;
            res.charging = false;
        } else {
            res.percent = val;
            res.charging = (flags & 0xF0) != 0;
        }
        return true;
    };
    auto parse_frame = [&](const std::vector<uint8_t>& f) -> bool {
        if (!valid_frame(f)) return false;
        size_t len = f[4] & 0x7F;
        if (len < 4 || (f[3] & 0x7F) != 1) return false;
        if (f[5] == 0xFE && f[6] == 0x05 && f.size() >= 9) {
            return parse_level(f[7], f[8]);
        }
        size_t p = (f[5] == kRep && f[6] == 0x87) ? 6 : 5;
        if (f.size() > p + 7 && f[p] == 0x87 && f[p + 1] == 0x00 && len >= (p + 8 - 5)) {
            return parse_level(f[p + 6], f[p + 7]);
        }
        return false;
    };
    auto take_frame = [&](const std::vector<uint8_t>& f) -> bool {
        if (!valid_frame(f)) return false;
        size_t len = f[4] & 0x7F;
        if (len > 0) send_ack(f);
        parse_frame(f);
        return len == 0;
    };

    // 先消费缓冲区已有推送帧（如 FE 05 实时电量推送）
    std::vector<uint8_t> f;
    for (int i = 0; i < 8 && !res.ok; ++i) {
        if (dev.read(f, 10) == 0) break;
        take_frame(f);
    }
    if (res.ok) return res;

    // 构造 64 字节 0x87 电量查询并拆为 5 包 20B 帧
    std::array<uint8_t, 64> data{};
    data[0] = kRep;
    data[1] = 0x87;
    data[4] = 0x01;
    data[63] = static_cast<uint8_t>(0xFF - low_sum(data.data(), 63));

    static uint8_t sync_ctr = 1;
    for (int attempt = 0; attempt < 2 && !res.ok; ++attempt) {
        for (uint8_t idx = 0; idx < 5; ++idx) {
            uint8_t s = (sync_ctr + idx) & 7;
            size_t off = static_cast<size_t>(idx) * 14;
            size_t plen = std::min<size_t>(14, data.size() - off);
            std::array<uint8_t, 20> pkt{};
            pkt[0] = kRep;
            pkt[1] = 0x66;
            pkt[2] = static_cast<uint8_t>(5 | ((s & 4) << 5));
            pkt[3] = static_cast<uint8_t>((idx + 1) | ((s & 2) << 6));
            pkt[4] = static_cast<uint8_t>(plen | ((s & 1) << 7));
            for (size_t k = 0; k < plen; ++k) pkt[5 + k] = data[off + k];
            pkt[5 + plen] = low_sum(pkt.data() + 1, 4 + plen);

            bool acked = false;
            for (int tries = 0; tries < 3 && !acked; ++tries) {
                if (!dev.write(pkt, 150)) break;
                DWORD dl = GetTickCount() + 150;
                while (!acked && GetTickCount() < dl) {
                    DWORD rem = dl - GetTickCount();
                    if (dev.read(f, std::min<DWORD>(rem, 80)) > 0) {
                        acked = take_frame(f);
                    }
                }
            }
        }
        sync_ctr = static_cast<uint8_t>((sync_ctr + 5) & 7);

        DWORD reply_dl = GetTickCount() + 1200;
        while (!res.ok && GetTickCount() < reply_dl) {
            DWORD rem = reply_dl - GetTickCount();
            if (dev.read(f, std::min<DWORD>(rem, 150)) > 0) take_frame(f);
        }
        // ACK 应答的剩余分包，避免接收器重复重传
        if (res.ok) {
            DWORD rest_dl = GetTickCount() + 220;
            while (GetTickCount() < rest_dl) {
                DWORD rem = rest_dl - GetTickCount();
                if (dev.read(f, std::min<DWORD>(rem, 60)) == 0) break;
                take_frame(f);
            }
            if (verbose) {
                std::printf("[BYTech-8K] %04X:%04X -> %u%% chg=%d\n",
                            info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
            }
            return res;
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 16. LeadJoy / LiteEMF 天剑 Pro / Xeno Pro（4131:830A, UP=0xFF80/0x0001, 65B MessagePack）
//     严禁向待机态 4131:8008 写入；只读查询 [00 A5 08 CC 81 A1 63 0E 0C ...] ({"c":14})
// ---------------------------------------------------------------------------
struct ZhiwanParsed {
    bool has_cmd = false;
    int cmd = -1;
    bool has_err = false;
    int err = 0;
    bool has_batt = false;
    int mb = 0;
    int sb = 0;
    bool has_chg = false;
    bool chg = false;
};

bool skip_msgpack_value(const uint8_t* d, size_t n, size_t& pos, int depth);

bool parse_msgpack_int(const uint8_t* d, size_t n, size_t& pos, int& out) {
    if (pos >= n) return false;
    uint8_t m = d[pos++];
    if (m <= 0x7F) { out = m; return true; }
    if (m >= 0xE0) { out = static_cast<int8_t>(m); return true; }
    if (m == 0xCC && pos < n) { out = d[pos++]; return true; }
    if (m == 0xCD && pos + 2 <= n) { out = (d[pos] << 8) | d[pos + 1]; pos += 2; return true; }
    if (m == 0xD0 && pos < n) { out = static_cast<int8_t>(d[pos++]); return true; }
    if (m == 0xD1 && pos + 2 <= n) { out = static_cast<int16_t>((d[pos] << 8) | d[pos + 1]); pos += 2; return true; }
    --pos;
    return false;
}

bool parse_msgpack_str(const uint8_t* d, size_t n, size_t& pos, std::string& out) {
    if (pos >= n) return false;
    uint8_t m = d[pos++];
    size_t len = 0;
    if ((m & 0xE0) == 0xA0) len = m & 0x1F;
    else if (m == 0xD9 && pos < n) len = d[pos++];
    else { --pos; return false; }
    if (pos + len > n) return false;
    out.assign(reinterpret_cast<const char*>(d + pos), len);
    pos += len;
    return true;
}

bool parse_msgpack_map(const uint8_t* d, size_t n, size_t& pos, ZhiwanParsed& out, int depth) {
    if (depth > 8 || pos >= n) return false;
    uint8_t m = d[pos++];
    size_t count = 0;
    if ((m & 0xF0) == 0x80) count = m & 0x0F;
    else if (m == 0xDE && pos + 2 <= n) { count = (d[pos] << 8) | d[pos + 1]; pos += 2; }
    else return false;

    for (size_t i = 0; i < count; ++i) {
        std::string key;
        if (!parse_msgpack_str(d, n, pos, key)) {
            if (!skip_msgpack_value(d, n, pos, depth + 1)) return false;
            if (!skip_msgpack_value(d, n, pos, depth + 1)) return false;
            continue;
        }
        if (pos >= n) return false;
        if ((key == "r" || key == "d") && ((d[pos] & 0xF0) == 0x80 || d[pos] == 0xDE)) {
            if (!parse_msgpack_map(d, n, pos, out, depth + 1)) return false;
            continue;
        }
        if (key == "c") {
            int v = 0;
            if (parse_msgpack_int(d, n, pos, v)) { out.has_cmd = true; out.cmd = v; continue; }
        } else if (key == "e") {
            int v = 0;
            if (parse_msgpack_int(d, n, pos, v)) { out.has_err = true; out.err = v; continue; }
        } else if (key == "mb" || key == "master_battery") {
            int v = 0;
            if (parse_msgpack_int(d, n, pos, v)) { out.has_batt = true; out.mb = v; continue; }
        } else if (key == "sb" || key == "slave_battery") {
            int v = 0;
            if (parse_msgpack_int(d, n, pos, v)) { out.has_batt = true; out.sb = v; continue; }
        } else if (key == "cs" || key == "is_charging") {
            if (d[pos] == 0xC2) { ++pos; out.has_chg = true; out.chg = false; continue; }
            if (d[pos] == 0xC3) { ++pos; out.has_chg = true; out.chg = true; continue; }
            int v = 0;
            if (parse_msgpack_int(d, n, pos, v)) { out.has_chg = true; out.chg = (v != 0); continue; }
        }
        if (!skip_msgpack_value(d, n, pos, depth + 1)) return false;
    }
    return true;
}

bool skip_msgpack_value(const uint8_t* d, size_t n, size_t& pos, int depth) {
    if (depth > 8 || pos >= n) return false;
    uint8_t m = d[pos++];
    if (m <= 0x7F || m >= 0xE0 || m == 0xC0 || m == 0xC2 || m == 0xC3) return true;
    if ((m & 0xE0) == 0xA0) { size_t l = m & 0x1F; if (pos + l > n) return false; pos += l; return true; }
    if ((m & 0xF0) == 0x90) { size_t c = m & 0x0F; for (size_t i = 0; i < c; ++i) if (!skip_msgpack_value(d, n, pos, depth + 1)) return false; return true; }
    if ((m & 0xF0) == 0x80) { size_t c = m & 0x0F; for (size_t i = 0; i < c * 2; ++i) if (!skip_msgpack_value(d, n, pos, depth + 1)) return false; return true; }
    if (m == 0xCC || m == 0xD0) { if (pos + 1 > n) return false; pos += 1; return true; }
    if (m == 0xCD || m == 0xD1) { if (pos + 2 > n) return false; pos += 2; return true; }
    if (m == 0xCE || m == 0xD2 || m == 0xCA) { if (pos + 4 > n) return false; pos += 4; return true; }
    if (m == 0xCF || m == 0xD3 || m == 0xCB) { if (pos + 8 > n) return false; pos += 8; return true; }
    if (m == 0xC4 || m == 0xD9) { if (pos >= n) return false; size_t l = d[pos++]; if (pos + l > n) return false; pos += l; return true; }
    if (m == 0xC5 || m == 0xDA) { if (pos + 2 > n) return false; size_t l = (d[pos] << 8) | d[pos + 1]; pos += 2; if (pos + l > n) return false; pos += l; return true; }
    if (m == 0xDC) { if (pos + 2 > n) return false; size_t c = (d[pos] << 8) | d[pos + 1]; pos += 2; for (size_t i = 0; i < c; ++i) if (!skip_msgpack_value(d, n, pos, depth + 1)) return false; return true; }
    if (m == 0xDE) { if (pos + 2 > n) return false; size_t c = (d[pos] << 8) | d[pos + 1]; pos += 2; for (size_t i = 0; i < c * 2; ++i) if (!skip_msgpack_value(d, n, pos, depth + 1)) return false; return true; }
    return false;
}

ProtocolQueryResult run_leadjoy_zhiwan(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    // 严禁向 LiteEMF R20 待机态 PID 0x8008 打开或写入
    if (info.vid == 0x4131 && info.pid == 0x8008) return res;
    if (info.input_report_len != 65 || info.output_report_len != 65) return res;

    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    dev.flush_input(16);
    std::array<uint8_t, 65> req{};
    req[0] = 0x00;
    req[1] = 0xA5;
    req[2] = 0x08;
    req[3] = 0xCC;
    req[4] = 0x81;
    req[5] = 0xA1;
    req[6] = 'c';
    req[7] = 0x0E;
    req[8] = 0x0C;
    if (!dev.write(req, 200)) return res;

    std::vector<uint8_t> raw;
    DWORD dl = GetTickCount() + 750;
    for (int t = 0; t < 12 && GetTickCount() < dl; ++t) {
        DWORD rem = dl - GetTickCount();
        size_t n = dev.read(raw, std::min<DWORD>(rem, 180));
        if (n < 5) break;

        size_t start = (n == 65 && raw[0] == 0x00) ? 1
                     : ((raw[0] == 0x00 && n >= 6 && raw[1] == 0xA5) ? 1 : 0);
        size_t flen_avail = n - start;
        const uint8_t* f = raw.data() + start;
        if (flen_avail < 5 || f[0] != 0xA5 || f[2] != 0xCC) continue;
        size_t flen = f[1];
        if (flen < 5 || flen > flen_avail) continue;

        uint32_t chk = 0;
        for (size_t i = 0; i + 1 < flen; ++i) chk += f[i];
        if ((chk & 0xFF) != f[flen - 1]) continue;

        ZhiwanParsed zp;
        size_t pos = 0;
        if (!parse_msgpack_map(f + 3, flen - 4, pos, zp, 0)) continue;
        if (!zp.has_cmd || zp.cmd != 0x0E) continue;
        if (zp.has_err && zp.err != 0) continue;
        if (!zp.has_batt) continue;

        int raw_pct = (zp.sb >= 1 && zp.sb <= 100) ? zp.sb
                    : ((zp.mb >= 1 && zp.mb <= 100) ? zp.mb : 0);
        if (raw_pct == 0 && !zp.chg) return res; // 手柄休眠/未连接
        res.ok = true;
        if (raw_pct >= 1) res.percent = static_cast<uint8_t>(raw_pct);
        res.charging = zp.chg;
        if (verbose) {
            std::printf("[LeadJoy-Zhiwan] %04X:%04X -> mb=%d sb=%d chg=%d\n",
                        info.vid, info.pid, zp.mb, zp.sb, zp.chg ? 1 : 0);
        }
        return res;
    }
    return res;
}

// ---------------------------------------------------------------------------
// 17. 雷蛇无线耳机协议族（BlackShark V3/V2 HS/V2 Pro/V3 X、Kraken V4/V4 Pro、Barracuda X/Pro、Nari）
// ---------------------------------------------------------------------------
ProtocolQueryResult run_razer_headset(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true) && !dev.open(info.path, false)) return res;

    // 0. Razer PA 协议耳机（BlackShark V2 Pro 2023 / Barracuda Pro / Barracuda 2.4 / Barracuda X 2022）
    if (info.pid == 0x0555 || info.pid == 0x0A49 ||
        info.pid == 0x053A || info.pid == 0x053C ||
        info.pid == 0x054E || info.pid == 0x0550 || info.pid == 0x0552) {
        return engines_tier3::run_razer_pa_headset(info, verbose);
    }

    // 1. AudioValkyrie / MediaTek（UP=FF14，或 Kraken V4 Pro 0568/0567 & Kitty V3 Pro 0588/0587 的 FF00）
    const bool is_kraken_v4_pro = (info.pid == 0x0567 || info.pid == 0x0568 || info.pid == 0x0587 || info.pid == 0x0588);
    if (info.usage_page == 0xFF14 || (is_kraken_v4_pro && info.usage_page == 0xFF00)) {
        auto make_rz = [](uint8_t cmd, uint8_t domain) {
            std::array<uint8_t, 64> p{};
            p[0] = 0x02; p[2] = 0x60; p[6] = 0x04; p[9] = domain; p[10] = cmd;
            uint8_t x = 0;
            for (size_t i = 0; i < 62; ++i) x ^= p[i];
            p[62] = x;
            return p;
        };
        const uint8_t domain = (info.pid == 0x056E || info.pid == 0x056B ||
                                info.pid == 0x0567 || info.pid == 0x0587) ? 0x00u : 0x80u;
        dev.flush_input(4);
        if (dev.write(make_rz(0x21, domain), 180)) {
            std::vector<uint8_t> r;
            bool saw_chg = false;
            for (int t = 0; t < 6; ++t) {
                size_t n = dev.read(r, 180);
                if (n < 14) break;
                if (r[0] != 0x02) continue;
                // RF 链路断开事件：02 02 60 .. 20 02 02 00
                if (r[10] == 0x20 && r[11] == 0x02 && r[12] == 0x02 && r[13] == 0x00) return res;
                if (r[10] == 0x2A && r[13] <= 1) { saw_chg = (r[13] == 1); continue; }
                if ((r[2] & 0xE0u) == 0x60 &&
                    (r[9] == domain || r[9] == 0x80) && r[10] == 0x21 &&
                    (r[11] == 0x01 || r[11] == 0x02) && r[12] == 0x01) {
                    if (r[13] == 0xFF || r[13] == 0 || r[13] > 100) return res;
                    res.ok = true;
                    res.percent = r[13];
                    res.charging = saw_chg;
                    if (!saw_chg && dev.write(make_rz(0x2A, domain), 160)) {
                        for (int k = 0; k < 3; ++k) {
                            size_t cn = dev.read(r, 140);
                            if (cn < 14) break;
                            if (r[0] == 0x02 && (r[2] & 0xE0u) == 0x60 && r[10] == 0x2A && r[13] <= 1) {
                                res.charging = (r[13] == 1);
                                break;
                            }
                        }
                    }
                    if (verbose) std::printf("[Razer-Headset] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
                    return res;
                }
            }
        }
        return res;
    }

    // 2. BlackShark V3 X HyperSpeed（UP=FF82, Feature Report 0x07 64B + XOR byte 62）
    if (info.usage_page == 0xFF82) {
        auto v3x_cmd = [&](uint8_t cmd, uint8_t& out_v) -> bool {
            std::array<uint8_t, 64> p{};
            p[0] = 0x07; p[2] = 0x03; p[6] = 0x02; p[7] = 0x07; p[8] = cmd;
            uint8_t x = 0;
            for (size_t i = 3; i < 61; ++i) x ^= p[i];
            p[62] = x;
            if (!dev.set_feature(p)) return false;
            std::vector<uint8_t> r;
            for (int t = 0; t < 4; ++t) {
                Sleep(45);
                if (!dev.get_feature(r, 0x07) || r.size() < 63) continue;
                if (r[0] != 0x07 || r[1] != 0x02 || r[2] != 0x03 || r[7] != 0x07 || r[8] != cmd) continue;
                uint8_t rx = 0;
                for (size_t i = 3; i < 61; ++i) rx ^= r[i];
                if (rx != r[62]) continue;
                out_v = r[10];
                return true;
            }
            return false;
        };
        uint8_t lvl = 0;
        if (v3x_cmd(0x80, lvl) && lvl >= 1 && lvl <= 100) {
            res.ok = true;
            res.percent = lvl;
            uint8_t chg = 0;
            if (v3x_cmd(0x84, chg)) res.charging = (chg == 1);
            return res;
        }
        return res;
    }

    // 3. Avnera（BlackShark V2 Pro 2020 / Nari / Barracuda X 2021, UP=FF00 Feature 0xFF）
    if (info.usage_page == 0xFF00 && info.feature_report_len >= 64) {
        std::array<uint8_t, 64> req{};
        req[0] = 0xFF; req[1] = 0x0A; req[2] = 0x00; req[3] = 0xFD;
        req[4] = 0x04; req[5] = 0x12; req[6] = 0xF1; req[7] = 0x02; req[8] = 0x05;
        if (!dev.set_feature(req)) return res;
        std::vector<uint8_t> r;
        static constexpr std::pair<int, int> kLiIon[] = {
            {4150, 100}, {4000, 85}, {3900, 70}, {3800, 55},
            {3700, 35}, {3600, 20}, {3500, 8}, {3320, 0}
        };
        for (int t = 0; t < 5; ++t) {
            Sleep(80);
            if (!dev.get_feature(r, 0xFF) || r.size() < 15) continue;
            if (r[0] != 0xFF || (r[1] == 0x01 && r[2] == 0x00)) continue; // 拒绝旧缓存 FF 01 00 帧
            if (r[1] != 0x0F || r[3] != 0xFE) continue;
            int mv = (static_cast<int>(r[12]) << 8) | static_cast<int>(r[13]);
            if (mv == 0) return res;
            if (mv < 2500 || mv > 4600) continue;
            bool nari = (info.pid == 0x051C || info.pid == 0x051E);
            res.ok = true;
            if (r[11] == 0x06 || (nari && r[9] == 0x06)) {
                res.percent = 100;
                res.charging = false;
            } else if (info.pid == 0x0528 && r[11] == 0x09) {
                // BSV2 Pro 2020 充电时电压虚高，仅展示充电动画不报虚假百分比
                res.percent = std::nullopt;
                res.charging = true;
            } else {
                res.percent = (info.pid == 0x051E && r[14] >= 1 && r[14] <= 100)
                    ? r[14]
                    : mv_curve_to_percent(mv, kLiIon, std::size(kLiIon));
                res.charging = (r[11] == 0x09 || (nari && r[9] == 0x05));
            }
            return res;
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 18. Sony INZONE 无线耳机/耳塞（H5 054C:0EBF、H9 II 0FA8、INZONE Buds 0EC2）
//     UP=0xFF04, 64B Report 0x02，兼容 0x10 / 0xA0 响应与 H9 II 0x04/0x06 变体
// ---------------------------------------------------------------------------
ProtocolQueryResult run_sony_inzone(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    static std::atomic<uint16_t> tid_ctr{0x4000};
    const bool is_buds = (info.pid == 0x0EC2);
    const std::vector<uint8_t> cmds = (info.pid == 0x0FA8)
        ? std::vector<uint8_t>{0x04, 0x06}
        : std::vector<uint8_t>{0x04};

    for (uint8_t cmd : cmds) {
        uint16_t tid = tid_ctr.fetch_add(1, std::memory_order_relaxed);
        if (tid <= 1) tid = 2;
        std::array<uint8_t, 64> pkt{};
        const uint8_t hdr[11] = {0x02, 0x0C, 0x01, 0x00, 0xFC, 0x08, 0x96, 0xC3, 0x41, cmd, 0x01};
        std::memcpy(pkt.data(), hdr, sizeof(hdr));
        pkt[11] = static_cast<uint8_t>(tid & 0xFFu);
        pkt[12] = static_cast<uint8_t>((tid >> 8) & 0xFFu);
        uint32_t csum = 0;
        for (size_t i = 6; i < 13; ++i) csum += pkt[i];
        pkt[13] = static_cast<uint8_t>(csum & 0xFFu);

        dev.flush_input(4);
        if (!dev.write(pkt, 200)) continue;

        std::vector<uint8_t> r;
        for (int t = 0; t < 5; ++t) {
            size_t n = dev.read(r, 180);
            if (n < 16 || r[0] != 0x02 || r[9] != cmd || (r[10] != 0x10 && r[10] != 0xA0)) continue;
            if (r[11] != pkt[11] || r[12] != pkt[12]) continue;

            if (is_buds) {
                if (n < 20) continue;
                uint32_t rs = 0;
                for (size_t i = 5; i < 19; ++i) rs += r[i];
                if (static_cast<uint8_t>(rs & 0xFFu) != r[19]) continue;
                int min_bud = 101;
                if (r[14] <= 100) min_bud = std::min(min_bud, static_cast<int>(r[14]));
                if (r[16] <= 100) min_bud = std::min(min_bud, static_cast<int>(r[16]));
                if (min_bud > 100 && r[18] <= 100) min_bud = r[18]; // 双耳在盒时兜底盒电量
                if (min_bud <= 100) {
                    res.ok = true;
                    res.percent = static_cast<uint8_t>(min_bud);
                    if (verbose) std::printf("[Sony-INZONE] Buds -> %u%%\n", *res.percent);
                    return res;
                }
                return res;
            } else {
                size_t len = r[1];
                if (len + 1 >= n) continue;
                uint32_t rs = 0;
                for (size_t i = 5; i < len + 1; ++i) rs += r[i];
                if (static_cast<uint8_t>(rs & 0xFFu) != r[len + 1]) continue;
                size_t chg_i = (cmd == 0x06) ? 14u : 13u;
                size_t pct_i = (cmd == 0x06) ? 15u : 14u;
                if (pct_i >= n || r[pct_i] == 0xFF || r[pct_i] > 100) return res;
                res.ok = true;
                res.percent = r[pct_i];
                res.charging = (r[chg_i] != 0);
                if (verbose) std::printf("[Sony-INZONE] %04X:%04X cmd=%02X -> %u%% chg=%d\n", info.vid, info.pid, cmd, *res.percent, res.charging ? 1 : 0);
                return res;
            }
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 19. 雷柏 Rapoo 2.4G 鼠标与键盘（VT9/VT7/VT3/VT3s/VT0/MT760/V700DIY，VID 24AE）
//     仅监听状态通道 UP=0xFF00 U=0x0002（及 187B 的 U=0x000E），严禁触碰 Feature 0x2B
// ---------------------------------------------------------------------------
const char* rapoo_model_name_for_pid(uint16_t pid) {
    switch (pid) {
        case 0x1410: case 0x4610: return "Rapoo VT0";
        case 0x1411: case 0x4611: return "Rapoo VT3S";
        case 0x1412: case 0x4612: return "Rapoo VT3";
        case 0x1413: case 0x4613: return "Rapoo VT7 Gen2";
        case 0x1414: case 0x4614: return "Rapoo VT9";
        case 0x1415: case 0x4615: return "Rapoo VT1";
        case 0x1416: case 0x4616: return "Rapoo VT7 Max";
        case 0x1417: case 0x4617: return "Rapoo VT3 Max Gen2";
        case 0x1418: case 0x4618: return "Rapoo VT9 Max";
        case 0x1420: case 0x4620: return "Rapoo VT0 Max";
        case 0x1421: case 0x4621: return "Rapoo VT3S Max";
        case 0x1422: case 0x4622: return "Rapoo VT2";
        case 0x1423: case 0x4623: return "Rapoo VT2 Max";
        case 0x1444: case 0x4644: return "Rapoo VT1 Max";
        case 0x144B: case 0x464B: return "Rapoo VT3S Max V2";
        case 0x1462: case 0x4662: return "Rapoo VT3 V2";
        case 0x1464: case 0x4664: return "Rapoo VT3S V2";
        case 0x1466: case 0x4666: return "Rapoo VT9 V2";
        case 0x14A1: case 0x46A1: return "Rapoo VT0 Air MAX";
        case 0x14A5: case 0x46A5: return "Rapoo VT3 Pro V2";
        case 0x14A9: case 0x46A9: return "Rapoo VT9 Pro V2";
        case 0x1B06: case 0x4B06: return "Rapoo VT3 Max V2";
        case 0x1B07: case 0x4B07: return "Rapoo VT3S Max V2";
        case 0x185A: return "Rapoo VT9 PRO";
        case 0x1200: return "Rapoo VT9 Air";
        case 0x1215: return "Rapoo VT3 Pro";
        case 0x1233: return "Rapoo VT1 Pro Max";
        case 0x1244: return "Rapoo VT3 Pro Max";
        case 0x1870: return "Rapoo MT760";
        case 0x187B: return "Rapoo MT560";
        default: return nullptr;
    }
}

ProtocolQueryResult run_rapoo_24g(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    if (const char* known_name = rapoo_model_name_for_pid(info.pid)) {
        res.device_name = known_name;
    }

    const bool is_vt7_gen2 = (info.pid == 0x1413 || info.pid == 0x4613);
    auto parse_rapoo = [&](const std::vector<uint8_t>& f) -> bool {
        if (f.size() >= 7 && f[0] == 0xBB && f[1] == 0xB0) {
            if ((f[5] == 1 || f[5] == 2) && f[6] >= 1 && f[6] <= 100) {
                res.ok = true;
                res.percent = f[6];
                res.charging = ((f[5] & 0x02u) != 0);
                return true;
            }
            return false;
        }
        if (f.size() >= 9 && f[0] == 0xBD) {
            if ((f[7] == 1 || f[7] == 2) && f[8] >= 1 && f[8] <= 100) {
                res.ok = true;
                res.percent = f[8];
                res.charging = (f[7] == 2);
                return true;
            }
            return false;
        }
        if (f.size() >= 9 && f[0] == 0x07) {
            // 兼容 Nordic 54L (VT3s Max 24AE:1421 等) 与 VT7 Gen2：
            // 19B 帧末字节 f[18] 是递增帧计数器而非在线位；放电时 f[7] 可为 0 或 1，充电为 2 或 3
            const bool link_ok = ((f[1] & 0x0Fu) <= 2u) ||
                                 ((f[1] & 0xF0u) == 0x10u || (f[1] & 0xF0u) == 0x20u);
            if (!link_ok || f[7] > 3u) return false;
            const bool chg = (f[7] >= 2u);
            const uint8_t min_pct = (is_vt7_gen2 && !chg) ? 2u : 1u;
            if (f[8] >= min_pct && f[8] <= 100) {
                res.ok = true;
                res.percent = f[8];
                res.charging = chg;
                return true;
            }
        }
        return false;
    };

    // 枚举同物理接收器下的全部状态通道（部分雷柏接收器暴露 2 个 FF00:0002，鼠标可能只在其中一个推送）
    auto siblings = HidDevice::enumerate(info.vid, info.pid);
    std::vector<HidDevice> listeners;
    std::wstring ctrl_path;

    auto try_add_listener = [&](const std::wstring& path) {
        HidDevice d;
        if (d.open(path, false)) {
            listeners.push_back(std::move(d));
        }
    };
    try_add_listener(info.path);
    for (const auto& s : siblings) {
        if (!info.container_id.empty() && !s.container_id.empty() && s.container_id != info.container_id) {
            continue;
        }
        if (s.usage_page == 0xFF00 && s.usage == 0x000E && ctrl_path.empty()) {
            ctrl_path = s.path;
        }
        if (s.path != info.path && s.usage_page == info.usage_page && s.usage == info.usage) {
            try_add_listener(s.path);
        }
    }
    if (listeners.empty()) return res;

    // Nordic 54L 二代接收器（1410..14AF / 1B00..1B2F / 4610..46AF）与 MT760/V700DIY(1907) 等仅被动只听
    const bool is_nordic_54l =
        (info.pid >= 0x1410 && info.pid <= 0x14AF) ||
        (info.pid >= 0x1B00 && info.pid <= 0x1B2F) ||
        (info.pid >= 0x4610 && info.pid <= 0x46AF) ||
        (info.pid >= 0x4B00 && info.pid <= 0x4B2F);
    const bool listen_only = is_nordic_54l ||
                             info.pid == 0x186A || info.pid == 0x1205 || info.pid == 0x1905 ||
                             info.pid == 0x1906 || info.pid == 0x1907 || info.pid == 0x187B ||
                             info.pid == 0x1870 || info.pid == 0x185A || info.pid == 0x1200 ||
                             info.pid == 0x1211 || info.pid == 0x1214 || info.pid == 0x1215 ||
                             info.pid == 0x1233 || info.pid == 0x1235 || info.pid == 0x1244 ||
                             info.pid == 0x1601;

    // 优先尝试零写入 HidD_GetInputReport(0x07) 瞬时读电
    std::vector<uint8_t> f;
    for (auto& d : listeners) {
        if (d.get_input_report(f, 0x07) && parse_rapoo(f)) {
            if (verbose) std::printf("[Rapoo-Snap] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
            return res;
        }
    }

    auto send_unlock = [&]() {
        // 严禁触碰 VT3 V2 (1462/4662) 的 FF00:000E 固件升级口
        if (listen_only || ctrl_path.empty() || info.pid == 0x1462 || info.pid == 0x4662) return;
        HidDevice ctrl;
        if (ctrl.open(ctrl_path, true)) {
            std::array<uint8_t, 33> unlock{};
            unlock[0] = 0x06;
            unlock[1] = 0xA5;
            unlock[2] = 0xA3;
            ctrl.write(unlock, 120);
        }
    };

    // 雷柏 VT3s Max / VT3 Max 等 Nordic 54L 鼠标在静止时推送周期为 6-10 秒；
    // 主程序在后台线程轮询（不卡 UI），使用较长监听窗 + 减少 CancelIoEx 间隔以稳定捕获心跳
#ifdef BL_BUILD_SETUP
    const DWORD window_ms = is_nordic_54l ? 4500u : 2800u;
#else
    const DWORD window_ms = is_nordic_54l ? 7200u : 3600u;
#endif
    const DWORD start_tick = GetTickCount();
    const DWORD deadline = start_tick + window_ms;
    DWORD next_poke = start_tick;
    const DWORD per_read_ms = (listeners.size() > 1) ? 260u : 900u;

    while (GetTickCount() < deadline) {
        DWORD now = GetTickCount();
        if (!listen_only && now >= next_poke) {
            send_unlock();
            next_poke = now + 1200;
        }
        for (auto& d : listeners) {
            DWORD rem = (GetTickCount() < deadline) ? (deadline - GetTickCount()) : 0;
            if (rem == 0) break;
            if (d.read(f, std::min<DWORD>(per_read_ms, rem)) == 0) continue;
            if (parse_rapoo(f)) {
                if (verbose) {
                    std::printf("[Rapoo] %04X:%04X (%s) -> %u%% chg=%d\n",
                                info.vid, info.pid, res.device_name.c_str(),
                                *res.percent, res.charging ? 1 : 0);
                }
                return res;
            }
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 20. 飞智 Flydigi V1 (04B4/04B5 DInput) / V2 (37D7) 2.4G 手柄引擎
//     自动解码 deviceID 区分八爪鱼 4 / 黑武士 4 Pro / 冰原狼 / 八爪鱼 5 / 黑武士 5 Pro 等型号
// ---------------------------------------------------------------------------
const char* flydigi_model_name(uint8_t dev_id) {
    switch (dev_id) {
        case 19: return "Flydigi Apex 2";
        case 20: case 21: case 23: return "Flydigi Vader 2";
        case 22: return "Flydigi Vader 2 Pro";
        case 24: case 26: case 29: return "Flydigi Apex 3";
        case 28: return "Flydigi Vader 3";
        case 80: case 81: return "Flydigi Vader 3 Pro";
        case 84: case 104: return "Flydigi Apex 4";
        case 85: case 91: case 105: return "Flydigi Vader 4 Pro";
        case 95: return "Flydigi Direwolf 3";
        case 128: case 129: case 133: case 134: case 135: return "Flydigi Apex 5";
        case 130: return "Flydigi Vader 5 Pro";
        case 132: case 146: case 147: case 148: case 151: return "Flydigi Direwolf 4";
        case 149: case 150: case 152: return "Flydigi Apex 6";
        default: return nullptr;
    }
}

ProtocolQueryResult run_flydigi_24g(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    auto decode_flydigi_batt = [&](uint8_t b, bool ten_step) -> bool {
        uint8_t status = (b >> 4) & 0x0Fu;
        uint8_t level = b & 0x0Fu;
        if (status == 2u) {
            res.ok = true;
            res.percent = 100;
            res.charging = false;
            return true;
        }
        if (status <= 1u) {
            uint8_t max_lvl = ten_step ? 10u : 5u;
            if (level <= max_lvl) {
                res.ok = true;
                res.percent = static_cast<uint8_t>(std::min<unsigned>(100u, level * (ten_step ? 10u : 20u)));
                res.charging = (status == 1u);
                return true;
            }
        }
        return false;
    };

    // V1 协议（VID 04B4 / 04B5 DInput：八爪鱼 4 / 黑武士 4 Pro / 黑武士 3 / 八爪鱼 3 等）
    if (info.vid == 0x04B4 || info.vid == 0x04B5) {
        std::array<uint8_t, 12> tx{};
        tx[0] = 0x05;
        tx[1] = 0xEC;
        std::vector<uint8_t> rx;
        for (int attempt = 0; attempt < 3; ++attempt) {
            dev.flush_input(16);
            if (!dev.write(tx, 120)) continue;
            for (int r = 0; r < 14; ++r) {
                if (dev.read(rx, 45) < 16) break;
                if (rx[0] == 0x04 && rx[15] == 0xEC) {
                    if (const char* m = flydigi_model_name(rx[3])) {
                        res.device_name = m;
                    }
                    char ser[12]{};
                    std::snprintf(ser, sizeof(ser), "%02x%02x%02x%02x", rx[5], rx[6], rx[7], rx[8]);
                    if (std::strcmp(ser, "00000000") != 0 && std::strcmp(ser, "ffffffff") != 0) {
                        res.hardware_id = ser;
                    }
                    if (decode_flydigi_batt(rx[11], false)) {
                        if (verbose) {
                            std::printf("[Flydigi-V1] %04X:%04X devID=%u (%s) ser=%s -> %u%% chg=%d\n",
                                        info.vid, info.pid, rx[3], res.device_name.c_str(),
                                        res.hardware_id.c_str(), *res.percent, res.charging ? 1 : 0);
                        }
                        return res;
                    }
                }
            }
        }
        return res;
    }

    // V2 协议（VID 37D7 / XInput 045E:028E FFA0：八爪鱼 5 / 黑武士 5 Pro / 冰原狼 4 / 八爪鱼 6）
    const std::array<std::pair<uint8_t, uint8_t>, 3> variants = {{
        {(info.pid == 0x2501) ? static_cast<uint8_t>(0x03) : static_cast<uint8_t>(0x00),
         (info.pid == 0x2501) ? static_cast<uint8_t>(0x03) : static_cast<uint8_t>(0x00)},
        {0x00, 0x03},
        {(info.pid == 0x2501) ? static_cast<uint8_t>(0x00) : static_cast<uint8_t>(0x03),
         (info.pid == 0x2501) ? static_cast<uint8_t>(0x00) : static_cast<uint8_t>(0x03)},
    }};
    std::vector<uint8_t> rx;
    for (auto [rid, p5] : variants) {
        std::array<uint8_t, 32> tx{};
        tx[0] = rid;
        tx[1] = 0x5A;
        tx[2] = 0xA5;
        tx[3] = 0x01;
        tx[4] = 0x02;
        tx[5] = p5;

        dev.flush_input(60); // 充分排空高回报率输入队列，避免应答被淹没
        if (!dev.write(tx, 120)) continue;
        for (int r = 0; r < 24; ++r) {
            if (dev.read(rx, 45) < 13) break;
            size_t off = 0;
            if (rx.size() >= 14 && rx[0] != 0x5A && rx[1] == 0x5A && rx[2] == 0xA5) off = 1;
            else if (rx[0] != 0x5A || rx[1] != 0xA5) continue;
            if (rx[off + 2] != 0x01) continue;

            // XInput 模式回复的型号字节会前移 1 字节到 off+4
            size_t id_pos = (rx[off + 5] == 0 && rx[off + 4] != 0) ? 4u : 5u;
            if (rx.size() <= off + id_pos + 6) continue;
            uint8_t dev_id = rx[off + id_pos];
            if (dev_id == 0) continue;
            if (const char* m = flydigi_model_name(dev_id)) {
                res.device_name = m;
            }
            const bool is_apex6 = (info.pid == 0x2502 || dev_id == 149 || dev_id == 150 || dev_id == 152);
            if (decode_flydigi_batt(rx[off + id_pos + 6], is_apex6)) {
                if (verbose) {
                    std::printf("[Flydigi-V2] %04X:%04X devID=%u (%s) -> %u%% chg=%d\n",
                                info.vid, info.pid, dev_id, res.device_name.c_str(),
                                *res.percent, res.charging ? 1 : 0);
                }
                return res;
            }
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 21. 迈从 / C-Media 55 65 无线耳机引擎（S9 Pro / V9 Pro / V9 Turbo / X9 / FIFINE HT6 等）
//     修复 status==0x04 满电分支、放宽包长 22..64B、严禁触碰 10D6 / 3837:6008
// ---------------------------------------------------------------------------
ProtocolQueryResult run_cmedia_headset(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    if (info.vid == 0x10D6 || (info.vid == 0x3837 && info.pid == 0x6008)) return res;

    auto len_ok = [](uint16_t in_l, uint16_t out_l) {
        return in_l >= 22 && in_l <= 64 && out_l >= 22 && out_l <= 64;
    };

    auto siblings = HidDevice::enumerate(info.vid, info.pid);
    std::vector<std::wstring> paths;
    auto push_unique = [&](const std::wstring& p) {
        if (std::find(paths.begin(), paths.end(), p) == paths.end()) paths.push_back(p);
    };
    if (info.usage_page == 0xFF90 && len_ok(info.input_report_len, info.output_report_len)) push_unique(info.path);
    for (const auto& s : siblings) {
        if (!info.container_id.empty() && !s.container_id.empty() && s.container_id != info.container_id) continue;
        if (s.usage_page == 0xFF90 && len_ok(s.input_report_len, s.output_report_len)) push_unique(s.path);
    }
    if (len_ok(info.input_report_len, info.output_report_len)) push_unique(info.path);
    for (const auto& s : siblings) {
        if (!info.container_id.empty() && !s.container_id.empty() && s.container_id != info.container_id) continue;
        if (s.usage_page >= 0xFF00 && len_ok(s.input_report_len, s.output_report_len)) push_unique(s.path);
    }

    std::array<uint8_t, 64> tx{};
    tx[0] = 0x55;
    tx[1] = 0x65;
    tx[2] = 0x01;

    const bool allow_status0_chg = (info.vid == 0x291D && info.pid == 0x385D);
    std::vector<uint8_t> rx;
    for (const auto& p : paths) {
        HidDevice dev;
        if (!dev.open(p, true)) continue;
        if (!len_ok(dev.input_report_len(), dev.output_report_len())) continue;

        for (int attempt = 0; attempt < 2; ++attempt) {
            dev.flush_input(8);
            if (!dev.write(tx, 150)) break;

            DWORD deadline = GetTickCount() + 900u;
            while (GetTickCount() < deadline) {
                DWORD rem = deadline - GetTickCount();
                if (dev.read(rx, std::min<DWORD>(260u, rem)) < 2) continue;

                if (rx[0] == 0x55 && rx[1] == 0x0A) return res;
                if (rx.size() >= 4 && rx[0] == 0x55 && rx[1] == 0x65) {
                    const uint8_t level = rx[2];
                    const uint8_t status = rx[3];
                    if (status == 0x1A) return res;
                    if (level <= 100 &&
                        (level >= 1 || status == 0x02 || status == 0x03 || status == 0x04)) {
                        res.ok = true;
                        res.percent = (status == 0x04 && level == 0) ? 100u : level;
                        res.charging = (status == 0x03) || (allow_status0_chg && status == 0x00);
                        if (verbose) {
                            std::printf("[CMedia-Headset] %04X:%04X -> %u%% status=0x%02X chg=%d\n",
                                        info.vid, info.pid, *res.percent, status, res.charging ? 1 : 0);
                        }
                        return res;
                    }
                }
            }
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 22. 漫步者 HECATE 无线耳机引擎（G5 Max / G3 Max / G2 Max / V3/V5 Max / GX03/GX05 TWS）
//     校验 Report ID (0xD0/0xE0) 绝不误写 LED 集合(0xED/0xEE)；修复 f[5]==0 关机误判与 G5 Max bit7 充电
// ---------------------------------------------------------------------------
struct HecateWokenEntry {
    uint16_t pid = 0;
    std::wstring path;
};

bool hecate_mark_first_wake(uint16_t pid, const std::wstring& path) {
    static WinMutex mtx;
    static std::vector<HecateWokenEntry> woken;
    WinLockGuard lk(mtx);
    for (const auto& e : woken) {
        if (e.pid == pid && e.path == path) return false;
    }
    if (woken.size() > 64) woken.erase(woken.begin());
    woken.push_back(HecateWokenEntry{pid, path});
    return true;
}

uint8_t hecate_detect_device_rid(HANDLE h) {
    PHIDP_PREPARSED_DATA pp = nullptr;
    if (!HidD_GetPreparsedData(h, &pp) || !pp) return 0;
    HIDP_CAPS caps{};
    bool has_d0 = false, has_e0 = false, has_led = false;
    if (HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS) {
        auto scan_id = [&](uint8_t rid) {
            if (rid == 0xD0) has_d0 = true;
            else if (rid == 0xE0) has_e0 = true;
            else if (rid == 0xED || rid == 0xEE) has_led = true;
        };
        if (caps.NumberOutputValueCaps > 0) {
            std::vector<HIDP_VALUE_CAPS> vc(caps.NumberOutputValueCaps);
            USHORT n = caps.NumberOutputValueCaps;
            if (HidP_GetValueCaps(HidP_Output, vc.data(), &n, pp) == HIDP_STATUS_SUCCESS) {
                for (USHORT i = 0; i < n; ++i) scan_id(vc[i].ReportID);
            }
        }
        if (caps.NumberOutputButtonCaps > 0) {
            std::vector<HIDP_BUTTON_CAPS> bc(caps.NumberOutputButtonCaps);
            USHORT n = caps.NumberOutputButtonCaps;
            if (HidP_GetButtonCaps(HidP_Output, bc.data(), &n, pp) == HIDP_STATUS_SUCCESS) {
                for (USHORT i = 0; i < n; ++i) scan_id(bc[i].ReportID);
            }
        }
    }
    HidD_FreePreparsedData(pp);
    if (has_d0) return 0xD0;
    if (has_e0) return 0xE0;
    if (has_led) return 0xFF; // LED 集合：严禁写入！
    return 0;
}

ProtocolQueryResult run_hecate_headset(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    const bool is_wired_pid =
        (info.pid == 0xA211 || info.pid == 0xA21F || info.pid == 0xA225 || info.pid == 0xA229 ||
         info.pid == 0xA22A || info.pid == 0xA22C || info.pid == 0xA232 || info.pid == 0xA234 ||
         info.pid == 0xA23E || info.pid == 0xA249 || info.pid == 0xA238);
    const bool is_g5_max = (info.pid == 0xA00B);
    const bool is_tws    = (info.pid == 0xA217 || info.pid == 0xA221);
    const uint8_t preferred_rid = is_wired_pid ? 0xE0u : 0xD0u;

    auto siblings = HidDevice::enumerate(info.vid, info.pid);
    struct HecateCand { std::wstring path; uint8_t rid; };
    std::vector<HecateCand> cands;
    auto push_cand = [&](const HidDeviceInfo& s) {
        if (s.usage_page != 0xFF02 || s.usage != 0x0002 ||
            s.input_report_len != 64 || s.output_report_len != 64) return;
        for (const auto& c : cands) if (c.path == s.path) return;
        HidDevice probe;
        uint8_t detected = 0;
        if (probe.open_features_only(s.path)) {
            detected = hecate_detect_device_rid(probe.native_handle());
        }
        if (detected == 0xFF) return; // 跳过 LED 集合
        if (is_g5_max && detected != 0xD0) return; // G5 Max 必须精确匹配 0xD0 集合
        cands.push_back({s.path, detected ? detected : preferred_rid});
    };
    push_cand(info);
    for (const auto& s : siblings) {
        if (!info.container_id.empty() && !s.container_id.empty() && s.container_id != info.container_id) continue;
        push_cand(s);
    }
    if (cands.empty()) return res;

    bool saw_offline = false;
    auto parse_hecate = [&](const std::vector<uint8_t>& f, uint8_t rid) -> bool {
        if (f.size() < 7 || f[0] != rid || f[1] != 0x35 || f[2] != 0xBB) return false;
        uint8_t plen = f[3];
        uint8_t cmd  = f[4];
        if (plen < 2) return false;

        if (is_g5_max && cmd == 0x00) {
            uint8_t conn = f[5] & 0x03u;
            if (conn == 0) { saw_offline = true; return false; }
            size_t bi = (conn & 1u) ? 6u : 7u;
            if (bi >= f.size()) return false;
            uint8_t pct = f[bi] & 0x7Fu;
            if (pct > 100) return false;
            res.ok = true;
            res.percent = pct;
            res.charging = (f[bi] & 0x80u) != 0;
            return true;
        }
        if (is_tws && (cmd == 0x00 || cmd == 0x01) && f.size() >= 8 && plen >= 3) {
            uint8_t mask = f[5];
            bool a = (mask & 0x01u) != 0, b = (mask & 0x02u) != 0;
            if (!a && !b) { saw_offline = true; return false; }
            int pa = -1, pb = -1; bool ca = false, cb = false;
            if (a && (f[6] & 0x7Fu) <= 100) { pa = f[6] & 0x7Fu; ca = (f[6] & 0x80u) != 0; }
            if (b && (f[7] & 0x7Fu) <= 100) { pb = f[7] & 0x7Fu; cb = (f[7] & 0x80u) != 0; }
            if (pa < 0 && pb < 0) return false;
            res.ok = true;
            res.percent = static_cast<uint8_t>((pa >= 0 && pb >= 0) ? std::min(pa, pb) : (pa >= 0 ? pa : pb));
            res.charging = (ca || cb) && (*res.percent < 100);
            return true;
        }
        if (cmd == 0x00 && plen >= 3) {
            if (rid == 0xD0 && f[5] != 0x01) { saw_offline = true; return false; }
            uint8_t pct = f[6];
            if (pct > 100) return false;
            uint8_t chg = (plen >= 4 && f.size() >= 8) ? f[7] : 0u;
            res.ok = true;
            res.percent = pct;
            res.charging = (chg == 1);
            return true;
        }
        if (cmd == 0x01 && plen >= 3) {
            uint8_t pct = f[5];
            uint8_t chg = f[6];
            if (pct > 100) return false;
            res.ok = true;
            res.percent = pct;
            res.charging = (chg == 1);
            return true;
        }
        return false;
    };

    auto ask_cands = [&](uint8_t b1, uint8_t b2, uint8_t b3, uint8_t b4, bool has_b4, DWORD wait_ms) -> bool {
        std::vector<uint8_t> rx;
        for (const auto& c : cands) {
            HidDevice dev;
            if (!dev.open(c.path, true)) continue;
            std::vector<uint8_t> req = has_b4
                ? std::vector<uint8_t>{c.rid, b1, b2, b3, b4}
                : std::vector<uint8_t>{c.rid, b1, b2, b3};
            dev.flush_input(8);
            if (!dev.write(req, 150)) continue;
            DWORD deadline = GetTickCount() + wait_ms;
            while (GetTickCount() < deadline && !saw_offline) {
                DWORD rem = deadline - GetTickCount();
                if (dev.read(rx, std::min<DWORD>(200u, rem)) < 7) continue;
                if (parse_hecate(rx, c.rid)) return true;
            }
            if (saw_offline) return false;
        }
        return false;
    };

    if (ask_cands(0x35, 0xBB, 0x01, 0, false, 550)) {
        if (verbose) std::printf("[HECATE] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
        return res;
    }
    if (saw_offline) return res;

    // 仅对无线 0xD0 通道在本次插拔周期内执行一次唤醒序列，严禁每轮重复发 ED 01
    if (cands.front().rid == 0xD0 && hecate_mark_first_wake(info.pid, cands.front().path)) {
        auto send_wake_all = [&](std::span<const uint8_t> pkt) {
            for (const auto& c : cands) {
                HidDevice dev;
                if (dev.open(c.path, true)) dev.write(pkt, 120);
            }
            Sleep(30);
        };
        const uint8_t w1[2] = {0xED, 0x01};
        send_wake_all(w1);
        if (ask_cands(0x35, 0xBB, 0x01, 0, false, 450) || saw_offline) return res;

        const uint8_t w2[4] = {0xED, 0x35, 0xBB, 0x01};
        send_wake_all(w2);
        if (ask_cands(0x35, 0xBB, 0x01, 0x02, true, 450) || saw_offline) return res;

        ask_cands(0x35, 0xBB, 0x02, 0x06, true, 550);
    }

    return res;
}

} // namespace

ProtocolQueryResult query_protocol_rule(const DeviceProtocolRule& rule,
                                        const HidDeviceInfo& info,
                                        bool verbose,
                                        bool require_compx_checksum) {
    if (rule.engine == "rawm" || rule.engine == "builtin_rawm") return run_rawm_esb(info, verbose);
    if (rule.engine == "hid_std_batt")        return run_hid_std_batt(info, verbose);
    if (rule.engine == "hid_passive")         return engines_ext::run_hid_passive(rule, info, verbose);
    if (rule.engine == "hidpp20")             return run_hidpp20(info, verbose);
    if (rule.engine == "logitech_centurion")  return engines_ext::run_logitech_centurion(info, verbose);
    if (rule.engine == "razer")               return run_razer_90(info, verbose);
    if (rule.engine == "razer_headset")       return run_razer_headset(info, verbose);
    if (rule.engine == "gamesir_24g")         return run_gamesir_24g(info, verbose);
    if (rule.engine == "betop_24g")           return run_betop_24g(info, verbose);
    if (rule.engine == "flydigi_24g")         return run_flydigi_24g(info, verbose);
    if (rule.engine == "cmedia_headset")      return run_cmedia_headset(info, verbose);
    if (rule.engine == "hecate_headset")      return run_hecate_headset(info, verbose);
    if (rule.engine == "sony_pad")            return run_sony_pad(info, verbose);
    if (rule.engine == "sony_inzone")         return run_sony_inzone(info, verbose);
    if (rule.engine == "mchose_v3")           return run_mchose_v3(info, verbose);
    if (rule.engine == "mchose_legacy")       return run_mchose_legacy(info, verbose);
    if (rule.engine == "bytech_mouse")        return run_bytech_mouse(info, verbose);
    if (rule.engine == "bytech_8k")           return run_bytech_8k(info, verbose);
    if (rule.engine == "rapoo_24g")           return run_rapoo_24g(info, verbose);
    if (rule.engine == "leadjoy_zhiwan")      return run_leadjoy_zhiwan(info, verbose);
    if (rule.engine == "asus_rog")            return run_asus_rog(rule, info, verbose);
    if (rule.engine == "steelseries_mouse")   return run_steelseries_mouse(info, verbose);
    if (rule.engine == "steelseries_headset") return run_steelseries_headset(info, verbose);
    if (rule.engine == "hyperx_headset")      return run_hyperx_headset(info, verbose);
    if (rule.engine == "corsair_headset")     return run_corsair_headset(info, verbose);
    if (rule.engine == "switch_pro")          return run_switch_pro(info, verbose);
    if (rule.engine == "beken_passive")       return engines_ext::run_beken_passive(info, verbose);
    if (rule.engine == "airoha_race")         return engines_ext::run_airoha_race(info, verbose);
    if (rule.engine == "compx_split")         return engines_ext::run_compx_split(info, verbose);
    if (rule.engine == "eightbitdo")          return engines_ext::run_eightbitdo(info, verbose);
    if (rule.engine == "bigbigwon_a5")        return engines_ext::run_bigbigwon_a5(info, verbose);
    if (rule.engine == "nordic_a1")           return engines_ext::run_nordic_a1(info, verbose);
    if (rule.engine == "pmo_rdr")             return engines_ext::run_pmo_rdr(info, verbose);
    if (rule.engine == "atk_bitmouse")        return engines_ext::run_atk_bitmouse(info, verbose);
    if (rule.engine == "atk_holtek")          return engines_ext::run_atk_holtek(info, verbose);
    if (rule.engine == "jbl_quantum")         return engines_ext::run_jbl_quantum(info, verbose);
    if (rule.engine == "jabra_gnp")           return engines_ext::run_jabra_gnp(info, verbose);
    if (rule.engine == "sxs_w910")            return engines_ext::run_sxs_w910(info, verbose);
    if (rule.engine == "finalmouse_ulx")      return engines_tier3::run_finalmouse_ulx(info, verbose);
    if (rule.engine == "zowie_dw")            return engines_tier3::run_zowie_dw(info, verbose);
    if (rule.engine == "delux_m800")          return engines_tier3::run_delux_m800(info, verbose);
    if (rule.engine == "a4tech_bloody")       return engines_tier3::run_a4tech_bloody(info, verbose);
    if (rule.engine == "sinowealth_05")       return engines_tier3::run_sinowealth_05(info, verbose);
    if (rule.engine == "sony_pulse_3d")       return engines_tier3::run_sony_pulse_3d(info, verbose);
    if (rule.engine == "ps_link")             return engines_tier3::run_ps_link(info, verbose);
    if (rule.engine == "alienware_aw920h")    return engines_tier3::run_alienware_aw920h(info, verbose);
    if (rule.engine == "epos_h3pro")          return engines_tier3::run_epos_h3pro(info, verbose);
    if (rule.engine == "poly_bt600")          return engines_tier3::run_poly_bt600(info, verbose);
    if (rule.engine == "roccat_syn")          return engines_tier3::run_roccat_syn(info, verbose);
    if (rule.engine == "edifier_halo")        return engines_tier3::run_edifier_halo(info, verbose);
    if (rule.engine == "logitech_g735")       return engines_tier3::run_logitech_g735(info, verbose);
    if (rule.engine == "apple_magic_hid")     return engines_tier3::run_apple_magic_hid(info, verbose);
    if (rule.engine == "legion_go_hid")       return engines_tier3::run_legion_go_hid(info, verbose);
    if (rule.engine == "glorious_i2_passive") return engines_tier3::run_glorious_i2_passive(info, verbose);
    if (rule.engine == "razer_pa_headset")    return engines_tier3::run_razer_pa_headset(info, verbose);
    return run_hid_query_or_feature(rule, info, verbose, require_compx_checksum);
}

#ifdef BL_BUILD_SETUP
bool has_standard_hid_battery_cap(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    PHIDP_PREPARSED_DATA preparsed = nullptr;
    bool ok = false;
    if (HidD_GetPreparsedData(h, &preparsed) && preparsed) {
        StdBattCapTarget target{};
        ok = find_std_batt_target(preparsed, target);
        HidD_FreePreparsedData(preparsed);
    }
    CloseHandle(h);
    return ok;
}

HidReportFingerprint inspect_hid_report_fingerprint(const std::wstring& path) {
    HidReportFingerprint fp;
    HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return fp;

    PHIDP_PREPARSED_DATA preparsed = nullptr;
    if (HidD_GetPreparsedData(h, &preparsed) && preparsed) {
        HIDP_CAPS caps{};
        if (HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS) {
            fp.valid = true;
            StdBattCapTarget target{};
            fp.has_std_battery = find_std_batt_target(preparsed, target);

            auto collect_ids = [&](HIDP_REPORT_TYPE rtype, USHORT vcnt, USHORT bcnt, std::vector<uint8_t>& dst) {
                auto add_unique = [&](uint8_t id) {
                    if (std::find(dst.begin(), dst.end(), id) == dst.end()) dst.push_back(id);
                };
                if (vcnt > 0) {
                    std::vector<HIDP_VALUE_CAPS> vcaps(vcnt);
                    USHORT n = vcnt;
                    if (HidP_GetValueCaps(rtype, vcaps.data(), &n, preparsed) == HIDP_STATUS_SUCCESS) {
                        for (USHORT i = 0; i < n; ++i) add_unique(vcaps[i].ReportID);
                    }
                }
                if (bcnt > 0) {
                    std::vector<HIDP_BUTTON_CAPS> bcaps(bcnt);
                    USHORT n = bcnt;
                    if (HidP_GetButtonCaps(rtype, bcaps.data(), &n, preparsed) == HIDP_STATUS_SUCCESS) {
                        for (USHORT i = 0; i < n; ++i) add_unique(bcaps[i].ReportID);
                    }
                }
                std::sort(dst.begin(), dst.end());
            };

            collect_ids(HidP_Input, caps.NumberInputValueCaps, caps.NumberInputButtonCaps, fp.input_report_ids);
            collect_ids(HidP_Output, caps.NumberOutputValueCaps, caps.NumberOutputButtonCaps, fp.output_report_ids);
            collect_ids(HidP_Feature, caps.NumberFeatureValueCaps, caps.NumberFeatureButtonCaps, fp.feature_report_ids);
        }
        HidD_FreePreparsedData(preparsed);
    }
    CloseHandle(h);
    return fp;
}

std::vector<uint8_t> passive_read_hid_sample(const std::wstring& path, uint32_t timeout_ms) {
    std::vector<uint8_t> sample;
    HidDevice dev;
    if (!dev.open(path, /*read_write=*/false)) return sample;
    std::vector<uint8_t> buf;
    size_t n = dev.read(buf, timeout_ms);
    if (n > 0) {
        size_t take = std::min<size_t>(n, 16);
        sample.assign(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(take));
    }
    return sample;
}

AutoProbeMatch auto_probe_unlisted_hid(const HidDeviceInfo& info, bool verbose, bool deep_probe) {
    AutoProbeMatch out;

    // 硬件安全红线：绝不对以下敏感/非外设设备执行任何自动试探或写入
    if (info.usage_page == 0x0059 || info.usage_page == 0x000D) return out; // LampArray / 数位板
    if (info.vid == 0x2F4C || info.vid == 0x10D6) return out;               // 主板 RGB / Actions ADFU
    if (info.vid == 0x046D && info.pid >= 0x0800 && info.pid <= 0x09FF) return out; // 罗技摄像头
    if (info.vid == 0x3837 && info.pid == 0x6008) return out;               // 迈从 V9 底座
    if (info.vid == 0x4131 && info.pid == 0x8008) return out;               // LeadJoy 待机态
    if (info.vid == 0x3554 && info.pid == 0xFA09) return out;               // KZZI / iLovbee 共用高危 PID
    {
        std::string p = wide_to_utf8(info.product);
        for (char& c : p) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (p.find("boot") != std::string::npos || p.find("dfu") != std::string::npos ||
            p.find("updater") != std::string::npos || p.find("firmware") != std::string::npos ||
            p.find("upgrade") != std::string::npos || p.find("aura led") != std::string::npos ||
            p.find("rgb controller") != std::string::npos) {
            return out;
        }
    }

    auto make_base_rule = [&](const char* engine, DeviceKind default_kind) {
        DeviceProtocolRule r;
        char id_buf[48]{};
        std::snprintf(id_buf, sizeof(id_buf), "auto_probe:%04x:%04x", info.vid, info.pid);
        r.id = id_buf;
        r.name = info.product.empty() ? "Wireless 2.4G Device" : wide_to_utf8(info.product);
        r.kind = infer_device_kind(info, default_kind);
        r.vid = info.vid;
        r.pid = info.pid;
        r.usage_page = info.usage_page;
        r.usage = info.usage;
        r.engine = engine;
        return r;
    };

    auto accept_live = [&](const DeviceProtocolRule& rule, const ProtocolQueryResult& qr,
                           const char* reason, bool strong) -> bool {
        if (!qr.ok) return false;
        if (!qr.charging && (!qr.percent.has_value() || *qr.percent == 0 || *qr.percent > 100)) {
            return false;
        }
        out.matched = true;
        out.strong_verified = strong;
        out.synthesized_rule = rule;
        out.live_result = qr;
        out.match_reason = reason;
        return true;
    };

    // 第 1 层（零写入只读）：标准 USB-IF HID Battery Strength 用量
    if (has_standard_hid_battery_cap(info.path)) {
        auto rule = make_base_rule("hid_std_batt", DeviceKind::Generic);
        auto qr = run_hid_std_batt(info, verbose);
        if (accept_live(rule, qr, "Standard HID Battery", true)) return out;
    }

    // 第 2 层仅针对厂商自定义通道（0xFF00+ 或反写 0x00FF），绝不向标准键盘/鼠标输入口写入查询报文
    // 同时严禁向 LiteEMF R20 待机态接收器 4131:8008 发送任何试探包
    if (!is_vendor_up_any_endian(info.usage_page) || (info.vid == 0x4131 && info.pid == 0x8008)) {
        return out;
    }

    const uint16_t in_len = info.input_report_len;
    const uint16_t out_len = info.output_report_len;
    const uint16_t feat_len = info.feature_report_len;

    // --- 2A. 默认强校验白名单（均具备严格校验和 / CRC / 两步特性握手，极低误判） ---

    // 2.1 CompX 方案（08 04 + 严格 17B 校验和 sum&0xFF==0x55）
    if (in_len == 17 && out_len == 17) {
        auto rule = make_base_rule("hid_query", DeviceKind::Mouse);
        rule.req_in_len = 17;
        rule.req_out_len = 17;
        rule.tx_bytes = {0x08, 0x04};
        rule.match_offset = 1;
        rule.match_value = 0x04;
        rule.bat_offset = 6;
        rule.bat_max = 100;
        rule.chg_offset = 7;
        rule.chg_mask = 0x01;
        rule.checksum = "compx";
        auto qr = run_hid_query_or_feature(rule, info, verbose, /*require_compx_checksum=*/true);
        if (accept_live(rule, qr, "CompX CRC-0x55", true)) return out;
    }

    // 2.2 罗技 HID++ 2.0 协议（两步特性索引握手，零误判）
    if ((in_len == 7 && out_len == 7) || (in_len >= 20 && out_len >= 20)) {
        auto rule = make_base_rule("hidpp20", DeviceKind::Mouse);
        auto qr = run_hidpp20(info, verbose);
        if (accept_live(rule, qr, "HID++ 2.0", true)) return out;
    }

    // 2.3 迈从 MCHOSE V3（64B + 0x4D 0x01 + XOR 校验）
    if (in_len == 64 && out_len == 64) {
        auto rule = make_base_rule("mchose_v3", DeviceKind::Mouse);
        auto qr = run_mchose_v3(info, verbose);
        if (accept_live(rule, qr, "MCHOSE V3 XOR", true)) return out;
    }

    // 2.4 雷蛇 90B Feature Report（XOR CRC + 0x02/0x07/0x80 回显）
    if (feat_len >= 90) {
        auto rule = make_base_rule("razer", DeviceKind::Mouse);
        auto qr = run_razer_90(info, verbose);
        if (accept_live(rule, qr, "Razer 90B CRC", true)) return out;
    }

    // 2.5 BY Tech / 原相公版鼠标（精确限定 UP=FF00 U=0001 Feat==64 + Report 0x03 非回显结构校验）
    if (info.usage_page == 0xFF00 && info.usage == 0x0001 && feat_len == 64) {
        auto rule = make_base_rule("bytech_mouse", DeviceKind::Mouse);
        auto qr = run_bytech_mouse(info, verbose);
        if (accept_live(rule, qr, "BY Tech Feature-03", true)) return out;
    }

    // 2.6 北盈 8K 键盘接收器（精确限定 UP=FF60 U=0061 In==20 Out==20 + 0x66 帧字节和校验）
    if (info.usage_page == 0xFF60 && info.usage == 0x0061 && in_len == 20 && out_len == 20) {
        auto rule = make_base_rule("bytech_8k", DeviceKind::Keyboard);
        auto qr = run_bytech_8k(info, verbose);
        if (accept_live(rule, qr, "Beiying 8K CRC", true)) return out;
    }

    // 2.7 CompX / 北盈 20B 键盘（精确限定 UP=FF02 U=0002 In==20 Out==20 + Report 0x13 sum8 校验）
    if (info.usage_page == 0xFF02 && info.usage == 0x0002 && in_len == 20 && out_len == 20) {
        auto rule = make_base_rule("mchose_legacy", DeviceKind::Keyboard);
        auto qr = run_mchose_legacy(info, verbose);
        if (accept_live(rule, qr, "Beiying 13-4A CRC", true)) return out;
    }

    // 2.8 C-Media / M HUB 无线耳机（精确限定 UP=FF90 U=0001 + cmedia_headset 专用引擎）
    if (info.usage_page == 0xFF90 && info.usage == 0x0001 && in_len >= 22 && in_len <= 64 && out_len >= 22 && out_len <= 64) {
        auto rule = make_base_rule("cmedia_headset", DeviceKind::Headset);
        auto qr = run_cmedia_headset(info, verbose);
        if (accept_live(rule, qr, "C-Media 55-65", true)) return out;
    }

    // 2.9 Akko / Telink EVision 鼠键（精确限定 UP=FF1C U=0092 + 04 ?? ?? 1A 多字节回显）
    if (info.usage_page == 0xFF1C && info.usage == 0x0092 && in_len >= 10 && out_len >= 8) {
        auto rule = make_base_rule("hid_query", DeviceKind::Mouse);
        rule.tx_bytes = {0x04, 0x00, 0x00, 0x1A, 0x06, 0x00, 0x00, 0x00};
        rule.match_offset = 0;
        rule.match_pattern = {0x04, -1, -1, 0x1A};
        rule.bat_offset = 8;
        rule.chg_offset = 9;
        rule.chg_mask = 0xFF;
        rule.chg_value = 0x01;
        auto qr = run_hid_query_or_feature(rule, info, verbose, false);
        if (accept_live(rule, qr, "EVision FF1C-1A", true)) return out;
    }

    // 2.10 永嘉微 YJX-CHIP 公版鼠标（迈从 G7/G3/A7e、钛度 TSG809 等：精确限定 UP=FF01 U=0010 65B + 55 30 -> AA 30）
    if (info.usage_page == 0xFF01 && info.usage == 0x0010 && in_len == 65 && out_len == 65) {
        auto rule = make_base_rule("hid_query", DeviceKind::Mouse);
        rule.tx_bytes = {0x00, 0x55, 0x30, 0xA5, 0x0B, 0x2E, 0x01, 0x01, 0x01};
        rule.match_offset = 0;
        rule.match_pattern = {0xAA, 0x30};
        rule.bat_offset = 8;
        rule.bat_min = 1;
        rule.bat_max = 100;
        rule.chg_offset = 9;
        rule.chg_mask = 0xFF;
        auto qr = run_hid_query_or_feature(rule, info, verbose, false);
        if (accept_live(rule, qr, "YJX-CHIP AA-30", true)) return out;
    }

    // --- 2B. 深度试探模式（仅显式传入 --deep-probe 时开启，含无 CRC 的弱回显跨 VID 协议族） ---
    if (!deep_probe) {
        return out;
    }

    // 2.10 迈从 / BY 旧版 20B 宽泛通道（含非 FF02:0002 接口）
    if ((in_len == 20 && out_len == 20) || feat_len == 20) {
        auto rule = make_base_rule("mchose_legacy", DeviceKind::Keyboard);
        auto qr = run_mchose_legacy(info, verbose);
        if (accept_live(rule, qr, "Beiying 13-4A [deep]", false)) return out;
    }

    // 2.6 华硕 ROG（64B+，12 01 / 12 07 双字节回显）
    if (in_len >= 64 && out_len >= 64) {
        auto rule = make_base_rule("asus_rog", DeviceKind::Keyboard);
        auto qr = run_asus_rog(rule, info, verbose);
        if (accept_live(rule, qr, "ASUS ROG 12-01/07 [deep]", false)) return out;
    }

    // 2.7 盖世小鸡 2.4G（64B+，0F F2 -> 38B+ Report ID 0x12）
    if (in_len >= 64 && out_len >= 64) {
        auto rule = make_base_rule("gamesir_24g", DeviceKind::Gamepad);
        auto qr = run_gamesir_24g(info, verbose);
        if (accept_live(rule, qr, "GameSir 2.4G [deep]", false)) return out;
    }

    // 2.8 北通 2.4G（32B+，UP=00FF/FF00，02 15 回显）
    if (in_len >= 32 && out_len >= 32 && (info.usage_page == 0x00FF || info.usage_page == 0xFF00)) {
        auto rule = make_base_rule("betop_24g", DeviceKind::Gamepad);
        auto qr = run_betop_24g(info, verbose);
        if (accept_live(rule, qr, "BETOP 02-15 [deep]", false)) return out;
    }

    // 2.9 极度未知 HyperX 无线耳机（32B+，21 BB 0B / 0C 02 多字节回显）
    if (in_len >= 32 && out_len >= 32) {
        auto rule = make_base_rule("hyperx_headset", DeviceKind::Headset);
        auto qr = run_hyperx_headset(info, verbose);
        if (accept_live(rule, qr, "HyperX Wireless [deep]", false)) return out;
    }

    return out;
}
#endif

} // namespace bl
