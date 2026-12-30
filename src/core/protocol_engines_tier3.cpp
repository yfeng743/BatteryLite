#include "core/protocol_engines_tier3.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

namespace bl::engines_tier3 {

namespace {

uint8_t mv_curve_pct(int mv, const std::pair<int, int>* pts, size_t n) {
    if (n == 0) return 0;
    if (mv >= pts[0].first) return static_cast<uint8_t>(pts[0].second);
    if (mv <= pts[n - 1].first) return static_cast<uint8_t>(pts[n - 1].second);
    for (size_t i = 0; i + 1 < n; ++i) {
        int hi_mv = pts[i].first, hi_p = pts[i].second;
        int lo_mv = pts[i + 1].first, lo_p = pts[i + 1].second;
        if (mv >= lo_mv && mv <= hi_mv && hi_mv > lo_mv) {
            double t = static_cast<double>(mv - lo_mv) / static_cast<double>(hi_mv - lo_mv);
            int p = static_cast<int>(std::lround(lo_p + t * (hi_p - lo_p)));
            return static_cast<uint8_t>(std::clamp(p, 0, 100));
        }
    }
    return 0;
}

uint16_t crc16_xmodem(const uint8_t* data, size_t len) {
    uint16_t crc = 0;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint16_t>(data[i]) << 8;
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x8000u) ? static_cast<uint16_t>((crc << 1) ^ 0x1021u)
                                  : static_cast<uint16_t>(crc << 1);
        }
    }
    return crc;
}

uint8_t epos_crc8(const uint8_t* data, size_t len) {
    uint8_t crc = 0xFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x80u) ? static_cast<uint8_t>((crc << 1) ^ 0x07u)
                                : static_cast<uint8_t>(crc << 1);
        }
    }
    return crc;
}

uint8_t sum8_range(const uint8_t* data, size_t from, size_t to) {
    uint32_t s = 0;
    for (size_t i = from; i < to; ++i) s += data[i];
    return static_cast<uint8_t>(s & 0xFFu);
}

bool contains_ci_w(const std::wstring& hay, const wchar_t* needle) {
    if (!needle || !*needle) return true;
    std::wstring h = hay;
    std::wstring n(needle);
    for (auto& c : h) c = static_cast<wchar_t>(towlower(c));
    for (auto& c : n) c = static_cast<wchar_t>(towlower(c));
    return h.find(n) != std::wstring::npos;
}

} // namespace

// ---------------------------------------------------------------------------
// 1. Finalmouse ULX (361D:0100) / Starlight X (361D:0300/0301)
// ---------------------------------------------------------------------------
ProtocolQueryResult run_finalmouse_ulx(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    const bool is_ulx = (info.pid == 0x0100);
    const uint8_t out_rid = is_ulx ? 0x04 : 0x01;
    const uint8_t in_rid  = is_ulx ? 0x05 : 0x02;
    const uint8_t first_cmd = is_ulx ? 21 : 57;

    HidDevice dev;
    if (!dev.open(info.path, true)) return res;
    dev.flush_input(4);

    size_t olen = dev.output_report_len();
    if (olen < 4 || olen > 64) olen = 64;

    auto send_cmd = [&](uint8_t cmd) -> bool {
        std::vector<uint8_t> pkt(olen, 0);
        pkt[0] = out_rid;
        pkt[1] = 2;
        pkt[2] = static_cast<uint8_t>(0x80u | cmd);
        pkt[3] = 0;
        return dev.write(pkt, 180);
    };

    if (!send_cmd(first_cmd)) return res;
    Sleep(25);
    send_cmd(96);

    static constexpr std::pair<int, int> kCurve[] = {
        {4380, 100}, {4170, 90}, {3880, 50}, {3740, 25}, {3660, 15}, {3620, 10}, {3000, 0}
    };

    int pct = -1;
    int mv = 0;
    int chg = -1;
    int link = -1;
    std::vector<uint8_t> r;
    DWORD dl = GetTickCount() + 900u;
    while (GetTickCount() < dl) {
        size_t n = dev.read(r, std::min<DWORD>(dl - GetTickCount(), 140u));
        if (n < 5 || r[0] != in_rid) continue;
        uint8_t code = r[2] & 0x7Fu;
        if (code == 36 && n >= 4) {
            link = r[3];
        } else if (code == 37 && n >= 4) {
            chg = r[3];
        } else if (code == 38 && n >= 6) {
            if (r[3] <= 100) pct = r[3];
            int v = static_cast<int>(r[4]) | (static_cast<int>(r[5]) << 8);
            if (v >= 2800 && v <= 4600) mv = v;
        } else if (code == 5 && n >= 5) {
            int v = static_cast<int>(r[3]) | (static_cast<int>(r[4]) << 8);
            if (v >= 2800 && v <= 4600) mv = v;
        }
        if ((pct >= 0 || mv > 0) && (chg >= 0 || link == 0)) break;
    }

    if (link == 0 && pct <= 0 && mv == 0) return res;
    if (pct < 0 && mv > 0) pct = mv_curve_pct(mv, kCurve, std::size(kCurve));
    if (pct >= 0 && pct <= 100) {
        res.ok = true;
        res.percent = static_cast<uint8_t>(pct);
        res.charging = (chg == 1) && (pct < 100);
        if (verbose) {
            std::printf("[Finalmouse] %04X:%04X -> %u%% mv=%d chg=%d\n",
                        info.vid, info.pid, *res.percent, mv, res.charging ? 1 : 0);
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 2. BenQ ZOWIE DW / U2 (04A5:800A/8008) & EC-CW (04A5:8005/8006)
//    安全红线：只允许发送电量查询命令，严禁发送其他控制命令
// ---------------------------------------------------------------------------
ProtocolQueryResult run_zowie_dw(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    static constexpr std::pair<int, int> kZowieCurve[] = {
        {4200, 100}, {4000, 75}, {3890, 50}, {3760, 25}, {3680, 10}, {3500, 0}
    };

    // A. EC-CW (8005/8006): FF00+ 65B，仅发 00 A5 03
    if (info.pid == 0x8005 || info.pid == 0x8006) {
        HidDevice dev;
        if (!dev.open(info.path, true)) return res;
        dev.flush_input(4);
        size_t olen = dev.output_report_len();
        if (olen < 3 || olen > 65) olen = 65;
        std::vector<uint8_t> pkt(olen, 0);
        pkt[0] = 0x00; pkt[1] = 0xA5; pkt[2] = 0x03;
        if (!dev.write(pkt, 180)) return res;
        std::vector<uint8_t> r;
        for (int i = 0; i < 6; ++i) {
            size_t n = dev.read(r, 200);
            if (n < 4) break;
            size_t off = (r[0] == 0x00 && n >= 4) ? 1u : 0u;
            int mv = static_cast<int>(r[off]) | (static_cast<int>(r[off + 1]) << 8);
            uint8_t raw_pct = (off + 2 < n) ? r[off + 2] : 0;
            if (mv == 0 && raw_pct == 0) return res;
            if (raw_pct >= 1 && raw_pct <= 100) {
                res.ok = true;
                res.percent = raw_pct;
                res.charging = (mv >= 4250 && raw_pct < 100);
                return res;
            }
            if (mv >= 3000 && mv <= 4500) {
                res.ok = true;
                res.percent = mv_curve_pct(mv, kZowieCurve, std::size(kZowieCurve));
                res.charging = (mv >= 4250 && *res.percent < 100);
                return res;
            }
        }
        return res;
    }

    // B. DW / U2 (800A/8008): 必须先以只读打开 FF04 (16B In)，再打开 FF03 (16B Out) 发 08 B4 15
    auto siblings = HidDevice::enumerate(info.vid, info.pid);
    std::wstring path_in, path_out;
    for (const auto& s : siblings) {
        if (s.usage_page == 0xFF04 && s.input_report_len >= 5 && path_in.empty()) path_in = s.path;
        if (s.usage_page == 0xFF03 && s.output_report_len >= 3 && path_out.empty()) path_out = s.path;
    }
    if (path_in.empty() || path_out.empty()) return res;

    HidDevice in_dev, out_dev;
    if (!in_dev.open(path_in, false)) return res;
    if (!out_dev.open(path_out, true)) return res;
    in_dev.flush_input(4);

    size_t olen = out_dev.output_report_len();
    if (olen < 3 || olen > 64) olen = 16;
    std::vector<uint8_t> pkt(olen, 0);
    pkt[0] = 0x08; pkt[1] = 0xB4; pkt[2] = 0x15;
    if (!out_dev.write(pkt, 180)) return res;

    std::vector<uint8_t> r;
    DWORD dl = GetTickCount() + 900u;
    while (GetTickCount() < dl) {
        size_t n = in_dev.read(r, std::min<DWORD>(dl - GetTickCount(), 180u));
        if (n < 5) continue;
        if (r[0] != 0x09 || r[3] != 0x00 || r[4] != 0xC8) continue;
        if (r[1] == 0xE6) continue;
        int mv = ((static_cast<int>(r[1]) << 8) | static_cast<int>(r[2])) * 10;
        if (mv == 0) return res; // 离线
        if (mv >= 3000 && mv <= 4600) {
            res.ok = true;
            res.percent = mv_curve_pct(mv, kZowieCurve, std::size(kZowieCurve));
            res.charging = (mv >= 4250 && *res.percent < 100);
            if (verbose) {
                std::printf("[ZOWIE-DW] %04X:%04X -> %u%% (%dmV)\n", info.vid, info.pid, *res.percent, mv);
            }
            return res;
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 3. Delux M800 Ultra / Pro (248A:5B2F/5B2E) FF00:0001 Feature 0x0C
// ---------------------------------------------------------------------------
ProtocolQueryResult run_delux_m800(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    if (info.feature_report_len < 20) return res;
    HidDevice dev;
    if (!dev.open_features_only(info.path) && !dev.open(info.path, true)) return res;

    static std::atomic<uint8_t> seq{0};
    size_t flen = dev.feature_report_len();
    if (flen < 33 || flen > 65) flen = std::max<size_t>(33, flen);
    std::vector<uint8_t> req(flen, 0);
    req[0] = 0x0C;
    req[1] = 0x01;
    req[2] = 0x20;
    req[3] = 0x00;
    req[4] = ++seq;
    if (!dev.set_feature(req)) return res;

    std::vector<uint8_t> r;
    for (int t = 0; t < 3; ++t) {
        Sleep(25);
        if (!dev.get_feature(r, 0x0C) || r.size() < 20) continue;
        if (r[0] != 0x0C || r[2] != 0x20 || r[3] != 0x00) continue;
        uint8_t pct = r[18];
        uint8_t st = r[19];
        if (st == 2) {
            res.ok = true; res.percent = 100; res.charging = false;
        } else if (st == 1) {
            // 充电时部分固件报假 100%
            res.ok = true;
            res.charging = true;
            if (pct >= 1 && pct < 100) res.percent = pct;
            else res.percent = 99;
        } else if (pct >= 1 && pct <= 100) {
            res.ok = true; res.percent = pct; res.charging = false;
        }
        if (res.ok && verbose) {
            std::printf("[Delux-M800] %04X:%04X -> %u%% st=%u\n",
                        info.vid, info.pid, res.percent.value_or(0), st);
        }
        return res;
    }
    return res;
}

// ---------------------------------------------------------------------------
// 4. A4Tech Bloody (1956:*) FF02 Feature -> FF01 Input 06 56 PP CB
// ---------------------------------------------------------------------------
ProtocolQueryResult run_a4tech_bloody(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    auto siblings = HidDevice::enumerate(info.vid, info.pid);
    std::wstring path_cmd, path_in;
    for (const auto& s : siblings) {
        if (s.usage_page == 0xFF02 && s.usage == 0x0001 && s.feature_report_len == 9 && path_cmd.empty()) {
            path_cmd = s.path;
        }
        if (s.usage_page == 0xFF01 && s.usage == 0x0001 && s.input_report_len >= 4 && path_in.empty()) {
            path_in = s.path;
        }
    }
    if (path_cmd.empty() || path_in.empty()) return res;

    HidDevice in_dev, cmd_dev;
    if (!in_dev.open(path_in, false)) return res;
    if (!cmd_dev.open_features_only(path_cmd) && !cmd_dev.open(path_cmd, true)) return res;
    in_dev.flush_input(4);

    static constexpr uint8_t kReq1[9] = {0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7F};
    static constexpr uint8_t kReq2[9] = {0x00, 0x80, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80};
    std::vector<uint8_t> r;
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (!cmd_dev.set_feature(kReq1) || !cmd_dev.set_feature(kReq2)) return res;
        DWORD dl = GetTickCount() + 700u;
        while (GetTickCount() < dl) {
            size_t n = in_dev.read(r, std::min<DWORD>(dl - GetTickCount(), 180u));
            if (n < 4 || r[0] != 0x06 || r[1] != 0x56) continue;
            if (r[2] == 0xFF) return res; // 无链路
            if (r[2] >= 1 && r[2] <= 100) {
                res.ok = true;
                res.percent = r[2];
                res.charging = (r[3] == 1 && r[2] < 100);
                if (verbose) {
                    std::printf("[Bloody] %04X:%04X -> %u%% chg=%d\n",
                                info.vid, info.pid, r[2], res.charging ? 1 : 0);
                }
                return res;
            }
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 5. SinoWealth 公版 2.4G 鼠标接收器 (258A:002F) Feature 0x05 (8B, in=0, out=0)
// ---------------------------------------------------------------------------
ProtocolQueryResult run_sinowealth_05(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    if (info.feature_report_len != 8 || info.input_report_len != 0 || info.output_report_len != 0) {
        return res;
    }
    HidDevice dev;
    if (!dev.open_features_only(info.path)) return res;

    auto ask = [&](uint8_t cmd, std::vector<uint8_t>& out) -> bool {
        uint8_t req[8] = {0x05, cmd, 0, 0, 0, 0, 0, 0};
        if (!dev.set_feature(req)) return false;
        Sleep(100);
        return dev.get_feature(out, 0x05);
    };

    std::vector<uint8_t> r;
    if (!ask(0x80, r) || r.size() < 3 || r[0] != 0x05 || r[1] != 0x80 || r[2] != 0x01) {
        return res; // 离线或非该接收器
    }
    if (!ask(0x90, r) || r.size() < 4 || r[0] != 0x05 || r[1] != 0x90 || r[2] != 0x11 || r[3] > 100) {
        return res;
    }
    res.ok = true;
    res.percent = r[3];
    res.charging = false;
    if (verbose) std::printf("[SinoWealth-05] %04X:%04X -> %u%%\n", info.vid, info.pid, r[3]);
    return res;
}

// ---------------------------------------------------------------------------
// 6. Sony PULSE 3D / Gold / Platinum (054C:0D5E, 12BA:0035/0050) 零写入 0xB0
// ---------------------------------------------------------------------------
ProtocolQueryResult run_sony_pulse_3d(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    auto parse_b0 = [&](const std::vector<uint8_t>& r) -> bool {
        if (r.size() < 5 || r[0] != 0xB0) return false;
        if ((r[4] & 0x08u) == 0) return false; // 耳机未连接
        if (r[3] == 0x80) {
            res.ok = true; res.charging = true; res.percent = 99;
            return true;
        }
        if (r[3] <= 100) {
            res.ok = true; res.percent = r[3]; res.charging = false;
            return true;
        }
        return false;
    };

    HidDevice dev;
    if (dev.open_features_only(info.path)) {
        std::vector<uint8_t> r;
        if (dev.get_input_report(r, 0xB0) && parse_b0(r)) {
            if (verbose) std::printf("[Sony-Pulse3D] GetInput -> %u%% chg=%d\n", res.percent.value_or(0), res.charging ? 1 : 0);
            return res;
        }
    }
    HidDevice rdev;
    if (!rdev.open(info.path, false)) return res;
    std::vector<uint8_t> r;
    DWORD dl = GetTickCount() + 600u;
    while (GetTickCount() < dl) {
        size_t n = rdev.read(r, std::min<DWORD>(dl - GetTickCount(), 180u));
        if (n >= 5 && parse_b0(r)) {
            if (verbose) std::printf("[Sony-Pulse3D] Passive -> %u%% chg=%d\n", res.percent.value_or(0), res.charging ? 1 : 0);
            return res;
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 7. PlayStation Link / PULSE Explore (054C:0ECC) 零写入 GetFeature 0x82 / 0xB0
// ---------------------------------------------------------------------------
ProtocolQueryResult run_ps_link(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    if (info.feature_report_len < 64) return res;
    HidDevice dev;
    if (!dev.open_features_only(info.path)) return res;

    std::vector<uint8_t> r;
    if (!dev.get_feature(r, 0x82) || r.size() < 2 || r[1] == 0) return res; // 未连接

    if (!dev.get_feature(r, 0xB0) || r.size() < 56) return res;
    uint8_t raw = r[55];
    uint8_t n_lo = raw & 0x0Fu;
    uint8_t n_hi = (raw >> 4) & 0x0Fu;
    int pct = -1;
    if (n_lo > 0 && n_hi > 0) {
        pct = static_cast<int>(std::min(n_lo, n_hi)) * 100 / 15;
    } else if (n_lo > 0) {
        pct = static_cast<int>(n_lo) * 100 / 15;
    } else if (n_hi > 0) {
        pct = static_cast<int>(n_hi) * 100 / 15;
    }
    if (pct >= 0 && pct <= 100) {
        res.ok = true;
        res.percent = static_cast<uint8_t>(pct);
        res.charging = false;
        if (verbose) std::printf("[PS-Link] %04X:%04X -> %u%%\n", info.vid, info.pid, *res.percent);
    }
    return res;
}

// ---------------------------------------------------------------------------
// 8. Alienware AW920H (413C:A515) FF13:0001 62B Output 0x06 -> Input 0x07 XOR
// ---------------------------------------------------------------------------
ProtocolQueryResult run_alienware_aw920h(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    if (info.input_report_len != 62 || info.output_report_len != 62) return res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    auto parse_aw = [&](const std::vector<uint8_t>& r) -> bool {
        if (r.size() < 14 || r[0] != 0x07 || r[1] != 0xC0 || r[2] != 0x0A || r[3] != 0x09) return false;
        uint8_t x = 0;
        for (size_t i = 3; i <= 12; ++i) x ^= r[i];
        if (x != r[13] || r[6] == 0) return false;
        uint8_t lvl = (r[8] == 1) ? r[11] : r[6];
        if (lvl > 100) return false;
        res.ok = true;
        res.percent = lvl;
        res.charging = (r[7] == 1);
        return true;
    };

    std::array<uint8_t, 62> req{};
    req[0] = 0x06; req[1] = 0xC0; req[2] = 0x0A;
    std::vector<uint8_t> r;
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (!dev.set_output_report(req) && !dev.write(req, 120)) return res;
        Sleep(20);
        if (dev.get_input_report(r, 0x07) && parse_aw(r)) {
            if (verbose) std::printf("[AW920H] -> %u%% chg=%d\n", *res.percent, res.charging ? 1 : 0);
            return res;
        }
        DWORD dl = GetTickCount() + 180u;
        while (GetTickCount() < dl) {
            Sleep(15);
            if (dev.get_input_report(r, 0x07) && parse_aw(r)) {
                if (verbose) std::printf("[AW920H] -> %u%% chg=%d\n", *res.percent, res.charging ? 1 : 0);
                return res;
            }
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 9. EPOS H3PRO Hybrid (1395:00CD~00D0) FFFF:0001 107B CRC-8
// ---------------------------------------------------------------------------
ProtocolQueryResult run_epos_h3pro(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    if (info.output_report_len < 20 || info.input_report_len < 20) return res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;
    dev.flush_input(4);

    const bool is_dongle = (info.pid == 0x00CD || info.pid == 0x00CE);
    size_t olen = std::max<size_t>(dev.output_report_len(), 107u);

    auto epos_ask = [&](uint16_t target, uint16_t grp, uint16_t cmd,
                        uint16_t& out_target, std::vector<uint16_t>& out_vals) -> bool {
        uint8_t payload[4] = {
            static_cast<uint8_t>(grp & 0xFF), static_cast<uint8_t>(grp >> 8),
            static_cast<uint8_t>(cmd & 0xFF), static_cast<uint8_t>(cmd >> 8)
        };
        uint8_t crc = epos_crc8(payload, 4);
        std::vector<uint8_t> pkt(olen, 0);
        pkt[0] = 0x01; pkt[1] = 0xEB; pkt[2] = 0xFE;
        pkt[3] = 0x01; pkt[4] = 0x00;
        pkt[5] = 0x04; pkt[6] = 0x00; // EPOS_REQUEST
        pkt[7] = static_cast<uint8_t>(target & 0xFF); pkt[8] = static_cast<uint8_t>(target >> 8);
        pkt[9] = 0x04; pkt[10] = 0x00;
        pkt[11] = crc; pkt[12] = 0x00;
        std::memcpy(pkt.data() + 13, payload, 4);

        if (!dev.write(pkt, 200)) return false;
        std::vector<uint8_t> r;
        for (int i = 0; i < 8; ++i) {
            size_t n = dev.read(r, 200);
            if (n < 17) break;
            if (r[0] != 0x01 || r[1] != 0xEB || r[2] != 0xFE) continue;
            auto u16 = [&](size_t off) -> uint16_t {
                return static_cast<uint16_t>(r[off] | (static_cast<uint16_t>(r[off + 1]) << 8));
            };
            uint16_t kind = u16(5);
            uint16_t r_tgt = u16(7);
            uint16_t plen = u16(9);
            uint16_t rcrc = u16(11);
            if (kind != 0x0004 || plen < 4 || (plen & 1u) != 0 || 13u + plen > n) continue;
            if (rcrc != epos_crc8(r.data() + 13, plen)) continue;
            if (u16(13) != grp || u16(15) != cmd) continue;
            if (r_tgt != static_cast<uint16_t>(target - 1) && !(target == 0x0005 && r_tgt == 0x0001)) continue;
            out_target = r_tgt;
            out_vals.clear();
            for (size_t off = 17; off + 1 < 13u + plen; off += 2) out_vals.push_back(u16(off));
            return true;
        }
        return false;
    };

    uint16_t rt = 0;
    std::vector<uint16_t> vals;
    if (is_dongle) {
        if (!epos_ask(0x0001, 0x01, 0x09, rt, vals) || vals.size() != 1 || vals[0] != 1) {
            return res;
        }
    }
    uint16_t tgt = is_dongle ? 0x0005 : 0x0001;
    if (epos_ask(tgt, 0x12, 0x03, rt, vals) && rt == static_cast<uint16_t>(tgt - 1) &&
        vals.size() == 1 && vals[0] <= 100) {
        res.ok = true;
        res.percent = static_cast<uint8_t>(vals[0]);
        res.charging = false;
        if (verbose) std::printf("[EPOS-H3PRO] %04X:%04X -> %u%%\n", info.vid, info.pid, *res.percent);
    }
    return res;
}

// ---------------------------------------------------------------------------
// 10. Poly / Plantronics BT600 (047F:02EE/02F7) FFA2:0003 64B
// ---------------------------------------------------------------------------
ProtocolQueryResult run_poly_bt600(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    if (info.output_report_len < 12 || info.input_report_len < 14) return res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;
    dev.flush_input(4);

    size_t olen = dev.output_report_len();
    auto send_pad = [&](std::initializer_list<uint8_t> bytes) -> bool {
        std::vector<uint8_t> pkt(olen, 0);
        size_t i = 0;
        for (uint8_t b : bytes) { if (i < pkt.size()) pkt[i++] = b; }
        return dev.write(pkt, 180);
    };

    send_pad({0x06, 0x01});
    Sleep(20);
    // Hello adapter (addr 00) & headset (addr 20)
    send_pad({0x07, 0x01, 0x01, 0x10, 0x07, 0x00, 0x00, 0x00, 0x01, 0x01, 0x02});
    Sleep(25);
    if (!send_pad({0x07, 0x01, 0x01, 0x10, 0x07, 0x20, 0x00, 0x00, 0x01, 0x01, 0x02})) return res;

    std::vector<uint8_t> r;
    bool hs_ready = false;
    DWORD dl = GetTickCount() + 500u;
    while (GetTickCount() < dl) {
        size_t n = dev.read(r, 150);
        if (n >= 10 && r[0] == 0x07 && r[5] == 0x02 && r[8] == 0x08) { hs_ready = true; break; }
    }
    if (!hs_ready) return res;

    // GET battery 0A/1A
    if (!send_pad({0x07, 0x01, 0x01, 0x10, 0x06, 0x20, 0x00, 0x00, 0x02, 0x0A, 0x1A})) return res;
    dl = GetTickCount() + 700u;
    while (GetTickCount() < dl) {
        size_t n = dev.read(r, 180);
        if (n < 14 || r[0] != 0x07 || r[5] != 0x02 || r[8] != 0x03 || r[9] != 0x0A || r[10] != 0x1A) continue;
        uint8_t lvl = r[11];
        uint8_t levels = r[12];
        uint8_t chg = r[13];
        if (levels <= 1) continue;
        int pct = static_cast<int>(lvl) * 100 / static_cast<int>(levels - 1);
        pct = std::clamp(pct, 0, 100);
        res.ok = true;
        res.percent = static_cast<uint8_t>(pct);
        res.charging = (chg != 0) && (pct < 100);
        if (verbose) std::printf("[Poly-BT600] -> %u%% chg=%d\n", *res.percent, res.charging ? 1 : 0);
        return res;
    }
    return res;
}

// ---------------------------------------------------------------------------
// 11. ROCCAT Syn Max Air (1E7D:3A3F) FF00 64B mV 曲线
// ---------------------------------------------------------------------------
ProtocolQueryResult run_roccat_syn(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    if (info.output_report_len < 64 || info.input_report_len < 12) return res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;
    dev.flush_input(4);

    std::vector<uint8_t> pkt(dev.output_report_len(), 0);
    if (dev.output_report_len() >= 65) {
        pkt[0] = 0x00; pkt[1] = 0x8A; pkt[2] = 0x07; pkt[3] = 0x06; pkt[4] = 0x01;
    } else {
        pkt[0] = 0x8A; pkt[1] = 0x07; pkt[2] = 0x06; pkt[3] = 0x01;
    }
    if (!dev.write(pkt, 180)) return res;

    static constexpr std::pair<int, int> kSynCurve[] = {
        {4150, 100}, {4060, 90}, {3980, 80}, {3910, 70}, {3850, 60}, {3800, 50},
        {3760, 40}, {3720, 30}, {3680, 20}, {3620, 10}, {3400, 0}
    };

    std::vector<uint8_t> r;
    for (int i = 0; i < 6; ++i) {
        size_t n = dev.read(r, 200);
        if (n < 11) break;
        size_t off = (r[0] == 0x8A && r[1] == 0x83) ? 0u
                   : ((n >= 12 && r[1] == 0x8A && r[2] == 0x83) ? 1u : static_cast<size_t>(-1));
        if (off == static_cast<size_t>(-1) || off + 10 >= n) continue;
        if (r[off + 2] != 0x06 || r[off + 3] != 0x02) continue;
        uint8_t lvl = r[off + 4];
        int mv = static_cast<int>(r[off + 6]) | (static_cast<int>(r[off + 7]) << 8);
        bool chg = (r[off + 10] == 1);
        if (mv < 2800 || mv > 4500) {
            if (lvl <= 5) {
                res.ok = true;
                res.percent = static_cast<uint8_t>(lvl * 20);
                res.charging = chg && (*res.percent < 100);
                return res;
            }
            continue;
        }
        res.ok = true;
        res.percent = mv_curve_pct(mv, kSynCurve, std::size(kSynCurve));
        res.charging = chg && (mv < 4180);
        if (verbose) std::printf("[ROCCAT-Syn] -> %u%% (%dmV chg=%d)\n", *res.percent, mv, res.charging ? 1 : 0);
        return res;
    }
    return res;
}

// ---------------------------------------------------------------------------
// 12. EDIFIER Halo Space / Evo Space (2D99:*, 排除 A000..AFFF) FF14:0001 EC 协议
// ---------------------------------------------------------------------------
ProtocolQueryResult run_edifier_halo(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    if (info.vid == 0x2D99 && info.pid >= 0xA000 && info.pid <= 0xAFFF) return res;
    if (info.output_report_len < 64 || info.input_report_len < 64) return res;

    HidDevice dev;
    if (!dev.open(info.path, true)) return res;
    dev.flush_input(4);

    size_t olen = std::min<size_t>(dev.output_report_len(), 64u);
    auto build_ec = [&](uint8_t cmd, std::vector<uint8_t>& out) {
        out.assign(olen, 0);
        out[0] = 0x2E; out[1] = 0xAA; out[2] = 0xEC; out[3] = cmd;
        out[4] = 0x00; out[5] = 0x00;
        out[6] = sum8_range(out.data(), 1, 6);
    };

    uint8_t enc_mode = (info.pid == 0xE049 || info.pid == 0xE048) ? 0x10u : 0x00u;
    std::vector<uint8_t> req, r;

    // Step 1: 探测加密模式 CM_65
    build_ec(0x65, req);
    if (dev.write(req, 180)) {
        for (int i = 0; i < 3; ++i) {
            size_t n = dev.read(r, 150);
            if (n >= 9 && r[0] == 0x2F && r[1] == 0xBB && r[2] == 0xEC && r[3] == 0x65) {
                uint16_t plen = static_cast<uint16_t>((static_cast<uint16_t>(r[4]) << 8) | r[5]);
                if (plen >= 2 && plen <= 57 && 6u + plen < n &&
                    sum8_range(r.data(), 1, 6u + plen) == r[6u + plen]) {
                    enc_mode = r[7];
                    break;
                }
            }
        }
    }

    auto try_cmd = [&](uint8_t cmd) -> bool {
        build_ec(cmd, req);
        if (!dev.write(req, 180)) return false;
        for (int i = 0; i < 4; ++i) {
            size_t n = dev.read(r, 180);
            if (n < 8 || r[0] != 0x2F || r[1] != 0xBB || r[2] != 0xEC || r[3] != cmd) continue;
            uint16_t plen = static_cast<uint16_t>((static_cast<uint16_t>(r[4]) << 8) | r[5]);
            if (plen < 1 || plen > 57 || 6u + plen >= n) continue;
            if (sum8_range(r.data(), 1, 6u + plen) != r[6u + plen]) continue;
            uint8_t dec[64]{};
            for (uint16_t j = 0; j < plen; ++j) {
                uint8_t b = r[6u + j];
                if (enc_mode == 0x10u) dec[j] = static_cast<uint8_t>(b ^ 0xA5u);
                else if (enc_mode == 0x30u) dec[j] = static_cast<uint8_t>(~b);
                else if (enc_mode == 0x00u) dec[j] = b;
                else return false;
            }
            if (cmd == 0xD0 && dec[0] <= 100) {
                res.ok = true; res.percent = dec[0]; res.charging = false;
                return true;
            }
            if (cmd == 0xF2 && plen >= 5) {
                uint8_t lb = dec[1], rb = dec[2], db = dec[3], dc = dec[4];
                if (db <= 100) {
                    res.ok = true; res.percent = db; res.charging = (dc == 1 && db < 100);
                    return true;
                }
                if (lb <= 100 || rb <= 100) {
                    uint8_t pct = (lb <= 100 && rb <= 100) ? std::min(lb, rb) : (lb <= 100 ? lb : rb);
                    res.ok = true; res.percent = pct; res.charging = (dc == 1 && pct < 100);
                    return true;
                }
            }
        }
        return false;
    };

    if (try_cmd(0xF2) || try_cmd(0xD0)) {
        if (verbose) std::printf("[Edifier-EC] %04X:%04X (enc=%02X) -> %u%% chg=%d\n",
                                 info.vid, info.pid, enc_mode, *res.percent, res.charging ? 1 : 0);
    }
    return res;
}

// ---------------------------------------------------------------------------
// 13. Logitech G735 (046D:0AD8) FF03:0001 271B Report 0xF2
// ---------------------------------------------------------------------------
ProtocolQueryResult run_logitech_g735(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    if (info.output_report_len < 24 || info.input_report_len < 24) return res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;
    dev.flush_input(4);

    static constexpr uint8_t kHdr[16] = {
        0xF2, 0x01, 0x05, 0x1E, 0xFA, 0x82, 0x40, 0xCE,
        0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x00
    };
    size_t olen = dev.output_report_len();
    auto send_f2 = [&](const uint8_t* body, size_t blen, std::vector<uint8_t>& out) -> bool {
        std::vector<uint8_t> pkt(olen, 0);
        std::memcpy(pkt.data(), kHdr, 16);
        if (16 + blen <= pkt.size()) std::memcpy(pkt.data() + 16, body, blen);
        if (!dev.write(pkt, 200)) return false;
        for (int i = 0; i < 6; ++i) {
            size_t n = dev.read(out, 220);
            if (n >= 20 && out[0] == 0xF2) return true;
        }
        return false;
    };

    const uint8_t q_idx[4] = {0x00, 0x0B, 0x01, 0x04};
    std::vector<uint8_t> r;
    if (!send_f2(q_idx, 4, r) || r.size() < 21) return res;
    uint8_t feat_idx = r[19];
    if (feat_idx == 0) return res;

    const uint8_t q_bat[2] = {feat_idx, 0x0B};
    if (!send_f2(q_bat, 2, r) || r.size() < 22) return res;
    uint8_t pct = r[19];
    uint8_t state = r[21];
    if (pct <= 100) {
        res.ok = true;
        res.percent = pct;
        res.charging = (state == 1 || state == 2) && (pct < 100);
        if (verbose) std::printf("[Logi-G735] -> %u%% st=%u\n", pct, state);
    }
    return res;
}

// ---------------------------------------------------------------------------
// 14. Apple Magic Keyboard 蓝牙 HID (004C/05AC) 零写入 GetInputReport(0x90)
// ---------------------------------------------------------------------------
ProtocolQueryResult run_apple_magic_hid(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    if (!contains_ci_w(info.path, L"{00001124-")) return res;
    if (info.input_report_len < 3) return res;

    const bool os_held = (info.usage_page == 0x01 && (info.usage == 0x02 || info.usage == 0x06 || info.usage == 0x07));
    HidDevice dev;
    bool opened = os_held ? dev.open_features_only(info.path) : dev.open(info.path, false);
    if (!opened && !os_held) opened = dev.open_features_only(info.path);
    if (!opened) return res;

    std::vector<uint8_t> r;
    if (!dev.get_input_report(r, 0x90) || r.size() < 3 || r[0] != 0x90) return res;
    uint8_t st = r[1];
    uint8_t lvl = r[2];
    if (lvl < 1 || lvl > 100) return res;
    res.ok = true;
    res.percent = lvl;
    res.charging = ((st & 0x02u) != 0) && (lvl < 100);
    if (verbose) std::printf("[Apple-Magic] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, lvl, res.charging ? 1 : 0);
    return res;
}

// ---------------------------------------------------------------------------
// 15. Lenovo Legion Go (17EF:61EB~61EE) FFA0:0003 零写入被动监听
// ---------------------------------------------------------------------------
ProtocolQueryResult run_legion_go_hid(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, false)) return res;

    std::vector<uint8_t> r;
    DWORD dl = GetTickCount() + 900u;
    while (GetTickCount() < dl) {
        size_t n = dev.read(r, std::min<DWORD>(dl - GetTickCount(), 200u));
        if (n < 9 || r[0] != 0x04 || r[2] != 0x74) continue;
        uint8_t lp = r[5], ls = r[6], rp = r[7], rs = r[8];
        auto valid_st = [](uint8_t s) { return s == 1 || s == 3 || s == 4; };
        bool l_ok = valid_st(ls) && lp <= 100;
        bool r_ok = valid_st(rs) && rp <= 100;
        if (!l_ok && !r_ok) continue;
        uint8_t pct = (l_ok && r_ok) ? std::min(lp, rp) : (l_ok ? lp : rp);
        bool chg = (l_ok && (ls == 3 || ls == 4)) || (r_ok && (rs == 3 || rs == 4));
        res.ok = true;
        res.percent = pct;
        res.charging = chg && (pct < 100);
        if (verbose) std::printf("[Legion-Go] L=%u%%(%u) R=%u%%(%u) -> %u%%\n", lp, ls, rp, rs, pct);
        return res;
    }
    return res;
}

// ---------------------------------------------------------------------------
// 16. Glorious Model I 2 Wireless (093A:821D) FF00:FF00 8B 零写入被动监听
// ---------------------------------------------------------------------------
ProtocolQueryResult run_glorious_i2_passive(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    if (info.input_report_len != 8 || info.output_report_len != 0) return res;
    HidDevice dev;
    if (!dev.open(info.path, false)) return res;

    std::vector<uint8_t> r;
    DWORD dl = GetTickCount() + 900u;
    while (GetTickCount() < dl) {
        size_t n = dev.read(r, std::min<DWORD>(dl - GetTickCount(), 220u));
        if (n >= 3 && r[0] == 0x06 && r[1] == 0xFB && r[2] <= 100) {
            res.ok = true;
            res.percent = r[2];
            res.charging = false; // byte 3 是翻转位而非充电标志
            if (verbose) std::printf("[Glorious-I2] -> %u%%\n", r[2]);
            return res;
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 17. Razer PA 协议耳机：
//     - BlackShark V2 Pro 2023 (0555 / 0A49): 02 80 07 00 00 50 41 ...
//     - Barracuda Pro / 2.4 (053A / 053C):    01 80 07 50 41 ...
//     - Barracuda X 2022 (054E / 0550 YS-Tech CRC16-XMODEM, 0552 Macronix)
// ---------------------------------------------------------------------------
ProtocolQueryResult run_razer_pa_headset(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    if (info.output_report_len < 64 || info.input_report_len < 16) return res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;
    dev.flush_input(4);

    // A. BlackShark V2 Pro 2023 (0555 / 0A49)
    if (info.pid == 0x0555 || info.pid == 0x0A49) {
        auto make_remote = [](bool on) {
            std::array<uint8_t, 64> f{};
            const uint8_t h[12] = {0x02, 0x80, 0x07, 0x00, 0x00, 0x50, 0x41, 0x0E, 0x00, 0x02, 0xE1, static_cast<uint8_t>(on ? 1 : 0)};
            std::memcpy(f.data(), h, 12);
            return f;
        };
        auto make_query = [](uint8_t cmd) {
            std::array<uint8_t, 64> f{};
            const uint8_t h[12] = {0x02, 0x80, 0x08, 0x00, 0x00, 0x50, 0x41, 0x08, 0x00, 0x03, cmd, 0x00};
            std::memcpy(f.data(), h, 12);
            return f;
        };
        auto ask = [&](uint8_t cmd, uint8_t& out_v) -> bool {
            dev.flush_input(4);
            dev.write(make_remote(true), 120);
            Sleep(35);
            bool found = false;
            std::vector<uint8_t> r;
            for (int a = 0; a < 3 && !found; ++a) {
                dev.write(make_remote(true), 120);
                Sleep(35);
                if (!dev.write(make_query(cmd), 120)) break;
                DWORD dl = GetTickCount() + 180u;
                while (GetTickCount() < dl) {
                    size_t n = dev.read(r, std::min<DWORD>(dl - GetTickCount(), 80u));
                    if (n >= 16 && r[0] == 0x02 && r[12] == cmd && r[13] == 0x01) {
                        out_v = r[15];
                        found = true;
                        break;
                    }
                }
            }
            dev.write(make_remote(false), 120);
            Sleep(35);
            return found;
        };

        uint8_t lvl = 0, chg = 0;
        if (ask(0x21, lvl) && lvl <= 100) {
            res.ok = true;
            res.percent = lvl;
            res.charging = ask(0x2A, chg) && (chg != 0) && (lvl < 100);
            if (verbose) std::printf("[Razer-BSV2Pro23] -> %u%% chg=%d\n", lvl, res.charging ? 1 : 0);
        }
        return res;
    }

    // B. Barracuda Pro (053A) / Barracuda 2.4 (053C)
    if (info.pid == 0x053A || info.pid == 0x053C) {
        auto make_remote = [](bool on) {
            std::array<uint8_t, 64> f{};
            const uint8_t h[10] = {0x01, 0x80, 0x07, 0x50, 0x41, 0x0E, 0x08, 0x02, 0xE1, static_cast<uint8_t>(on ? 1 : 0)};
            std::memcpy(f.data(), h, 10);
            return f;
        };
        auto make_query = [](uint8_t cmd) {
            std::array<uint8_t, 64> f{};
            const uint8_t h[9] = {0x01, 0x80, 0x08, 0x50, 0x41, 0x08, 0x08, 0x03, cmd};
            std::memcpy(f.data(), h, 9);
            return f;
        };
        if (!dev.write(make_remote(true), 150)) return res;
        Sleep(50);
        auto ask = [&](uint8_t cmd, uint8_t& out_v) -> bool {
            std::vector<uint8_t> r;
            for (int a = 0; a < 4; ++a) {
                if (!dev.write(make_query(cmd), 150)) return false;
                DWORD dl = GetTickCount() + 600u;
                while (GetTickCount() < dl) {
                    size_t n = dev.read(r, std::min<DWORD>(dl - GetTickCount(), 150u));
                    if (n >= 17 && r[13] == cmd && (r[14] == 1 || r[14] == 2) && r[15] >= 1 && r[15] <= 32) {
                        out_v = r[16];
                        return true;
                    }
                }
            }
            return false;
        };
        uint8_t lvl = 0, chg = 0;
        if (ask(0x21, lvl) && lvl <= 100) {
            res.ok = true;
            res.percent = lvl;
            res.charging = ask(0x2A, chg) && (chg != 0) && (lvl < 100);
            if (verbose) std::printf("[Razer-BarracudaPro] -> %u%% chg=%d\n", lvl, res.charging ? 1 : 0);
        }
        dev.write(make_remote(false), 150);
        return res;
    }

    // C. Barracuda X 2022 (054E / 0550 YS-Tech CRC16-XMODEM, 0552 Macronix)
    const bool is_macronix = (info.pid == 0x0552);
    static std::atomic<uint8_t> pa_seq{0};

    if (is_macronix) {
        std::array<uint8_t, 64> hs{};
        hs[0] = 0x01; hs[1] = 0x40;
        if (dev.write(hs, 150)) {
            std::vector<uint8_t> r;
            DWORD dl = GetTickCount() + 500u;
            while (GetTickCount() < dl) {
                size_t n = dev.read(r, 120);
                if (n >= 2 && r[0] == 0x01 && r[1] == 0x40) break;
            }
        }
    }

    std::vector<uint8_t> stream;
    bool any_sent = false;
    auto send_pa = [&](uint8_t group, const uint8_t* body, size_t blen,
                       DWORD timeout_ms, std::vector<uint8_t>& out_frame,
                       auto&& matcher) -> bool {
        uint8_t seq = static_cast<uint8_t>((++pa_seq % 127u) + 1u);
        std::vector<uint8_t> cmd;
        cmd.push_back(0x50); cmd.push_back(0x41); cmd.push_back(group); cmd.push_back(seq);
        cmd.insert(cmd.end(), body, body + blen);

        std::array<uint8_t, 64> f{};
        if (is_macronix) {
            f[0] = 0x01; f[1] = 0x80; f[2] = static_cast<uint8_t>(cmd.size());
            std::memcpy(f.data() + 3, cmd.data(), std::min<size_t>(cmd.size(), 61));
            if (!dev.write(f, 150)) return false;
        } else {
            f[0] = 0x02; f[1] = 0x80; f[2] = static_cast<uint8_t>(cmd.size());
            std::memcpy(f.data() + 5, cmd.data(), std::min<size_t>(cmd.size(), 59));
            uint16_t crc = crc16_xmodem(f.data(), 64);
            f[3] = static_cast<uint8_t>(crc & 0xFF);
            f[4] = static_cast<uint8_t>(crc >> 8);
            bool acked = false;
            std::vector<uint8_t> st;
            for (int a = 0; a < 5; ++a) {
                if (a > 0) Sleep(50);
                if (!dev.write(f, 150)) return false;
                if (dev.get_input_report(st, 0x02) && st.size() >= 2) {
                    if (st[1] == 'O') { acked = true; break; }
                    if (st[1] == 'F') continue;
                }
                return false;
            }
            if (!acked) return false;
        }
        any_sent = true;

        std::vector<uint8_t> r;
        DWORD dl = GetTickCount() + timeout_ms;
        while (GetTickCount() < dl) {
            size_t n = dev.read(r, std::min<DWORD>(dl - GetTickCount(), 180u));
            if (n < 3) continue;
            size_t start = 0, cnt = 0;
            if (!is_macronix && r[0] == 0x02) { start = 2; cnt = r[1]; }
            else if (is_macronix && r[0] == 0x01 && r[1] == 0x80) { start = 3; cnt = r[2]; }
            else continue;
            size_t end = std::min(start + cnt, n);
            stream.insert(stream.end(), r.begin() + static_cast<std::ptrdiff_t>(start),
                          r.begin() + static_cast<std::ptrdiff_t>(end));

            // 解析 50 49 帧
            while (stream.size() >= 2) {
                auto it = std::search(stream.begin(), stream.end(),
                                      std::begin<uint8_t>({0x50, 0x49}), std::end<uint8_t>({0x50, 0x49}));
                if (it == stream.end()) {
                    bool keep50 = (!stream.empty() && stream.back() == 0x50);
                    stream.clear();
                    if (keep50) stream.push_back(0x50);
                    break;
                }
                stream.erase(stream.begin(), it);
                if (stream.size() < 10) break;
                size_t flen = 10u + (static_cast<size_t>(stream[8]) | (static_cast<size_t>(stream[9]) << 8));
                if (flen > 512) { stream.erase(stream.begin()); continue; }
                if (stream.size() < flen) break;
                std::vector<uint8_t> frame(stream.begin(), stream.begin() + static_cast<std::ptrdiff_t>(flen));
                stream.erase(stream.begin(), stream.begin() + static_cast<std::ptrdiff_t>(flen));
                if (frame.size() >= 12 && matcher(frame, seq)) {
                    out_frame = std::move(frame);
                    return true;
                }
            }
        }
        return false;
    };

    std::vector<uint8_t> frame;
    const uint8_t rem_on[3] = {0x02, 0xE1, 0x01};
    const uint8_t rem_off[3] = {0x02, 0xE1, 0x00};
    bool on_ok = send_pa(0x0E, rem_on, 3, 800, frame, [](const std::vector<uint8_t>& f, uint8_t seq) {
        return f.size() >= 13 && f[10] == 0x0E && f[11] == static_cast<uint8_t>(0x80u | seq) && f[12] == 0;
    });

    if (on_ok) {
        const uint8_t q_bat[4] = {0x03, 0x21, 0x00, 0x00};
        if (send_pa(0x08, q_bat, 4, 1500, frame, [](const std::vector<uint8_t>& f, uint8_t) {
                return f.size() >= 14 && f[2] == 0x08 && f[10] == 0x21 && f[11] == 0x01 && f[12] >= 1;
            }) && frame[13] <= 100) {
            res.ok = true;
            res.percent = frame[13];
            const uint8_t q_chg[4] = {0x03, 0x2A, 0x00, 0x00};
            if (send_pa(0x08, q_chg, 4, 1200, frame, [](const std::vector<uint8_t>& f, uint8_t) {
                    return f.size() >= 14 && f[2] == 0x08 && f[10] == 0x2A && f[11] == 0x01 && f[12] >= 1;
                })) {
                res.charging = (frame[13] == 1) && (*res.percent < 100);
            }
            if (verbose) std::printf("[Razer-BarracudaX22] %04X:%04X -> %u%% chg=%d\n",
                                     info.vid, info.pid, *res.percent, res.charging ? 1 : 0);
        }
    }
    // 无论是否成功，只要发送过命令都必须关闭 remote 转发，避免静音直到重插
    if (any_sent) {
        send_pa(0x0E, rem_off, 3, 400, frame, [](const std::vector<uint8_t>& f, uint8_t seq) {
            return f.size() >= 13 && f[10] == 0x0E && f[11] == static_cast<uint8_t>(0x80u | seq);
        });
    }
    return res;
}

} // namespace bl::engines_tier3
