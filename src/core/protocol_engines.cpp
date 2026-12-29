#include "core/protocol_engines.hpp"

#include <algorithm>
#include <array>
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
    if (!dev.open(info.path, false)) {
        if (!dev.open(info.path, true)) return res;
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
            0,
            target.usage,
            &raw,
            preparsed,
            reinterpret_cast<PCHAR>(buf.data()),
            static_cast<ULONG>(buf.size()));
        if (st != HIDP_STATUS_SUCCESS) return false;

        int pct = -1;
        if (target.logical_max > target.logical_min) {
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
            if (HidP_GetUsages(target.rtype, 0x0085, 0, usages, &ulen, preparsed,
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
        for (int t = 0; t < 4; ++t) {
            if (dev.read(buf, 110) == 0) break;
            if (decode_report(buf)) break;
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
    HidDevice dev;
    if (!dev.open(info.path, true) &&
        !(rule.engine == "hid_feature" && dev.open(info.path, false))) {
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
        if (!tx.empty() && !dev.write(tx, 240)) return res;
        if (!rule.tx2_bytes.empty() && !two_step_charge) {
            if (rule.delay_ms > 0) Sleep(rule.delay_ms);
            std::vector<uint8_t> tx2 = rule.tx2_bytes;
            apply_tx_checksum(tx2);
            if (!dev.write(tx2, 240)) return res;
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
        if (!tx.empty() && resp[0] != tx[0]) return res;
        uint32_t sum = 0;
        for (size_t i = 0; i < 17; ++i) sum += resp[i];
        if ((sum & 0xFFu) != 0x55u) return res;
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
    if (rule.bat_min == 0 && rule.bat_max == 100) {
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

// 罗技 HID++ 2.0 通用协议（覆盖 Lightspeed / Bolt / Unifying 鼠标、键盘及 G 系列无线耳机）
ProtocolQueryResult run_hidpp20(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    const bool use_long = (dev.output_report_len() >= 20);
    const uint8_t rep_id = use_long ? 0x11 : 0x10;
    const size_t pkt_len = use_long ? 20 : 7;

    auto xfer = [&](uint8_t dev_idx, uint8_t feat_idx, uint8_t func_sw,
                    uint8_t p0, uint8_t p1, uint8_t p2, std::vector<uint8_t>& resp) -> bool {
        std::vector<uint8_t> pkt(pkt_len, 0);
        pkt[0] = rep_id;
        pkt[1] = dev_idx;
        pkt[2] = feat_idx;
        pkt[3] = func_sw;
        pkt[4] = p0;
        pkt[5] = p1;
        pkt[6] = p2;
        dev.flush_input(4);
        if (!dev.write(pkt, 180)) return false;
        for (int tries = 0; tries < 6; ++tries) {
            if (dev.read(resp, 120) < 7) break;
            if ((resp[0] == 0x10 || resp[0] == 0x11) && resp[1] == dev_idx) {
                if (resp[2] == 0x8F || resp[2] == 0xFF) return false; // HID++ error
                if (resp[2] == feat_idx && (resp[3] & 0xF0) == (func_sw & 0xF0)) return true;
            }
        }
        return false;
    };

    // 0. 罗技 G 系列无线耳机（G PRO/X/X2、G733、G535、G533、G633/G933/G935）固定 HID++ 电压查询
    if (info.vid == 0x046D && use_long) {
        uint8_t hc0 = 0, hc1 = 0;
        if (info.pid == 0x0AA7 || info.pid == 0x0AAA || info.pid == 0x0ABA ||
            info.pid == 0x0AFB || info.pid == 0x0AFC) {
            hc0 = 0x06; hc1 = 0x0D; // G PRO / PRO X / PRO X 2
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
            if (xfer(0xFF, hc0, hc1, 0x00, 0x00, 0x00, r) && r.size() >= 7) {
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
                        {3871, 100}, {3836, 90}, {3814, 80}, {3797, 70}, {3783, 60},
                        {3768, 50}, {3745, 40}, {3725, 30}, {3688, 20}, {3678, 10}, {3460, 0}
                    };
                    uint8_t pct = (info.pid == 0x0AFE)
                        ? mv_curve_to_percent(mv, kG733AfeCurve, std::size(kG733AfeCurve))
                        : ((info.pid == 0x0ABA)
                            ? mv_curve_to_percent(mv, kGProXCurve, std::size(kGProXCurve))
                            : mv_curve_to_percent(mv, kLogiStdCurve, std::size(kLogiStdCurve)));
                    res.ok = true;
                    res.percent = pct;
                    res.charging = (r[6] == 0x03);
                    if (verbose) std::printf("[HID++Headset] %04X:%04X %dmV -> %u%% chg=%d\n", info.vid, info.pid, mv, pct, res.charging ? 1 : 0);
                    return res;
                }
            }
            return res; // 已知耳机 PID 在耳机休眠/关机时直接返回离线，避免误走其他槽位
        }
    }

    // 尝试直连/Lightspeed 设备槽位 0xFF 以及接收器槽位 1..2
    const uint8_t slots[] = {0xFF, 0x01, 0x02};
    for (uint8_t slot : slots) {
        std::vector<uint8_t> r;
        // 1. 查 Unified Battery (Feature 0x1004)
        if (xfer(slot, 0x00, 0x0A, 0x10, 0x04, 0x00, r) && r[4] != 0) {
            uint8_t fidx = r[4];
            if (xfer(slot, fidx, 0x1A, 0x00, 0x00, 0x00, r) && r.size() >= 7 && r[4] <= 100) {
                res.ok = true;
                res.percent = r[4];
                // status (r[6]): 1=charging, 2=almost full, 3=full, 4=slow charge
                res.charging = (r[6] == 1 || r[6] == 2 || r[6] == 4);
                if (verbose) std::printf("[HID++2.0] UnifiedBattery slot=0x%02X -> %u%% chg=%d\n", slot, *res.percent, res.charging);
                return res;
            }
        }
        // 2. 查经典 Battery Status (Feature 0x1000)
        if (xfer(slot, 0x00, 0x0A, 0x10, 0x00, 0x00, r) && r[4] != 0) {
            uint8_t fidx = r[4];
            if (xfer(slot, fidx, 0x0A, 0x00, 0x00, 0x00, r) && r.size() >= 7 && r[4] <= 100) {
                res.ok = true;
                res.percent = r[4];
                res.charging = (r[6] == 1 || r[6] == 2 || r[6] == 4);
                if (verbose) std::printf("[HID++2.0] BatteryStatus slot=0x%02X -> %u%% chg=%d\n", slot, *res.percent, res.charging);
                return res;
            }
        }
    }
    return res;
}

// 雷蛇 90 字节无线协议（OpenRazer 规范：Feature Report 0x00, Class 0x07, Cmd 0x80/0x84）
ProtocolQueryResult run_razer_90(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    if (info.feature_report_len < 90) return res;

    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    auto razer_cmd = [&](uint8_t tx_id, uint8_t cmd_id, uint8_t& out_val) -> bool {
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

        if (!dev.set_feature(pkt)) return false;
        Sleep(35);
        std::vector<uint8_t> resp;
        if (!dev.get_feature(resp, 0x00) || resp.size() < 91) return false;
        if (resp[1] != 0x02 || resp[7] != 0x07 || resp[8] != cmd_id) return false; // 0x02 = success + echo class/cmd
        out_val = resp[10];
        return true;
    };

    const uint8_t tx_ids[] = {0x1F, 0x3F, 0xFF};
    for (uint8_t tx : tx_ids) {
        uint8_t raw_bat = 0;
        if (razer_cmd(tx, 0x80, raw_bat)) {
            int pct = static_cast<int>((static_cast<int>(raw_bat) * 100 + 127) / 255);
            pct = std::clamp(pct, 0, 100);
            uint8_t raw_chg = 0;
            bool chg = razer_cmd(tx, 0x84, raw_chg) && (raw_chg != 0);
            if (pct == 0 && !chg) continue; // 鼠标关机/休眠常回 0

            res.ok = true;
            res.percent = static_cast<uint8_t>(pct);
            res.charging = chg;
            if (verbose) std::printf("[Razer] %04X:%04X tx=0x%02X -> %u%% chg=%d\n", info.vid, info.pid, tx, *res.percent, chg);
            return res;
        }
    }
    return res;
}

// 盖世小鸡 2.4G 复合接收器（如 Cyclone 2 VID 3537: 发送 0F F2 心跳，读取 Report ID 0x12 字节 35/36）
ProtocolQueryResult run_gamesir_24g(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    dev.flush_input();
    std::array<uint8_t, 65> ka{};
    ka[0] = 0x00;
    ka[1] = 0x0F;
    ka[2] = 0xF2;
    dev.write(ka, 180);

    // 若报告本身带 Report ID 0x0F 也兼容发送一次
    std::array<uint8_t, 64> ka2{};
    ka2[0] = 0x0F;
    ka2[1] = 0xF2;
    dev.write(ka2, 180);

    std::vector<uint8_t> resp;
    for (int i = 0; i < 12; ++i) {
        size_t n = dev.read(resp, 100);
        if (n < 38) continue;
        // Input Report ID 0x12 (带/不带前导 0x00 兼容)
        size_t off = (resp[0] == 0x12) ? 0 : ((n >= 39 && resp[1] == 0x12) ? 1 : static_cast<size_t>(-1));
        if (off == static_cast<size_t>(-1)) continue;

        uint8_t chg_byte = resp[off + 35];
        uint8_t bat_byte = resp[off + 36];
        bool is_charging = (chg_byte != 0x00 && chg_byte != 0x02);

        res.ok = true;
        res.charging = is_charging;
        if (bat_byte <= 100) {
            res.percent = bat_byte;
        } else if (chg_byte == 0x02) {
            res.percent = 100;
            res.charging = false;
        } else if (bat_byte == 0xFF && is_charging) {
            // 仅报告正在充电无百分比 -> 触发前端旋转绿色圆弧动画
            res.percent = std::nullopt;
        }
        if (verbose) {
            std::printf("[GameSir24G] %04X:%04X -> chg_byte=0x%02X bat_byte=%u\n",
                        info.vid, info.pid, chg_byte, bat_byte);
        }
        return res;
    }
    return res;
}

// Sony DualShock 4 / DualSense（含切换为 DS4 模式的第三方 2.4G 手柄如易速马/盖世小鸡）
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
            // DualSense: USB Report 0x01 byte 53, BT Report 0x31 byte 54
            size_t idx = (resp[0] == 0x01 && n > 53) ? 53 : ((resp[0] == 0x31 && n > 54) ? 54 : 0);
            if (idx > 0) {
                uint8_t b = resp[idx];
                uint8_t level = b & 0x0F;      // 0..10
                uint8_t state = (b >> 4) & 0x0F; // 1=charging, 2=full
                res.ok = true;
                res.charging = (state == 1);
                res.percent = static_cast<uint8_t>(std::min(100, static_cast<int>(level) * 10 + 5));
                if (state == 2) { res.percent = 100; res.charging = false; }
                if (verbose) std::printf("[DualSense] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, *res.percent, res.charging);
                return res;
            }
        } else {
            // DualShock 4 (054C:05C4 / 09CC): USB Report 0x01 byte 30, BT Report 0x11 byte 32
            size_t idx = (resp[0] == 0x01 && n > 30) ? 30 : ((resp[0] == 0x11 && n > 32) ? 32 : 0);
            if (idx > 0) {
                uint8_t b = resp[idx];
                bool cable = (b & 0x10) != 0;
                uint8_t level = b & 0x0F; // USB: 0..10 (11=full), BT: 0..9
                int pct = cable ? std::min(100, static_cast<int>(level) * 10)
                                : std::min(100, static_cast<int>(level) * 10 + 5);
                res.ok = true;
                res.charging = cable && (level < 11);
                res.percent = static_cast<uint8_t>(pct);
                if (verbose) std::printf("[DS4] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, *res.percent, res.charging);
                return res;
            }
        }
    }
    return res;
}

// 迈从 MCHOSE V3 协议族（如 A7 V3 Pro 3837:1018，走 FF01:0001 64字节 Report ID 0x4D + XOR 校验）
ProtocolQueryResult run_mchose_v3(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) {
        if (verbose) std::printf("[MCHOSE-V3] open failed %04X:%04X (err=%lu)\n", info.vid, info.pid, GetLastError());
        return res;
    }

    auto make_v3_pkt = [](uint16_t cmd_le) {
        std::array<uint8_t, 64> pkt{};
        pkt[0] = 0x4D; // Report ID
        pkt[1] = 0x01; // Version
        pkt[2] = 0x01; // Flags: XOR checksum enabled
        pkt[3] = 0x00; // Payload length N = 0
        pkt[4] = static_cast<uint8_t>(cmd_le & 0xFF);
        pkt[5] = static_cast<uint8_t>((cmd_le >> 8) & 0xFF);
        pkt[6] = 0x00; // bizCode
        pkt[7] = 0x00; // seq
        uint8_t x = 0;
        for (size_t i = 2; i <= 7; ++i) x ^= pkt[i];
        pkt[8] = x;
        return pkt;
    };

    auto parse_v3_resp = [&](const std::vector<uint8_t>& resp) -> bool {
        if (resp.size() < 14 || resp[0] != 0x4D || resp[1] != 0x01) return false;
        uint8_t flags = resp[2];
        uint8_t plen  = resp[3];
        uint16_t cmd  = static_cast<uint16_t>(resp[4] | (static_cast<uint16_t>(resp[5]) << 8));

        if (verbose) {
            std::printf("[MCHOSE-V3 RX] cmd=0x%04X plen=%u:", cmd, plen);
            size_t lim = std::min<size_t>(resp.size(), 24);
            for (size_t i = 0; i < lim; ++i) std::printf(" %02X", resp[i]);
            std::printf("\n");
        }

        // 校验 XOR（flags == 0x01 且长度在帧内）
        if (flags == 0x01 && static_cast<size_t>(8 + plen) < resp.size()) {
            uint8_t x = 0;
            for (size_t i = 2; i < static_cast<size_t>(8 + plen); ++i) x ^= resp[i];
            if (x != resp[static_cast<size_t>(8 + plen)]) return false;
        }

        // 跳过 0x0900 DeviceInfo 帧（其 resp[8..9] 为 VID 37 38，并非电量帧）
        if (cmd == 0x0900 && resp[8] == 0x37 && resp[9] == 0x38) return false;

        // 电池状态帧（如 0x0600 推送/应答）：data[11] 为充电状态(0/1)，data[12] 为电量(0..100)
        if (plen >= 5 && resp[11] <= 0x02 && resp[12] <= 100) {
            if (resp[12] == 0 && resp[11] == 0) return false; // 未连接/未就绪空值
            res.ok = true;
            res.charging = (resp[11] != 0);
            res.percent = resp[12];
            if (verbose) {
                std::printf("[MCHOSE-V3] %04X:%04X -> %u%% chg=%d\n",
                            info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
            }
            return true;
        }
        return false;
    };

    // 优先尝试状态/电量查询指令（0x0600 与兼容变体），并兼容中断写读与 Feature Report 两种通道
    const uint16_t cmds[] = {0x0600, 0x0006, 0x0400, 0x0200};
    for (uint16_t cmd : cmds) {
        auto pkt = make_v3_pkt(cmd);
        dev.flush_input(4);
        if (dev.write(pkt, 200)) {
            std::vector<uint8_t> resp;
            for (int t = 0; t < 4; ++t) {
                if (dev.read(resp, 130) == 0) break;
                if (parse_v3_resp(resp)) return res;
            }
        }
        if (info.feature_report_len >= 64 && dev.set_feature(pkt)) {
            Sleep(25);
            std::vector<uint8_t> resp;
            if (dev.get_feature(resp, 0x4D) && parse_v3_resp(resp)) return res;
        }
    }
    return res;
}

// 华硕 ASUS ROG 无线键盘 / 鼠标协议（VID 0B05, FF00:0001, 65B）
// - 键盘查询: 00 12 01；鼠标查询: 00 12 07
// - ROG FALCHION (193E/193C/1B04): 精确电量在 off+10，充电位在 off+8（off+5 为 0..10 粗档位）
// - 其他 ROG 键盘/鼠标: 电量常在 off+5（0..100 或 0..4 档位），充电位在 off+8 或 off+4
ProtocolQueryResult run_asus_rog(const DeviceProtocolRule& rule, const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) {
        if (verbose) std::printf("[ASUS-ROG] open failed %04X:%04X (err=%lu)\n", info.vid, info.pid, GetLastError());
        return res;
    }

    const bool is_falchion = (info.pid == 0x193E || info.pid == 0x193C || info.pid == 0x1B04);
    std::vector<uint8_t> subcmds;
    if (rule.kind == DeviceKind::Mouse) {
        subcmds = {0x07, 0x01};
    } else {
        subcmds = {0x01, 0x07};
    }

    for (uint8_t sub : subcmds) {
        std::array<uint8_t, 65> pkt{};
        pkt[0] = 0x00; // Report ID
        pkt[1] = 0x12; // ROG status command
        pkt[2] = sub;  // 0x01 = keyboard, 0x07 = mouse

        dev.flush_input(4);
        if (!dev.write(pkt, 220)) continue;

        std::vector<uint8_t> resp;
        for (int t = 0; t < 5; ++t) {
            size_t n = dev.read(resp, 160);
            if (n < 12) continue;

            // 兼容带/不带前导 Report ID 0x00
            size_t off = (resp[0] == 0x12 && resp[1] == sub) ? 0
                       : ((resp[1] == 0x12 && resp[2] == sub) ? 1 : static_cast<size_t>(-1));
            if (off == static_cast<size_t>(-1)) continue;

            if (verbose) {
                std::printf("[ASUS-ROG RX] sub=0x%02X (off=%zu):", sub, off);
                size_t lim = std::min<size_t>(resp.size(), 18);
                for (size_t i = 0; i < lim; ++i) std::printf(" %02X", resp[i]);
                std::printf("\n");
            }

            if (is_falchion && off + 10 < n) {
                uint8_t exact = resp[off + 10];
                uint8_t coarse = resp[off + 5];
                uint8_t chg_b = resp[off + 8];
                int pct = -1;
                if (exact > 0 && exact <= 100) {
                    pct = exact;
                } else if (coarse <= 10) {
                    pct = static_cast<int>(coarse) * 10;
                }
                if (pct >= 0 && pct <= 100) {
                    res.ok = true;
                    res.percent = static_cast<uint8_t>(pct);
                    res.charging = (chg_b == 1);
                    if (verbose) {
                        std::printf("[ASUS-ROG] Falchion %04X:%04X -> %u%% chg=%d\n",
                                    info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
                    }
                    return res;
                }
            } else if (off + 8 < n) {
                uint8_t b5 = resp[off + 5];
                uint8_t chg_b = (sub == 0x07) ? resp[off + 4] : resp[off + 8];
                int pct = -1;
                if (b5 > 0 && b5 <= 100) {
                    pct = (b5 <= 4 && sub == 0x07) ? (static_cast<int>(b5) * 25) : static_cast<int>(b5);
                }
                if (pct > 0 && pct <= 100) {
                    res.ok = true;
                    res.percent = static_cast<uint8_t>(pct);
                    res.charging = (chg_b == 1);
                    if (verbose) {
                        std::printf("[ASUS-ROG] %04X:%04X -> %u%% chg=%d\n",
                                    info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
                    }
                    return res;
                }
            }
        }
    }
    return res;
}

// CompX / 北盈 20 字节 Report 0x13 键盘协议（狼蛛 F87/F99 Pro、灵豹 K98、迈从 G75/K87/G98/G87 V2、VGN、RK 等）
// 每帧均带严格低 8 位校验和 f[19] == sum(f[0..18]) & 0xFF：
// - 打开会话: 13 05 01 ... 19
// - 电量查询: 13 4A 01 ... 5E / 13 4A 00 ... 5D -> 应答 13 4A 01 00 02 <pct> <flags>
// - 主动推送: 13 0A 01 00 04 05 <pct> <flags>（13 0A 01 00 04 02 00 = 休眠/关机）
ProtocolQueryResult run_mchose_legacy(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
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

    bool saw_offline = false;
    auto parse = [&](const std::vector<uint8_t>& r) -> bool {
        if (r.size() < 20) return false;
        size_t off = (r[0] == 0x13) ? 0
                   : ((r.size() >= 21 && r[1] == 0x13) ? 1 : static_cast<size_t>(-1));
        if (off == static_cast<size_t>(-1) || off + 20 > r.size()) return false;
        uint32_t s = 0;
        for (size_t i = 0; i < 19; ++i) s += r[off + i];
        if (static_cast<uint8_t>(s & 0xFFu) != r[off + 19]) return false;

        uint8_t level = 0;
        uint8_t flags = 0;
        bool valid_batt = false;
        if ((r[off + 1] & 0x7Fu) == 0x4A && r[off + 2] == 0x01 && r[off + 3] == 0x00 && r[off + 4] == 0x02) {
            level = r[off + 5];
            flags = r[off + 6];
            valid_batt = true;
        } else if (r[off + 1] == 0x0A && r[off + 2] == 0x01 && r[off + 4] == 0x04 && r[off + 5] == 0x05) {
            level = r[off + 6];
            flags = r[off + 7];
            valid_batt = true;
        } else if (r[off + 1] == 0x0A && r[off + 2] == 0x01 && r[off + 4] == 0x04 && r[off + 5] == 0x02 && r[off + 6] == 0x00) {
            saw_offline = true;
            return false;
        }
        if (!valid_batt || level == 0 || level > 100) return false;

        res.ok = true;
        res.percent = level;
        res.charging = ((flags & 0xF0u) != 0 && (flags & 0x0Fu) == 0);
        if (verbose) std::printf("[Beiying-13] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, level, res.charging ? 1 : 0);
        return true;
    };

    const auto f_sess = make_frame(0x05, 0x01);
    const auto f_q1   = make_frame(0x4A, 0x01);
    const auto f_q0   = make_frame(0x4A, 0x00);

    dev.flush_input(4);
    dev.write(f_sess, 150);
    if (dev.write(f_q1, 180)) {
        std::vector<uint8_t> r;
        for (int t = 0; t < 5 && !saw_offline; ++t) {
            if (dev.read(r, 120) == 0) break;
            if (parse(r)) return res;
        }
    }
    if (!saw_offline && dev.write(f_q0, 180)) {
        std::vector<uint8_t> r;
        for (int t = 0; t < 4 && !saw_offline; ++t) {
            if (dev.read(r, 120) == 0) break;
            if (parse(r)) return res;
        }
    }
    if (!saw_offline && info.feature_report_len >= 20 && dev.set_feature(f_q1)) {
        Sleep(25);
        std::vector<uint8_t> r;
        if (dev.get_feature(r, 0x13) && parse(r)) return res;
    }
    return res;
}

// 赛睿 SteelSeries 无线鼠标（Aerox 3/5/9, Rival 3 Wireless, Prime Wireless; rivalcfg 0xD2 / 0x92）
ProtocolQueryResult run_steelseries_mouse(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    const uint8_t cmds[] = {0xD2, 0x92};
    for (uint8_t cmd : cmds) {
        std::array<uint8_t, 65> pkt{};
        pkt[0] = 0x00;
        pkt[1] = cmd;
        dev.flush_input(4);
        if (!dev.write(pkt, 180)) continue;

        std::vector<uint8_t> r;
        for (int t = 0; t < 4; ++t) {
            if (dev.read(r, 140) < 3) break;
            size_t off = (r[0] == cmd) ? 0 : ((r[1] == cmd) ? 1 : static_cast<size_t>(-1));
            if (off == static_cast<size_t>(-1) || off + 1 >= r.size()) continue;
            uint8_t b = r[off + 1];
            bool chg = (b & 0x80) != 0;
            uint8_t raw = b & 0x7F;
            if (raw == 0) continue; // 鼠标关机/未连接
            int pct = (raw <= 21) ? std::clamp((static_cast<int>(raw) - 1) * 5, 0, 100)
                                  : std::clamp(static_cast<int>(raw), 0, 100);
            res.ok = true;
            res.percent = static_cast<uint8_t>(pct);
            res.charging = chg;
            if (verbose) std::printf("[SteelSeries-Mouse] %04X:%04X cmd=0x%02X -> %u%% chg=%d\n", info.vid, info.pid, cmd, *res.percent, chg);
            return res;
        }
    }
    return res;
}

// 赛睿 SteelSeries 无线耳机（Arctis 7/7+/9 / Nova 3P/5/7/Pro Wireless）
ProtocolQueryResult run_steelseries_headset(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    // 1. Arctis 9 (12C2 / 12C4): 00 20 -> AA 01 .. <raw 0x64..0x9A> <chg>
    if (info.pid == 0x12C2 || info.pid == 0x12C4) {
        std::array<uint8_t, 65> pkt{};
        pkt[0] = 0x00; pkt[1] = 0x20;
        dev.flush_input(4);
        if (dev.write(pkt, 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 4; ++t) {
                size_t n = dev.read(r, 150);
                if (n < 5) break;
                size_t off = (r[0] == 0xAA) ? 0 : ((n >= 6 && r[1] == 0xAA) ? 1 : static_cast<size_t>(-1));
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

    // 2. Nova Pro Wireless (12E0 / 12E5 / 225D): 06 B0 -> 06 B0 .. [6]=0..8, [15]=01 off / 02 chg
    if (info.pid == 0x12E0 || info.pid == 0x12E5 || info.pid == 0x225D) {
        std::array<uint8_t, 64> pkt{};
        pkt[0] = 0x06; pkt[1] = 0xB0;
        dev.flush_input(4);
        if (dev.write(pkt, 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 4; ++t) {
                size_t n = dev.read(r, 150);
                if (n < 16) break;
                size_t off = (r[0] == 0x06 && r[1] == 0xB0) ? 0
                           : ((n >= 17 && r[1] == 0x06 && r[2] == 0xB0) ? 1 : static_cast<size_t>(-1));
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

    const bool is_nova_3p_5 = (info.pid == 0x2269 || info.pid == 0x226D || info.pid == 0x2232 ||
                               info.pid == 0x2253 || info.pid == 0x2255 || info.pid == 0x2264);
    const bool is_nova_discrete = (info.pid == 0x2202 || info.pid == 0x2206 || info.pid == 0x220A ||
                                   info.pid == 0x223A || info.pid == 0x227A || info.pid == 0x22A4 ||
                                   info.pid == 0x220E || info.pid == 0x2212 || info.pid == 0x2216 || info.pid == 0x2236);

    // 3. Nova 3P / Nova 5 / Nova 7 / Arctis 7+ (00 B0) 与 Arctis 7 (06 18)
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
                size_t off = (r[0] == 0xB0) ? 0 : ((r[1] == 0xB0) ? 1 : static_cast<size_t>(-1));
                if (off == static_cast<size_t>(-1) || off + 4 >= n) continue;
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
                uint8_t conn = r[off + 1];
                uint8_t raw  = r[off + 2];
                uint8_t chg  = r[off + 3];
                if (conn == 0x01 || conn == 0x02 || (conn == 0 && raw == 0)) return res;
                int pct = (is_nova_discrete && raw <= 4)
                    ? (static_cast<int>(raw) * 25)
                    : (raw <= 4 ? (static_cast<int>(raw) * 25) : (raw <= 100 ? static_cast<int>(raw) : -1));
                if (pct >= 0 && (pct > 0 || chg == 1 || chg == 2)) {
                    res.ok = true;
                    res.percent = static_cast<uint8_t>(pct);
                    res.charging = (chg == 1 || chg == 2 || chg == 3);
                    if (verbose) std::printf("[SteelSeries-Nova] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
                    return res;
                }
            } else if (b1 == 0x18) {
                size_t off = (r[0] == 0x06 && r[1] == 0x18) ? 0
                           : ((r[1] == 0x06 && r[2] == 0x18) ? 1 : static_cast<size_t>(-1));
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

// 极度未知 HyperX 无线耳机（Cloud II Core / Cloud III / Cloud II / Cloud Alpha / Flight）
ProtocolQueryResult run_hyperx_headset(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    // 1. Cloud II Core Wireless (03F0:0995/0795/069F) & Cloud III Wireless (03F0:05B7/0C9D/0FCC)
    //    UP=0xFF13 62B/52B: 发送 [66 89] 读电量（byte 4；休眠返回 66 89 00 00 00），[66 8A] 读充电状态
    if (info.usage_page == 0xFF13 && dev.output_report_len() >= 52) {
        std::array<uint8_t, 52> pkt{};
        pkt[0] = 0x66;
        pkt[1] = 0x89;
        dev.flush_input(4);
        if (dev.write(pkt, 200)) {
            std::vector<uint8_t> r;
            bool got_level = false;
            for (int t = 0; t < 6; ++t) {
                size_t n = dev.read(r, 160);
                if (n < 5) break;
                size_t off = (r[0] == 0x66 && r[1] == 0x89) ? 0
                           : ((n >= 6 && r[1] == 0x66 && r[2] == 0x89) ? 1 : static_cast<size_t>(-1));
                if (off == static_cast<size_t>(-1) || off + 4 >= n) continue;
                // 耳机休眠/关机时接收器会回 66 89 00 00 00（偶尔先吐一帧零包再吐真实值），跳过继续等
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
                if (dev.write(cpkt, 180)) {
                    for (int t = 0; t < 3; ++t) {
                        size_t n = dev.read(r, 140);
                        if (n < 3) break;
                        size_t off = (r[0] == 0x66 && (r[1] == 0x8A || r[1] == 0x0C)) ? 0
                                   : ((n >= 4 && r[1] == 0x66 && (r[2] == 0x8A || r[2] == 0x0C)) ? 1 : static_cast<size_t>(-1));
                        if (off != static_cast<size_t>(-1) && off + 2 < n) {
                            if (r[off + 2] == 1) { res.charging = true; break; }
                            if (r[off + 2] == 2) { res.charging = false; break; }
                        }
                    }
                }
                if (verbose) {
                    std::printf("[HyperX-6689] %04X:%04X -> %u%% chg=%d\n",
                                info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
                }
                return res;
            }
        }
    }

    // 2. Cloud II Wireless (03F0:0696 / 03F0:018B / 0951:1718): 06 FF BB 02 读电量(byte 7), 06 FF BB 03 读充电(byte 4)
    if (dev.output_report_len() >= 20) {
        std::array<uint8_t, 52> pkt{};
        pkt[0] = 0x06;
        pkt[1] = 0xFF;
        pkt[2] = 0xBB;
        pkt[3] = 0x02;
        dev.flush_input(4);
        if (dev.write(pkt, 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 4; ++t) {
                size_t n = dev.read(r, 180);
                if (n < 8) break;
                size_t off = (r[0] == 0x06 && r[1] == 0xFF && r[2] == 0xBB && r[3] == 0x02) ? 0
                           : ((n >= 9 && r[1] == 0x06 && r[2] == 0xFF && r[3] == 0xBB && r[4] == 0x02) ? 1 : static_cast<size_t>(-1));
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
                            size_t coff = (r[0] == 0x06 && r[1] == 0xFF && r[2] == 0xBB && r[3] == 0x03) ? 0
                                        : ((cn >= 6 && r[1] == 0x06 && r[2] == 0xFF && r[3] == 0xBB && r[4] == 0x03) ? 1 : static_cast<size_t>(-1));
                            if (coff != static_cast<size_t>(-1) && coff + 4 < cn) {
                                res.charging = (r[coff + 4] == 1);
                                break;
                            }
                        }
                    }
                    if (verbose) {
                        std::printf("[HyperX-Cloud2] %04X:%04X -> %u%% chg=%d\n",
                                    info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
                    }
                    return res;
                }
            }
        }
    }

    // 3. Cloud Alpha Wireless (21 BB 0B)
    {
        std::array<uint8_t, 32> pkt{};
        pkt[0] = 0x21;
        pkt[1] = 0xBB;
        pkt[2] = 0x0B;
        dev.flush_input(4);
        if (dev.write(pkt, 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 4; ++t) {
                size_t n = dev.read(r, 150);
                if (n < 5) break;
                size_t off = (r[0] == 0x21 && r[1] == 0xBB && r[2] == 0x0B) ? 0
                           : ((n >= 6 && r[1] == 0x21 && r[2] == 0xBB && r[3] == 0x0B) ? 1 : static_cast<size_t>(-1));
                if (off != static_cast<size_t>(-1) && r[off + 3] > 0 && r[off + 3] <= 100) {
                    res.ok = true;
                    res.percent = r[off + 3];
                    res.charging = (off + 4 < n && r[off + 4] == 1);
                    if (verbose) std::printf("[HyperX-Alpha] %04X:%04X -> %u%%\n", info.vid, info.pid, *res.percent);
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

    // 6. Cloud III S Wireless (03F0:02CC/06BE, UP=01C0): 0C 02 03 01 00 06 / 48
    {
        std::array<uint8_t, 64> pkt{};
        pkt[0] = 0x0C; pkt[1] = 0x02; pkt[2] = 0x03; pkt[3] = 0x01; pkt[4] = 0x00; pkt[5] = 0x06;
        dev.flush_input(4);
        if (dev.write(pkt, 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 4; ++t) {
                size_t n = dev.read(r, 150);
                if (n < 9) break;
                size_t off = (r[0] == 0x0C && r[1] == 0x02 && r[5] == 0x06) ? 0
                           : ((n >= 10 && r[1] == 0x0C && r[2] == 0x02 && r[6] == 0x06) ? 1 : static_cast<size_t>(-1));
                if (off != static_cast<size_t>(-1)) {
                    if (r[off + 6] == 0 && r[off + 7] == 0 && r[off + 8] == 0) continue;
                    if (r[off + 6] > 100) return res;
                    res.ok = true;
                    res.percent = r[off + 6];
                    pkt[5] = 0x48;
                    if (dev.write(pkt, 160)) {
                        for (int k = 0; k < 3; ++k) {
                            size_t cn = dev.read(r, 140);
                            if (cn < 7) break;
                            size_t coff = (r[0] == 0x0C && r[5] == 0x48) ? 0
                                        : ((cn >= 8 && r[1] == 0x0C && r[6] == 0x48) ? 1 : static_cast<size_t>(-1));
                            if (coff != static_cast<size_t>(-1)) {
                                res.charging = (r[coff + 6] == 1);
                                break;
                            }
                        }
                    }
                    if (verbose) std::printf("[HyperX-Cloud3S] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
                    return res;
                }
            }
        }
    }
    return res;
}

// 海盗船 Corsair 无线耳机与 Slipstream（VOID / VOID v2 / HS70 / HS80 / Virtuoso / Dark Core / K65 PLUS）
ProtocolQueryResult run_corsair_headset(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    // 1. Corsair Bragi / Slipstream（UP=FF42, Report 0x02: 02 <target 09|08> 02 0F -> 01 <01|00> 02 00 <lo> <hi>）
    if (info.usage_page == 0xFF42) {
        const uint8_t targets[] = {0x09, 0x08};
        for (uint8_t tgt : targets) {
            std::array<uint8_t, 64> pkt{};
            pkt[0] = 0x02; pkt[1] = tgt; pkt[2] = 0x02; pkt[3] = 0x0F;
            dev.flush_input(4);
            if (dev.write(pkt, 180)) {
                std::vector<uint8_t> r;
                for (int t = 0; t < 4; ++t) {
                    size_t n = dev.read(r, 150);
                    if (n < 6) break;
                    if (r[0] == 0x01 && r[2] == 0x02) {
                        if (r[3] == 0x05) break; // 设备未连/休眠
                        if (r[3] == 0x00) {
                            uint16_t raw = static_cast<uint16_t>(r[4] | (static_cast<uint16_t>(r[5]) << 8));
                            if (raw >= 10 && raw <= 1000) {
                                res.ok = true;
                                res.percent = static_cast<uint8_t>(std::clamp((static_cast<int>(raw) + 5) / 10, 1, 100));
                                if (verbose) std::printf("[Corsair-Bragi] %04X:%04X -> %u%%\n", info.vid, info.pid, *res.percent);
                                return res;
                            }
                        }
                    }
                }
            }
            // OpenLinkHub Slipstream 65B 无报告号形式（00 <target> 02 0F）
            std::array<uint8_t, 65> opkt{};
            opkt[0] = 0x00; opkt[1] = tgt; opkt[2] = 0x02; opkt[3] = 0x0F;
            dev.flush_input(4);
            if (dev.write(opkt, 180)) {
                std::vector<uint8_t> r;
                for (int t = 0; t < 4; ++t) {
                    size_t n = dev.read(r, 150);
                    if (n < 5) break;
                    size_t off = (r[0] == 0x00 && n >= 6) ? 1 : 0;
                    if (r[off] == static_cast<uint8_t>(tgt - 0x08) && r[off + 1] == 0x02) {
                        if (r[off + 2] == 0x05) break;
                        if (r[off + 2] == 0x00 && off + 4 < n) {
                            uint16_t raw = static_cast<uint16_t>(r[off + 3] | (static_cast<uint16_t>(r[off + 4]) << 8));
                            if (raw >= 10 && raw <= 1000) {
                                res.ok = true;
                                res.percent = static_cast<uint8_t>(std::clamp((static_cast<int>(raw) + 5) / 10, 1, 100));
                                if (verbose) std::printf("[Corsair-OLH] %04X:%04X -> %u%%\n", info.vid, info.pid, *res.percent);
                                return res;
                            }
                        }
                    }
                }
            }
        }
    }

    // 2. Corsair VOID / HS70 系列（UP=FFC5/FF00, C9 64）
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
                size_t off = (r[0] == 0xC9 || r[0] == 0x64) ? 0
                           : ((r[1] == 0xC9 || r[1] == 0x64) ? 1 : static_cast<size_t>(-1));
                if (off != static_cast<size_t>(-1) && off + 4 < n) {
                    uint8_t state = r[off + 4];
                    if (state == 0) continue; // 关机/未连
                    uint8_t bat = r[off + 2] & 0x7F; // bit 7 为麦克风收起状态位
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
    }
    return res;
}

// Nintendo Switch Pro 手柄（057E:2009，含切换至 Switch 模式的易速马/盖世小鸡/八位堂 2.4G 手柄）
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
        // Input Report 0x30 (Full) 或 0x21 (Subcommand reply): byte 2 高四位含电量与充电位
        if (r[0] == 0x30 || r[0] == 0x21) {
            uint8_t hi = (r[2] >> 4) & 0x0F;
            bool chg = (hi & 0x01) != 0;
            uint8_t tier = hi & 0x0E; // 8=Full, 6=Med, 4=Low, 2=Crit, 0=Empty
            uint8_t pct = 5;
            if (tier >= 8) pct = 100;
            else if (tier >= 6) pct = 75;
            else if (tier >= 4) pct = 50;
            else if (tier >= 2) pct = 25;

            res.ok = true;
            res.percent = pct;
            res.charging = chg;
            if (verbose) std::printf("[SwitchPro] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, pct, chg);
            return res;
        }
    }
    return res;
}

// 北通 BETOP 无线手柄 2.4G 协议（鲲鹏 KP20/KP20D/KP20EB/KP40/KP40D/KP50/KP70 等，VID 20BC）
// Windows 下其厂商通道 UsagePage 常被字节序反写为 0x00FF（或标准 0xFF00），Usage 常为 0x0003
// 发送 02 15 00... 查询状态报告 -> 响应帧 byte[1]==0x15: byte[2]=电量(0..100), byte[4]&0x0F!=0 表示充电中
ProtocolQueryResult run_betop_24g(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    dev.flush_input(20);

    std::array<uint8_t, 64> pkt{};
    pkt[0] = 0x02; // report_id
    pkt[1] = 0x15; // header = (subcmd 0x1 << 4) | cmd 0x5
    if (!dev.write(pkt, 240)) {
        pkt[0] = 0x00;
        if (!dev.write(pkt, 240)) return res;
    }

    std::vector<uint8_t> r;
    for (int t = 0; t < 18; ++t) {
        size_t n = dev.read(r, 90);
        if (n < 5) break;
        if ((r[0] == 0x02 || r[0] == 0x00) && r[1] == 0x15 && r[2] <= 100 && !(r[2] == 0 && r[4] == 0)) {
            res.ok = true;
            res.percent = r[2];
            res.charging = (r[4] & 0x0F) != 0;
            if (verbose) {
                std::printf("[BETOP-2.4G] %04X:%04X -> %u%% chg=%d (raw=%02X %02X %02X %02X %02X)\n",
                            info.vid, info.pid, *res.percent, res.charging ? 1 : 0,
                            r[0], r[1], r[2], r[3], r[4]);
            }
            return res;
        }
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
// 17. 雷蛇无线耳机协议族（BlackShark V3/V2 HS/V2 Pro/V3 X、Kraken V4、Barracuda X、Nari）
// ---------------------------------------------------------------------------
ProtocolQueryResult run_razer_headset(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true) && !dev.open(info.path, false)) return res;

    // 1. AudioValkyrie / MediaTek（UP=FF14, 64B Report 0x02 + XOR byte 62）
    if (info.usage_page == 0xFF14) {
        auto make_rz = [](uint8_t cmd, uint8_t domain) {
            std::array<uint8_t, 64> p{};
            p[0] = 0x02; p[2] = 0x60; p[6] = 0x04; p[9] = domain; p[10] = cmd;
            uint8_t x = 0;
            for (size_t i = 0; i < 62; ++i) x ^= p[i];
            p[62] = x;
            return p;
        };
        const uint8_t domain = (info.pid == 0x056E || info.pid == 0x056B || info.pid == 0x0567) ? 0x00 : 0x80;
        dev.flush_input(4);
        if (dev.write(make_rz(0x21, domain), 180)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 5; ++t) {
                size_t n = dev.read(r, 150);
                if (n < 14) break;
                if (r[0] == 0x02 && (r[2] & 0xE0) == 0x60 &&
                    (r[9] == domain || r[9] == 0x80) && r[10] == 0x21 &&
                    (r[11] == 0x01 || r[11] == 0x02) && r[12] == 0x01) {
                    if (r[13] == 0 || r[13] > 100) return res;
                    res.ok = true;
                    res.percent = r[13];
                    if (dev.write(make_rz(0x2A, domain), 160)) {
                        for (int k = 0; k < 3; ++k) {
                            size_t cn = dev.read(r, 140);
                            if (cn < 14) break;
                            if (r[0] == 0x02 && (r[2] & 0xE0) == 0x60 && r[10] == 0x2A && r[12] == 0x01 && r[13] <= 1) {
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
            if (r[0] != 0xFF || r[1] != 0x0F || r[3] != 0xFE) continue;
            int mv = (static_cast<int>(r[12]) << 8) | static_cast<int>(r[13]);
            if (mv == 0) return res;
            if (mv < 2500 || mv > 4600) continue;
            bool nari = (info.pid == 0x051C || info.pid == 0x051E);
            res.ok = true;
            if (r[11] == 0x06 || (nari && r[9] == 0x06)) {
                res.percent = 100;
                res.charging = false;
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
//     UP=0xFF04, 64B Report 0x02，带 TID 回显与字节和校验
// ---------------------------------------------------------------------------
ProtocolQueryResult run_sony_inzone(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    static uint16_t tid_ctr = 0x4000;
    const uint16_t tid = tid_ctr++;
    std::array<uint8_t, 64> pkt{};
    constexpr uint8_t kHdr[] = {0x02, 0x0C, 0x01, 0x00, 0xFC, 0x08, 0x96, 0xC3, 0x41, 0x04, 0x01};
    std::memcpy(pkt.data(), kHdr, sizeof(kHdr));
    pkt[11] = static_cast<uint8_t>(tid & 0xFFu);
    pkt[12] = static_cast<uint8_t>((tid >> 8) & 0xFFu);
    uint32_t csum = 0;
    for (size_t i = 6; i < 13; ++i) csum += pkt[i];
    pkt[13] = static_cast<uint8_t>(csum & 0xFFu);

    dev.flush_input(4);
    if (!dev.write(pkt, 200)) return res;

    const bool is_buds = (info.pid == 0x0EC2);
    std::vector<uint8_t> r;
    for (int t = 0; t < 5; ++t) {
        size_t n = dev.read(r, 180);
        if (n < 16 || r[0] != 0x02 || r[9] != 0x04 || r[10] != 0x10) continue;
        if (r[11] != pkt[11] || r[12] != pkt[12]) continue;

        if (is_buds) {
            if (n < 20) continue;
            uint32_t rs = 0;
            for (size_t i = 5; i < 19; ++i) rs += r[i];
            if (static_cast<uint8_t>(rs & 0xFFu) != r[19]) continue;
            int min_bud = 101;
            if (r[14] <= 100) min_bud = std::min(min_bud, static_cast<int>(r[14]));
            if (r[16] <= 100) min_bud = std::min(min_bud, static_cast<int>(r[16]));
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
            if (r[14] == 0xFF || r[14] > 100) return res;
            res.ok = true;
            res.percent = r[14];
            res.charging = (r[13] != 0);
            if (verbose) std::printf("[Sony-INZONE] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
            return res;
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 19. 雷柏 Rapoo 2.4G 鼠标与键盘（VT9/VT7/VT3/VT3s/VT0/MT760/V700DIY，VID 24AE）
//     仅监听状态通道 UP=0xFF00 U=0x0002（及 187B 的 U=0x000E），严禁触碰 Feature 0x2B
// ---------------------------------------------------------------------------
ProtocolQueryResult run_rapoo_24g(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;

    auto parse_rapoo = [&](const std::vector<uint8_t>& f) -> bool {
        if (f.size() >= 7 && f[0] == 0xBB && f[1] == 0xB0) {
            if ((f[5] == 1 || f[5] == 2) && f[6] >= 1 && f[6] <= 100) {
                res.ok = true;
                res.percent = f[6];
                res.charging = (f[5] == 2);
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
            if ((f[1] & 0xF0u) > 0x20u || (f[1] & 0x0Fu) > 2u) return false;
            if (f.size() == 19 && (f[1] & 0x0Fu) == 0 && (f[18] & 0x80u) == 0) return false;
            const bool chg = ((f[7] & 0x02u) != 0);
            if ((f[8] >= 2 && f[8] <= 100) || (f[8] == 1 && chg)) {
                res.ok = true;
                res.percent = f[8];
                res.charging = chg;
                return true;
            }
        }
        return false;
    };

    // 枚举同 VID:PID 下的全部状态通道（部分雷柏接收器暴露 2 个 FF00:0002，鼠标可能只在其中一个推送）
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
        if (s.usage_page == 0xFF00 && s.usage == 0x000E && ctrl_path.empty()) {
            ctrl_path = s.path;
        }
        if (s.path != info.path && s.usage_page == info.usage_page && s.usage == info.usage) {
            try_add_listener(s.path);
        }
    }
    if (listeners.empty()) return res;

    // 非只听型号在控制通道 FF00:000E 发送轻量触发帧 06 A5 A3 促使鼠标立即推送一帧 Report 0x07
    const bool listen_only = (info.pid == 0x186A || info.pid == 0x1205 || info.pid == 0x1905 ||
                              info.pid == 0x1906 || info.pid == 0x187B || info.pid == 0x1870);
    auto send_unlock = [&]() {
        if (listen_only || ctrl_path.empty()) return;
        HidDevice ctrl;
        if (ctrl.open(ctrl_path, true)) {
            std::array<uint8_t, 33> unlock{};
            unlock[0] = 0x06;
            unlock[1] = 0xA5;
            unlock[2] = 0xA3;
            ctrl.write(unlock, 120);
        }
    };

    // 雷柏 VT3 Max / VT3s Max 等二代接收器在静止时推送周期可达数秒，拉长监听窗口至 ~2.8 秒并在中途重触发一次
    const DWORD start_tick = GetTickCount();
    const DWORD deadline = start_tick + 2800;
    DWORD next_poke = start_tick;
    const DWORD per_read_ms = (listeners.size() > 1) ? 160u : 280u;

    std::vector<uint8_t> f;
    while (GetTickCount() < deadline) {
        DWORD now = GetTickCount();
        if (now >= next_poke) {
            send_unlock();
            next_poke = now + 1100;
        }
        for (auto& d : listeners) {
            DWORD rem = (GetTickCount() < deadline) ? (deadline - GetTickCount()) : 0;
            if (rem == 0) break;
            if (d.read(f, std::min<DWORD>(per_read_ms, rem)) == 0) continue;
            if (parse_rapoo(f)) {
                if (verbose) {
                    std::printf("[Rapoo] %04X:%04X -> %u%% chg=%d\n",
                                info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
                }
                return res;
            }
        }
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
    if (rule.engine == "hidpp20")             return run_hidpp20(info, verbose);
    if (rule.engine == "razer")               return run_razer_90(info, verbose);
    if (rule.engine == "razer_headset")       return run_razer_headset(info, verbose);
    if (rule.engine == "gamesir_24g")         return run_gamesir_24g(info, verbose);
    if (rule.engine == "betop_24g")           return run_betop_24g(info, verbose);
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
    if (in_len >= 17 && out_len >= 17) {
        auto rule = make_base_rule("hid_query", DeviceKind::Mouse);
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

    // 2.8 C-Media / M HUB 无线耳机（精确限定 UP=FF90 U=0001 In==64 Out==64 + 55 65 双字节头 + 状态码 02/03/04）
    if (info.usage_page == 0xFF90 && info.usage == 0x0001 && in_len == 64 && out_len == 64) {
        auto rule = make_base_rule("hid_query", DeviceKind::Headset);
        rule.tx_bytes = {0x55, 0x65, 0x01};
        rule.match_offset = 0;
        rule.match_pattern = {0x55, 0x65};
        rule.bat_offset = 2;
        rule.online_offset = 3;
        rule.chg_offset = 3;
        rule.chg_mask = 0xFF;
        rule.chg_value = 0x03;
        for (int expected_st : {0x02, 0x03, 0x04}) {
            DeviceProtocolRule probe_rule = rule;
            probe_rule.online_value = expected_st;
            auto qr = run_hid_query_or_feature(probe_rule, info, verbose, false);
            if (accept_live(rule, qr, "C-Media 55-65", true)) return out;
        }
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
