#include "core/protocol_engines_ext.hpp"

#include "core/win_sync.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace bl::engines_ext {

namespace {

std::string to_lower_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool match_pattern_at(const std::vector<uint8_t>& buf, int off, const std::vector<int16_t>& pat) {
    if (pat.empty()) return true;
    size_t base = (off >= 0) ? static_cast<size_t>(off) : 0;
    if (base + pat.size() > buf.size()) return false;
    for (size_t i = 0; i < pat.size(); ++i) {
        if (pat[i] >= 0 && buf[base + i] != static_cast<uint8_t>(pat[i])) return false;
    }
    return true;
}

} // namespace

// ---------------------------------------------------------------------------
// 1. 通用零写入被动监听引擎 hid_passive（Rainy75 V2 / AULA G9 / Incott 0x09 / LEOBOG 等）
// ---------------------------------------------------------------------------
ProtocolQueryResult run_hid_passive(const DeviceProtocolRule& rule, const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, false)) return res;

    // 特化 A：WOBKEY Rainy75 V2 (36B0:3071 / 3075, FF60:0061, 257B)：纯被动 5s 推送 BE BB <06|0A|0E> <pct> <st> .. ED
    if (info.vid == 0x36B0 && (info.pid == 0x3071 || info.pid == 0x3075)) {
#ifdef BL_BUILD_SETUP
        const DWORD wait_ms = 2200u;
#else
        const DWORD wait_ms = 6200u;
#endif
        const DWORD deadline = GetTickCount() + wait_ms;
        std::vector<uint8_t> r;
        while (GetTickCount() < deadline) {
            DWORD rem = deadline - GetTickCount();
            size_t n = dev.read(r, std::min<DWORD>(rem, 600u));
            if (n < 6) continue;
            size_t off = (r[0] == 0x00 && n >= 7 && r[1] == 0xBE && r[2] == 0xBB) ? 1u : 0u;
            if (off + 6 > n || r[off] != 0xBE || r[off + 1] != 0xBB) continue;
            size_t flen = r[off + 2];
            if ((flen != 0x06u && flen != 0x0Au && flen != 0x0Eu) || off + flen > n) continue;
            if (r[off + flen - 1] != 0xED) continue;
            uint8_t pct = r[off + 3];
            uint8_t st  = r[off + 4];
            if (pct >= 1 && pct <= 100 && st <= 2) {
                res.ok = true;
                res.percent = pct;
                res.charging = (st == 2);
                if (verbose) std::printf("[HID-Passive/Rainy75V2] %04X:%04X -> %u%% st=%u\n", info.vid, info.pid, pct, st);
                return res;
            }
        }
        return res;
    }

    // 特化 B：AULA G9 (38A6:0030)：被动推送 AB 47 4D .. [6]=pct [8]=1(chg)|2(bat)|3(full)
    if (info.vid == 0x38A6 && info.pid == 0x0030) {
        const DWORD deadline = GetTickCount() + 1800u;
        std::vector<uint8_t> r;
        while (GetTickCount() < deadline) {
            DWORD rem = deadline - GetTickCount();
            size_t n = dev.read(r, std::min<DWORD>(rem, 350u));
            if (n < 9) continue;
            size_t off = (r[0] == 0x00 && n >= 10 && r[1] == 0xAB) ? 1u : 0u;
            if (off + 9 > n || r[off] != 0xAB || r[off + 1] != 0x47 || r[off + 2] != 0x4D) continue;
            uint8_t pct = r[off + 6];
            uint8_t st  = r[off + 8];
            if (pct >= 1 && pct <= 100 && (st >= 1 && st <= 3)) {
                res.ok = true;
                res.percent = pct;
                res.charging = (st == 1);
                if (verbose) std::printf("[HID-Passive/AulaG9] %04X:%04X -> %u%% st=%u\n", info.vid, info.pid, pct, st);
                return res;
            }
        }
        return res;
    }

    // 通用声明式零写入被动解析
    const DWORD total_wait = (rule.delay_ms >= 100) ? static_cast<DWORD>(rule.delay_ms) * 4u : 1200u;
    const DWORD deadline = GetTickCount() + total_wait;
    const int max_reads = std::clamp<int>(rule.read_retries, 2, 16);
    std::vector<uint8_t> buf;
    for (int t = 0; t < max_reads && GetTickCount() < deadline; ++t) {
        DWORD rem = deadline - GetTickCount();
        size_t n = dev.read(buf, std::min<DWORD>(rem, 300u));
        if (n == 0) continue;

        int shift = 0;
        if (!rule.match_pattern.empty()) {
            if (!match_pattern_at(buf, rule.match_offset, rule.match_pattern)) {
                if (rule.match_offset <= 0 && buf[0] == 0x00 &&
                    rule.match_pattern[0] > 0 && match_pattern_at(buf, 1, rule.match_pattern)) {
                    shift = 1;
                } else {
                    continue;
                }
            }
        } else if (rule.match_offset >= 0) {
            if (static_cast<size_t>(rule.match_offset) >= buf.size() ||
                buf[static_cast<size_t>(rule.match_offset)] != rule.match_value) {
                continue;
            }
        }

        if (rule.online_offset >= 0) {
            size_t oo = static_cast<size_t>(rule.online_offset + shift);
            if (oo >= buf.size()) continue;
            uint8_t ov = buf[oo];
            if (rule.online_value < 0) {
                if (ov == 0) continue;
            } else if (ov != static_cast<uint8_t>(rule.online_value)) {
                continue;
            }
        }

        const size_t need = (rule.bat_width >= 2) ? 2u : 1u;
        if (rule.bat_offset < 0 || static_cast<size_t>(rule.bat_offset + shift) + need > buf.size()) continue;
        size_t bo = static_cast<size_t>(rule.bat_offset + shift);
        int raw = 0;
        if (rule.bat_width == 2) raw = static_cast<int>(buf[bo]) | (static_cast<int>(buf[bo + 1]) << 8);
        else if (rule.bat_width == 3) raw = (static_cast<int>(buf[bo]) << 8) | static_cast<int>(buf[bo + 1]);
        else raw = static_cast<int>((buf[bo] & rule.bat_mask) >> rule.bat_shift);

        int pct = -1;
        if (raw == 0 && rule.bat_zero_full) {
            pct = 100;
        } else if (rule.bat_min == 0 && rule.bat_max == 100) {
            if (raw >= 0 && raw <= 100) pct = raw;
        } else if (rule.bat_min == 1 && rule.bat_max == 100) {
            if (raw >= 1 && raw <= 100) pct = raw;
        } else if (rule.bat_max > rule.bat_min && raw >= rule.bat_min && raw <= rule.bat_max) {
            int span = rule.bat_max - rule.bat_min;
            pct = std::clamp(((raw - rule.bat_min) * 100 + span / 2) / span, 0, 100);
        }
        if (pct < 0 || pct > 100) continue;

        bool chg = false;
        if (rule.chg_offset >= 0) {
            size_t co = static_cast<size_t>(rule.chg_offset + shift);
            if (co < buf.size()) {
                uint8_t cv = static_cast<uint8_t>(buf[co] & rule.chg_mask);
                chg = (rule.chg_value < 0) ? (cv != 0) : (cv == static_cast<uint8_t>(rule.chg_value));
            }
        }
        if (pct == 0 && !chg) continue;

        res.ok = true;
        res.percent = static_cast<uint8_t>(pct);
        res.charging = chg;
        if (verbose) std::printf("[HID-Passive] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, *res.percent, chg ? 1 : 0);
        return res;
    }
    return res;
}

// ---------------------------------------------------------------------------
// 2. Logitech Centurion 耳机（G PRO X 2 / G522 / G325 / ASTRO A20 X / G PRO X 3）
//    + ASTRO A50 Gen 4 / Gen 3 / A20 (VID 9886, FF31/FF32:0074)
// ---------------------------------------------------------------------------
ProtocolQueryResult run_logitech_centurion(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    // 2A. ASTRO A50 Gen 4 / Gen 3 / A20 底座（VID 9886, FF31/FF32:0074, 64B Report 0x02）
    if (info.vid == 0x9886) {
        auto astro_ask = [&](uint8_t cmd, uint8_t p1, uint8_t p2, std::vector<uint8_t>& out) -> bool {
            std::array<uint8_t, 64> req{};
            req[0] = 0x02;
            req[1] = cmd;
            req[2] = p1;
            req[3] = p2;
            dev.flush_input(4);
            if (!dev.write(req, 200)) return false;
            DWORD dl = GetTickCount() + 800u;
            while (GetTickCount() < dl) {
                DWORD rem = dl - GetTickCount();
                if (dev.read(out, std::min<DWORD>(rem, 250u)) >= 4 && out[0] == 0x02) {
                    return out[1] == 0x02;
                }
            }
            return false;
        };

        std::vector<uint8_t> r;
        if (!astro_ask(0x54, 0x00, 0x00, r)) return res;
        // bit 0 = docked, bit 1 = live wireless link
        if ((r[3] & 0x03u) == 0) return res;

        if (astro_ask(0x7C, 0x00, 0x00, r) && r.size() >= 4) {
            uint8_t lvl = r[3] & 0x7Fu;
            if (lvl <= 100) {
                res.ok = true;
                res.percent = lvl;
                res.charging = (r[3] & 0x80u) != 0;
                if (verbose) std::printf("[Astro-A50] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, lvl, res.charging ? 1 : 0);
                return res;
            }
        }
        // Gen 3 fallback: 02 72 01 01 -> [15]==02 [16]==04 [17]=low7/bit7
        if (astro_ask(0x72, 0x01, 0x01, r) && r.size() >= 19 &&
            (r[2] & 0x3Fu) >= 16 && r[15] == 0x02 && r[16] == 0x04) {
            uint8_t lvl = r[17] & 0x7Fu;
            if (lvl <= 100) {
                res.ok = true;
                res.percent = lvl;
                res.charging = (r[17] & 0x80u) != 0;
                if (verbose) std::printf("[Astro-A50-Gen3] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, lvl, res.charging ? 1 : 0);
                return res;
            }
        }
        return res;
    }

    // 2B. Logitech Centurion（FFA0:0001, 64B）
    constexpr uint8_t kSw = 0x0B; // 避开 G HUB (SW=0x01/0x0A/0x0C) 串包
    constexpr uint8_t kBridgeCall = 0x11;
    const bool is_prox2 = (info.pid == 0x0AF7);
    const bool is_wired = (info.pid == 0x0B19 || info.pid == 0x0B2E);
    const std::vector<uint8_t> pre = is_prox2 ? std::vector<uint8_t>{0x51}
                                              : std::vector<uint8_t>{0x50, 0x23};
    const size_t hlen = pre.size();

    auto build_frame = [&](const std::vector<uint8_t>& payload) {
        std::array<uint8_t, 64> f{};
        std::memcpy(f.data(), pre.data(), hlen);
        f[hlen] = static_cast<uint8_t>(payload.size() + 1u);
        size_t n = std::min<size_t>(payload.size(), 62u - hlen);
        std::memcpy(f.data() + hlen + 2, payload.data(), n);
        return f;
    };

    auto extract_payload = [&](const std::vector<uint8_t>& r, std::vector<uint8_t>& out) -> bool {
        if (r.size() < hlen + 3) return false;
        for (size_t i = 0; i < hlen; ++i) {
            if (r[i] != pre[i]) return false;
        }
        size_t len = r[hlen];
        if (len <= 1 || len + hlen >= r.size()) return false;
        out.assign(r.begin() + static_cast<std::ptrdiff_t>(hlen + 2),
                   r.begin() + static_cast<std::ptrdiff_t>(len + hlen + 1));
        return true;
    };

    auto ask_direct = [&](uint8_t fidx, uint8_t fn, const std::vector<uint8_t>& params, std::vector<uint8_t>& data) -> bool {
        std::vector<uint8_t> p = {fidx, static_cast<uint8_t>((fn & 0xF0u) | kSw)};
        p.insert(p.end(), params.begin(), params.end());
        dev.flush_input(4);
        if (!dev.write(build_frame(p), 200)) return false;
        DWORD dl = GetTickCount() + 900u;
        std::vector<uint8_t> r, pay;
        while (GetTickCount() < dl) {
            if (dev.read(r, std::min<DWORD>(dl - GetTickCount(), 220u)) == 0) continue;
            if (!extract_payload(r, pay)) continue;
            if (pay.size() >= 2 && pay[0] == fidx && (pay[1] & 0x0Fu) == kSw) {
                data.assign(pay.begin() + 2, pay.end());
                return true;
            }
        }
        return false;
    };

    auto ask_bridged = [&](uint8_t bridge, uint8_t fidx, uint8_t fn, const std::vector<uint8_t>& params,
                           std::vector<uint8_t>& data, bool& offline_err) -> bool {
        offline_err = false;
        size_t sz = 3u + params.size();
        std::vector<uint8_t> p = {
            bridge, kBridgeCall,
            static_cast<uint8_t>((sz >> 8) & 0x0Fu),
            static_cast<uint8_t>(sz & 0xFFu),
            0x00, fidx, static_cast<uint8_t>((fn & 0xF0u) | kSw)
        };
        p.insert(p.end(), params.begin(), params.end());
        dev.flush_input(4);
        if (!dev.write(build_frame(p), 200)) return false;
        DWORD dl = GetTickCount() + 1200u;
        std::vector<uint8_t> r, pay;
        bool acked = false;
        while (GetTickCount() < dl) {
            if (dev.read(r, std::min<DWORD>(dl - GetTickCount(), 250u)) == 0) continue;
            if (!extract_payload(r, pay)) continue;
            if (pay.size() >= 4 && pay[0] == 0xFF && pay[1] == bridge && pay[2] == kBridgeCall) {
                offline_err = true;
                return false;
            }
            if (pay.size() < 2 || pay[0] != bridge) continue;
            if (pay[1] == 0x00) {
                if (pay.size() >= 4 && pay[3] == 0x00) { offline_err = true; return false; }
                continue;
            }
            if ((pay[1] >> 4) != 0x01) continue;
            uint8_t low = pay[1] & 0x0Fu;
            if (low == 0x01) { acked = true; continue; }
            if (low != 0x00 || pay.size() < 7 || pay[4] != 0x00) continue;
            if (pay[5] == 0xFF && pay[6] == fidx) { offline_err = true; return false; }
            if (pay[5] == fidx && (pay[6] & 0x0Fu) == kSw) {
                data.assign(pay.begin() + 7, pay.end());
                return true;
            }
        }
        if (acked) offline_err = true;
        return false;
    };

    auto apply_batt = [&](const std::vector<uint8_t>& d) -> bool {
        if (d.empty() || d[0] > 100) return false;
        uint8_t state = (d.size() >= 3) ? d[2] : 0;
        res.ok = true;
        res.percent = d[0];
        res.charging = (state == 1 || state == 2);
        if (verbose) {
            std::printf("[Centurion] %04X:%04X -> %u%% state=%u chg=%d\n",
                        info.vid, info.pid, *res.percent, state, res.charging ? 1 : 0);
        }
        return true;
    };

    if (is_wired) {
        std::vector<uint8_t> d;
        if (!ask_direct(0x00, 0x00, {0x01, 0x04}, d) || d.empty() || d[0] == 0) return res;
        uint8_t bidx = d[0];
        if (ask_direct(bidx, 0x00, {}, d)) apply_batt(d);
        return res;
    }

    // 缓存 (bridge, batt_idx) 减少每轮交互次数
    static WinMutex idx_mtx;
    static std::unordered_map<std::wstring, std::pair<uint8_t, uint8_t>> idx_cache;
    uint8_t bridge = 0, bidx = 0;
    {
        WinLockGuard lk(idx_mtx);
        auto it = idx_cache.find(info.path);
        if (it != idx_cache.end()) {
            bridge = it->second.first;
            bidx = it->second.second;
        }
    }

    std::vector<uint8_t> d;
    if (bridge == 0) {
        if (!ask_direct(0x00, 0x00, {0x00, 0x03}, d) || d.empty() || d[0] == 0) return res;
        bridge = d[0];
    }

    bool offline_err = false;
    if (bidx == 0) {
        if (ask_bridged(bridge, 0x00, 0x00, {0x01, 0x04}, d, offline_err) && !d.empty() && d[0] != 0) {
            bidx = d[0];
        } else if (offline_err) {
            return res;
        }
    }

    if (bidx != 0) {
        if (ask_bridged(bridge, bidx, 0x00, {}, d, offline_err) && apply_batt(d)) {
            WinLockGuard lk(idx_mtx);
            idx_cache[info.path] = {bridge, bidx};
            return res;
        }
        WinLockGuard lk(idx_mtx);
        idx_cache.erase(info.path);
        if (offline_err) return res;
    }

    // PRO X 2 (0AF7) 旧固件固定指令兜底
    if (is_prox2) {
        std::array<uint8_t, 64> leg{};
        constexpr uint8_t kLeg[10] = {0x51, 0x08, 0x00, 0x03, 0x1A, 0x00, 0x03, 0x00, 0x04, 0x0A};
        std::memcpy(leg.data(), kLeg, sizeof(kLeg));
        dev.flush_input(4);
        if (dev.write(leg, 200)) {
            std::vector<uint8_t> r;
            for (int t = 0; t < 5; ++t) {
                if (dev.read(r, 250) < 2) break;
                if (r[0] != 0x51) continue;
                if (r[1] == 0x05 && r.size() >= 7 && r[6] == 0x00) return res;
                if (r[1] == 0x0B && r.size() >= 13 && r[8] == 0x04 && r[10] <= 100) {
                    res.ok = true;
                    res.percent = r[10];
                    res.charging = (r[12] == 0x01 || r[12] == 0x02);
                    return res;
                }
            }
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 3. Beken / Feeling Tech 1D57 零写入被动监听（Attack Shark X11/R1/X3/X6/G3 Pro / Inphic 等 38+ 款）
// ---------------------------------------------------------------------------
ProtocolQueryResult run_beken_passive(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, false)) return res;

    struct BekenModel { uint8_t id; const char* name; };
    static constexpr BekenModel kModels[] = {
        {0x55, "Attack Shark X11"}, {0x10, "Attack Shark R1"}, {0x85, "Attack Shark X6"},
        {0x4D, "Attack Shark X3"},  {0x4E, "Attack Shark X3 Max"}, {0xBE, "Attack Shark X11 Pro"},
        {0x07, "Attack Shark X11 SE"},
        {0x41, "Inphic IN6"},       {0x42, "Inphic IN9"},       {0x71, "Inphic IN10 Pro"},
        {0x72, "Inphic IN10 3D"},   {0x73, "Inphic IN10R Max"}, {0x74, "Inphic IN10 Max"},
        {0x90, "Inphic IN9 Ultra"}, {0x92, "Inphic IN6 SE"},    {0x93, "Inphic IN10"},
        {0x95, "Inphic IN9 Pro"},   {0x98, "Inphic IN10R"},     {0x99, "Inphic INX"},
    };
    auto find_model = [](uint8_t id) -> const char* {
        for (const auto& m : kModels) if (m.id == id) return m.name;
        return nullptr;
    };

    const bool is_g3_cable = (info.vid == 0x1D57 && info.pid == 0x212C);
    const std::string prod_low = to_lower_ascii(wide_to_utf8(info.product));

    struct Sample { uint8_t dev_id = 0; int pct = -1; bool chg = false; std::string name; };
    auto parse_frame = [&](const std::vector<uint8_t>& f, Sample& s) -> bool {
        if (f.size() < 5 || f[0] != 0x03) return false;
        if (f[2] != 0x40 && f[2] != 0x41 && f[2] != 0x43) return false;
        uint8_t dev_id = f[1];
        uint8_t sub = f[3];
        uint8_t raw = f[4];

        if (is_g3_cable || (dev_id == 0x0E && info.pid == 0xFA60 && prod_low == "2.4g wireless device")) {
            if (f.size() != 5 || dev_id != 0x0E || f[2] != 0x40 || sub < 1 || sub > 3) return false;
            bool frozen = is_g3_cable && sub == 3;
            if (sub != 2 && (raw > 100 || (raw == 0 && !frozen))) return false;
            s.dev_id = dev_id;
            s.pct = frozen ? -1 : (sub == 2 ? 100 : static_cast<int>(raw));
            s.chg = (sub == 3);
            s.name = "Attack Shark G3 Pro";
            return true;
        }

        const char* mname = find_model(dev_id);
        int pct = -1;
        bool chg = false;
        if (dev_id == 0x10) {
            if (raw == 0 || raw > 10) return false;
            pct = static_cast<int>(raw) * 10;
        } else if (dev_id == 0x85 && raw >= 1 && raw <= 10) {
            pct = static_cast<int>(raw) * 10;
            chg = (sub == 0x02 || sub == 0x03 || sub == 0x80);
        } else if (sub == 0x02 && dev_id != 0x4E) {
            pct = 100;
            chg = false;
        } else if (raw >= 1 && raw <= 100) {
            if (raw <= 10 && f.size() == 5 && f[2] == 0x40 && info.pid == 0xFA60 &&
                ((dev_id <= 0x01 && prod_low == "gm3324d pro") || (dev_id == 0x00 && prod_low == "gm3323d"))) {
                pct = static_cast<int>(raw) * 10;
            } else {
                pct = static_cast<int>(raw);
            }
            chg = (sub == 0x02 || sub == 0x03 || sub == 0x80);
        } else {
            return false;
        }
        if (dev_id != 0x10 && mname && f.size() >= 8 && (f[5] != 0 || f[6] != 0 || f[7] != 0)) {
            chg = true;
        }
        s.dev_id = dev_id;
        s.pct = pct;
        s.chg = chg;
        if (mname) s.name = mname;
        return true;
    };

#ifdef BL_BUILD_SETUP
    const DWORD wait_ms = 2600u;
#else
    const DWORD wait_ms = 4200u;
#endif
    const DWORD deadline = GetTickCount() + wait_ms;
    std::vector<uint8_t> buf;
    bool have_first = false;
    Sample first{};

    while (GetTickCount() < deadline) {
        DWORD rem = deadline - GetTickCount();
        if (dev.read(buf, std::min<DWORD>(rem, 600u)) < 5) continue;
        Sample cur{};
        if (!parse_frame(buf, cur)) continue;
        if (!have_first) {
            first = cur;
            have_first = true;
            continue;
        }
        // 双帧一致校验：过滤偶发单帧假 100%
        if (cur.dev_id == first.dev_id && cur.chg == first.chg &&
            (cur.pct == first.pct || (cur.pct >= 0 && first.pct >= 0 && std::abs(cur.pct - first.pct) <= 2))) {
            res.ok = true;
            if (cur.pct >= 0) res.percent = static_cast<uint8_t>(cur.pct);
            res.charging = cur.chg;
            if (!cur.name.empty()) res.device_name = cur.name;
            if (verbose) std::printf("[Beken-Passive] %04X:%04X id=0x%02X -> %d%% chg=%d\n", info.vid, info.pid, cur.dev_id, cur.pct, cur.chg ? 1 : 0);
            return res;
        }
        first = cur;
    }

    // 若窗口内只来得及收到 1 帧且不是可疑的未知型号假 100%，仍予以采纳
    if (have_first && (first.pct != 100 || !first.name.empty())) {
        res.ok = true;
        if (first.pct >= 0) res.percent = static_cast<uint8_t>(first.pct);
        res.charging = first.chg;
        if (!first.name.empty()) res.device_name = first.name;
    }
    return res;
}

// ---------------------------------------------------------------------------
// 4. Airoha RACE 通用无线耳机引擎（Audeze Maxwell / AKG N9 / Skullcandy / ENDORFY Viro / Barracuda X 0552 / Turtle Beach 500）
// ---------------------------------------------------------------------------
ProtocolQueryResult run_airoha_race(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    constexpr uint8_t kInReport = 0x07;
    constexpr uint8_t kReq[10] = {0x06, 0x07, 0x80, 0x05, 0x5A, 0x03, 0x00, 0xD6, 0x0C, 0x00};

    auto exchange = [&]() -> int {
        std::vector<uint8_t> last, cur;
        for (int i = 0; i < 32; ++i) {
            if (!dev.get_input_report(cur, kInReport, 62)) break;
            bool empty = (cur.size() < 2 || cur[1] == 0);
            bool same = (cur == last);
            last = cur;
            if (empty || same) break;
        }
        std::array<uint8_t, 62> pkt{};
        std::memcpy(pkt.data(), kReq, sizeof(kReq));
        if (!dev.write(pkt, 200)) return -1;

        std::vector<uint8_t> stream;
        bool fed = false;
        for (int attempt = 0; attempt < 12; ++attempt) {
            Sleep(60);
            if (!dev.get_input_report(cur, kInReport, 62)) continue;
            if (cur == last && (fed || attempt + 1 < 12)) continue;
            fed = true;
            last = cur;
            if (cur.size() < 4 || cur[0] != kInReport) continue;
            size_t avail = std::min<size_t>(cur.size() - 3, cur[1]);
            stream.insert(stream.end(), cur.begin() + 3, cur.begin() + static_cast<std::ptrdiff_t>(3 + avail));

            while (!stream.empty()) {
                auto it = std::find(stream.begin(), stream.end(), 0x05);
                if (it == stream.end()) { stream.clear(); break; }
                if (it != stream.begin()) stream.erase(stream.begin(), it);
                if (stream.size() < 4) break;
                size_t flen = static_cast<size_t>(stream[2]) | (static_cast<size_t>(stream[3]) << 8);
                if (flen > 256) { stream.erase(stream.begin()); continue; }
                if (stream.size() < 4 + flen) break;
                if (stream[1] == 0x5D && flen >= 5 &&
                    stream[4] == 0xD6 && stream[5] == 0x0C && stream[6] == 0x00 && stream[8] <= 100) {
                    return static_cast<int>(stream[8]);
                }
                stream.erase(stream.begin(), stream.begin() + static_cast<std::ptrdiff_t>(4 + flen));
            }
        }
        return -1;
    };

    int pct = exchange();
    if (pct < 0) pct = exchange();
    if (pct >= 0 && pct <= 100) {
        res.ok = true;
        res.percent = static_cast<uint8_t>(pct);
        if (verbose) std::printf("[Airoha-RACE] %04X:%04X -> %d%%\n", info.vid, info.pid, pct);
    }
    return res;
}

// ---------------------------------------------------------------------------
// 5. CompX 分集合引擎 compx_split（Endgame XM2we/OP1we / iRocks / Dareu / Redragon Areson）
//    FF02:0002 SetFeature(08 04 .. sum=0x55) + FF01 Input(09 04 00 .. [6]=lvl [7]=chg)
// ---------------------------------------------------------------------------
ProtocolQueryResult run_compx_split(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    auto siblings = HidDevice::enumerate(info.vid, info.pid);

    std::wstring cmd_path, in_path;
    for (const auto& s : siblings) {
        if (!info.container_id.empty() && !s.container_id.empty() && s.container_id != info.container_id) continue;
        if (s.usage_page == 0xFF02 && s.usage == 0x0002 && s.feature_report_len >= 17 && cmd_path.empty()) {
            cmd_path = s.path;
        }
        if (s.usage_page == 0xFF01 && s.input_report_len >= 17 && in_path.empty()) {
            in_path = s.path;
        }
    }
    if (cmd_path.empty() || in_path.empty()) return res;

    HidDevice rx, tx;
    if (!rx.open(in_path, false) && !rx.open(in_path, true)) return res;
    if (!tx.open_features_only(cmd_path) && !tx.open(cmd_path, true)) return res;

    std::array<uint8_t, 17> req{};
    req[0] = 0x08;
    req[1] = 0x04;
    req[16] = 0x49; // 0x55 - (0x08 + 0x04)

    const bool is_areson_10 = (info.vid == 0x25A7 && info.pid != 0xFA99);
    const bool is_xtrfy = (info.vid == 0x25A7 && info.pid == 0xFA99);

    std::vector<uint8_t> r;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (attempt > 0) Sleep(180);
        rx.flush_input(8);
        if (!tx.set_feature_len(req, 17)) return res;

        DWORD dl = GetTickCount() + 900u;
        while (GetTickCount() < dl) {
            size_t n = rx.read(r, std::min<DWORD>(dl - GetTickCount(), 250u));
            if (n < 8) continue;

            if (is_areson_10) {
                if (n < 17) continue;
                uint8_t s = 0;
                for (size_t i = 0; i < 17; ++i) s = static_cast<uint8_t>(s + r[i]);
                if (s != 0x55 || r[0] != 0x09 || r[1] != 0x04 || r[2] != 0x00 || r[6] > 10) continue;
                uint8_t pct = static_cast<uint8_t>(r[6] * 10u);
                bool chg = (r[7] != 0);
                if (pct == 0 && !chg) continue;
                res.ok = true;
                res.percent = pct;
                res.charging = chg;
                if (verbose) std::printf("[CompX-Split/Areson] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, pct, chg ? 1 : 0);
                return res;
            }

            if (r[0] == 0x09 && r[1] == 0x04 && r[2] == 0x00) {
                uint8_t lvl = r[6];
                bool chg = (r[7] != 0);
                if (is_xtrfy && n >= 17) {
                    uint8_t s = 0;
                    for (size_t i = 0; i < 17; ++i) s = static_cast<uint8_t>(s + r[i]);
                    if (s == 0x55 && lvl <= 10) lvl = static_cast<uint8_t>(lvl * 10u);
                }
                if (lvl <= 100 && (lvl > 0 || chg)) {
                    res.ok = true;
                    res.percent = lvl;
                    res.charging = chg;
                    if (verbose) std::printf("[CompX-Split] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, lvl, chg ? 1 : 0);
                    return res;
                }
            } else if (is_xtrfy && r[0] == 0x04 && n >= 7 && r[5] >= 1 && r[5] <= 100 && r[6] <= 1) {
                res.ok = true;
                res.percent = r[5];
                res.charging = (r[6] != 0);
                return res;
            }
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 6. 八位堂 8BitDo 全系引擎（D-Input 被动 / Ultimate 2 & 2C / Ultimate 3C+ / Retro 87 & 108）
// ---------------------------------------------------------------------------
ProtocolQueryResult run_eightbitdo(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;

    // 6A. D-Input / BT 被动流（UP=0001 U=0004/0005）：Pro 3 / Ultimate 2 / 3-mode / 2C
    if (info.usage_page == 0x0001 && (info.usage == 0x0004 || info.usage == 0x0005)) {
        HidDevice dev;
        if (info.pid == 0x6009) {
            if (!dev.open(info.path, true) && !dev.open(info.path, false)) return res;
            std::vector<uint8_t> wake;
            dev.get_feature(wake, 0x06); // Pro 3 需先读 Feature 06 才上报电量
        } else {
            if (!dev.open(info.path, false)) return res;
        }
        const size_t min_len = (info.pid == 0x6012) ? 34u : 15u;
        DWORD dl = GetTickCount() + 650u;
        std::vector<uint8_t> r;
        while (GetTickCount() < dl) {
            size_t n = dev.read(r, std::min<DWORD>(dl - GetTickCount(), 220u));
            if (n < min_len) continue;
            if (r[0] != 0x01 && r[0] != 0x04) continue;
            uint8_t lvl = r[14] & 0x7Fu;
            if (lvl >= 1 && lvl <= 100) {
                res.ok = true;
                res.percent = lvl;
                res.charging = ((r[14] & 0x80u) != 0) && (lvl < 100);
                if (verbose) std::printf("[8BitDo-DInput] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, lvl, res.charging ? 1 : 0);
                return res;
            }
        }
        return res;
    }

    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    // 6B. Retro 108 键盘（5201 / 5209 / 520A, UP=008C, 33B: 52 06 -> [0]==B1|54 [1]==06 [11]=pct）
    if (info.usage_page == 0x008C) {
        std::array<uint8_t, 33> req{};
        req[0] = 0x52; req[1] = 0x06;
        dev.flush_input(4);
        if (!dev.write(req, 200)) return res;
        std::vector<uint8_t> r;
        for (int t = 0; t < 5; ++t) {
            if (dev.read(r, 180) < 33) break;
            if ((r[0] == 0xB1 || r[0] == 0x54) && r[1] == 0x06 && r[11] <= 100) {
                if (r[11] == 0) continue;
                res.ok = true;
                res.percent = r[11];
                if (verbose) std::printf("[8BitDo-Retro108] %04X:%04X -> %u%%\n", info.vid, info.pid, r[11]);
                return res;
            }
        }
        return res;
    }

    // 6C. Retro 87 键盘（202E / 2028, UP=FFA0, 64B: 81 04 0B 链检 + 81 04 0A 电量 [10]）
    if (info.usage_page == 0xFFA0 && (info.pid == 0x202E || info.pid == 0x2028)) {
        std::array<uint8_t, 64> link_req{};
        link_req[0] = 0x81; link_req[1] = 0x04; link_req[2] = 0x0B;
        dev.flush_input(4);
        if (dev.write(link_req, 180)) {
            std::vector<uint8_t> lr;
            for (int t = 0; t < 4; ++t) {
                if (dev.read(lr, 140) < 3) break;
                if (lr[0] == 0x02 && lr[1] == 0x04) {
                    if (lr[2] == 0xC0) return res;
                    if (lr.size() >= 11 && lr[2] == 0x03 && lr[3] == 0x0B) {
                        if (lr[10] == 0) return res;
                        break;
                    }
                }
            }
        }
        std::array<uint8_t, 64> req{};
        req[0] = 0x81; req[1] = 0x04; req[2] = 0x0A;
        dev.flush_input(4);
        if (!dev.write(req, 180)) return res;
        std::vector<uint8_t> r;
        for (int t = 0; t < 5; ++t) {
            if (dev.read(r, 150) < 11) break;
            if (r[0] == 0x02 && r[1] == 0x04) {
                if (r[2] == 0xC0) return res;
                if (r[2] == 0x03 && r[3] == 0x0A && r[10] <= 100 && r[10] > 0) {
                    res.ok = true;
                    res.percent = r[10];
                    if (verbose) std::printf("[8BitDo-Retro87] %04X:%04X -> %u%%\n", info.vid, info.pid, r[10]);
                    return res;
                }
            }
        }
        return res;
    }

    // 6D. Ultimate 3C+（2069, UP=FFA0, 64B: 81 85 C0 -> 02 <04|05> .. C0 .. 2E .. [21]）
    if (info.usage_page == 0xFFA0 && info.pid == 0x2069) {
        std::array<uint8_t, 64> req{};
        req[0] = 0x81; req[1] = 0x85; req[2] = 0xC0;
        for (int attempt = 0; attempt < 2; ++attempt) {
            dev.flush_input(4);
            if (!dev.write(req, 200)) break;
            std::vector<uint8_t> r;
            for (int t = 0; t < 5; ++t) {
                if (dev.read(r, 160) < 22) break;
                if (r[0] == 0x02 && (r[1] == 0x04 || r[1] == 0x05) &&
                    r[4] == 0xC0 && r[6] == 0x2E && r[21] >= 1 && r[21] <= 100) {
                    res.ok = true;
                    res.percent = r[21];
                    if (verbose) std::printf("[8BitDo-3C+] %04X:%04X -> %u%%\n", info.vid, info.pid, r[21]);
                    return res;
                }
            }
        }
        return res;
    }

    // 6E. Ultimate 2 / 2C / Pro 2（310B / 3106 / 310A, UP=FF7A/FFA0, 64B: 81 04 21 01 00 00 06 -> [18]）
    std::array<uint8_t, 64> req{};
    constexpr uint8_t kU2[7] = {0x81, 0x04, 0x21, 0x01, 0x00, 0x00, 0x06};
    std::memcpy(req.data(), kU2, sizeof(kU2));
    dev.flush_input(4);
    if (!dev.write(req, 200)) return res;
    std::vector<uint8_t> r;
    for (int t = 0; t < 6; ++t) {
        if (dev.read(r, 150) < 19) break;
        if (r[0] == 0x02 && r[1] == 0x04 && r[2] == 0x04 && r[3] == 0x00 &&
            r[4] == 0x21 && r[5] == 0x01 && r[18] >= 1 && r[18] <= 100) {
            res.ok = true;
            res.percent = r[18];
            if (verbose) std::printf("[8BitDo-U2] %04X:%04X -> %u%%\n", info.vid, info.pid, r[18]);
            return res;
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 7. 墨将 BIGBIG WON / MOJHON A5 协议（413D:2104 / E2B7:122C, FF7A:0001, 65B）
// ---------------------------------------------------------------------------
ProtocolQueryResult run_bigbigwon_a5(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    auto ask_a5 = [&](uint8_t cmd, std::vector<uint8_t>& frame_out) -> bool {
        uint8_t sum = static_cast<uint8_t>((0xA5u + 0x04u + cmd) & 0xFFu);
        std::array<uint8_t, 65> pkt{};
        pkt[0] = 0x00; pkt[1] = 0xA5; pkt[2] = 0x04; pkt[3] = cmd; pkt[4] = sum;
        dev.flush_input(6);
        if (!dev.write(pkt, 200)) {
            std::array<uint8_t, 64> p2{};
            p2[0] = 0xA5; p2[1] = 0x04; p2[2] = cmd; p2[3] = sum;
            if (!dev.write(p2, 200)) return false;
        }
        DWORD dl = GetTickCount() + 700u;
        std::vector<uint8_t> r;
        while (GetTickCount() < dl) {
            size_t n = dev.read(r, std::min<DWORD>(dl - GetTickCount(), 200u));
            if (n < 4) continue;
            size_t off = (r[0] == 0x00 && n >= 5 && r[1] == 0xA5) ? 1u : 0u;
            if (r[off] != 0xA5 || off + 2 >= n) continue;
            size_t flen = r[off + 1];
            if (flen < 4 || off + flen > n) continue;
            uint8_t cs = 0;
            for (size_t i = 0; i + 1 < flen; ++i) cs = static_cast<uint8_t>(cs + r[off + i]);
            if (cs != r[off + flen - 1] || r[off + 2] != cmd) continue;
            frame_out.assign(r.begin() + static_cast<std::ptrdiff_t>(off),
                             r.begin() + static_cast<std::ptrdiff_t>(off + flen));
            return true;
        }
        return false;
    };

    std::vector<uint8_t> f;
    if (!ask_a5(0x04, f) || f.size() < 6 || f[3] > 100) return res;
    if (f[3] == 0 && f[4] != 1) return res;
    res.ok = true;
    res.percent = f[3];
    res.charging = (f[4] == 1);

    std::vector<uint8_t> mf;
    if (ask_a5(0xE2, mf) && mf.size() >= 6) {
        std::string nm;
        for (size_t i = 4; i + 1 < mf.size(); ++i) {
            if (mf[i] >= 0x21 && mf[i] <= 0x7E) nm.push_back(static_cast<char>(mf[i]));
        }
        while (!nm.empty() && !std::isalnum(static_cast<unsigned char>(nm.back()))) nm.pop_back();
        if (!nm.empty()) res.device_name = "BIGBIG WON " + nm;
    }
    if (verbose) {
        std::printf("[BIGBIGWON-A5] %04X:%04X (%s) -> %u%% chg=%d\n",
                    info.vid, info.pid, res.device_name.c_str(), *res.percent, res.charging ? 1 : 0);
    }
    return res;
}

// ---------------------------------------------------------------------------
// 8. Nordic 0xA1 校验鼠标引擎（Waizowl / Darmoshark / Keychron M3 4K D038, FF0A:0001, 65B）
// ---------------------------------------------------------------------------
ProtocolQueryResult run_nordic_a1(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    const bool pad_rid0 = (dev.output_report_len() == 65);
    const uint8_t hdrs[2] = {0x41, 0x01};

    for (uint8_t hdr : hdrs) {
        std::vector<uint8_t> pkt(pad_rid0 ? 65u : 64u, 0);
        size_t o = pad_rid0 ? 1u : 0u;
        pkt[o + 0] = hdr;
        pkt[o + 1] = 0x00;
        pkt[o + 2] = 0x00;
        pkt[o + 3] = 0x81;
        pkt[o + 4] = 0x01;
        uint32_t sum = 0;
        for (size_t i = 0; i < 63; ++i) sum += pkt[o + i];
        pkt[o + 63] = static_cast<uint8_t>((0xA1u - (sum & 0xFFu)) & 0xFFu);

        dev.flush_input(4);
        if (!dev.write(pkt, 200)) continue;

        std::vector<uint8_t> r;
        for (int t = 0; t < 5; ++t) {
            size_t n = dev.read(r, 180);
            if (n < 12) break;
            size_t ro = (r[0] == 0x00 && n >= 13 && ((r[1] & 0x3Fu) == 0x01u) && (r[4] == 0x01 || r[4] == 0x8C)) ? 1u : 0u;
            if (ro + 12 > n) continue;
            const uint8_t* d = r.data() + ro;
            if ((d[0] & 0x3Fu) != 0x01u || (d[3] != 0x01u && d[3] != 0x8Cu)) continue;

            const bool is_v2 = (d[3] == 0x01u) &&
                               ((d[6] == 0x15 && d[7] == 0x19) ||
                                (d[6] == 0x2D && d[7] == 0x36) ||
                                (d[6] == 0xDA && d[7] == 0x0B) ||
                                (d[6] == 0x8A && d[7] == 0x24) ||
                                (d[6] == 0x34 && d[7] == 0x34) ||
                                (d[6] > 100 && d[11] <= 100) ||
                                (d[6] == 0 && d[10] <= 3 && d[11] >= 1 && d[11] <= 100));
            uint8_t pct = is_v2 ? d[11] : d[6];
            uint8_t raw_st = is_v2 ? d[10] : d[5];
            if (pct > 100) continue;
            if (pct == 0 && raw_st != 1) continue;

            res.ok = true;
            res.percent = pct;
            res.charging = (raw_st == 1);
            if (verbose) std::printf("[Nordic-A1] %04X:%04X hdr=0x%02X -> %u%% chg=%d\n", info.vid, info.pid, hdr, pct, res.charging ? 1 : 0);
            return res;
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 9. PMO RDR 3 步会话键盘引擎（Wave 75 / Aurora 80 / P75 / 80 + URX Core75 VIA 回退）
//    严格执行 AA 10 开会话 -> AA 30 读电 -> 必发 AA 11 关会话
// ---------------------------------------------------------------------------
ProtocolQueryResult run_pmo_rdr(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    const size_t out_len = (dev.output_report_len() == 65) ? 65u : 33u;
    const uint8_t payload_len = static_cast<uint8_t>(out_len - 1u - 8u); // 33B->0x18, 65B->0x38
    const std::string prod_low = to_lower_ascii(wide_to_utf8(info.product));
    const bool prefer_via = (prod_low.find("urx") != std::string::npos ||
                             prod_low.find("core75") != std::string::npos);

    auto make_frame = [&](std::initializer_list<uint8_t> bytes) {
        std::vector<uint8_t> f(out_len, 0);
        size_t i = 1;
        for (uint8_t b : bytes) {
            if (i < f.size()) f[i++] = b;
        }
        return f;
    };

    auto ask_echo = [&](const std::vector<uint8_t>& req, std::initializer_list<uint8_t> echo,
                        std::vector<uint8_t>& out, DWORD ms) -> bool {
        dev.flush_input(4);
        if (!dev.write(req, 200)) return false;
        DWORD dl = GetTickCount() + ms;
        std::vector<uint8_t> r;
        while (GetTickCount() < dl) {
            size_t n = dev.read(r, std::min<DWORD>(dl - GetTickCount(), 220u));
            if (n < echo.size() + 3) continue;
            size_t off = (r[0] == 0x00 && n >= echo.size() + 4) ? 1u : 0u;
            bool ok = true;
            size_t k = 0;
            for (uint8_t e : echo) {
                if (off + k >= n || r[off + k] != e) { ok = false; break; }
                ++k;
            }
            if (ok) {
                out.assign(r.begin() + static_cast<std::ptrdiff_t>(off), r.end());
                return true;
            }
        }
        return false;
    };

    auto try_via = [&]() -> bool {
        auto req = make_frame({0x08, 0x00, 0x07});
        std::vector<uint8_t> r;
        for (int a = 0; a < 2; ++a) {
            if (ask_echo(req, {0x08, 0x00, 0x07}, r, 450u) && r.size() >= 4 && r[3] >= 1 && r[3] <= 100) {
                res.ok = true;
                res.percent = r[3];
                if (verbose) std::printf("[PMO-VIA] %04X:%04X -> %u%%\n", info.vid, info.pid, r[3]);
                return true;
            }
        }
        return false;
    };

    auto try_pmo = [&]() -> bool {
        auto f_start = make_frame({0xAA, 0x10, 0x00, 0x00, payload_len});
        auto f_batt  = make_frame({0xAA, 0x30, 0x00, 0x00, 0x18});
        auto f_stop  = make_frame({0xAA, 0x11, 0x00, 0x00, payload_len});

        std::vector<uint8_t> r_start;
        bool started = ask_echo(f_start, {0xAA, 0x10, 0x00, 0x00}, r_start, 500u);
        if (!started) started = ask_echo(f_start, {0xAA, 0x10, 0x00, 0x00}, r_start, 500u);
        if (!started || r_start.size() <= 8 || r_start[7] != 0x55) {
            dev.write(f_stop, 120);
            return false;
        }

        // 无论后续读电是否成功，均必须发送 AA 11 释放 PMO 会话
        std::vector<uint8_t> r_bat;
        bool got_bat = ask_echo(f_batt, {0xAA, 0x30, 0x00, 0x00}, r_bat, 550u);
        std::vector<uint8_t> r_stop;
        ask_echo(f_stop, {0xAA, 0x11, 0x00, 0x00}, r_stop, 350u);

        if (got_bat && r_bat.size() > 8 && r_bat[7] == 0x55 && r_bat[8] >= 1 && r_bat[8] <= 100) {
            res.ok = true;
            res.percent = r_bat[8];
            if (r_bat.size() > 9 && (r_bat[9] == 1 || r_bat[9] == 2)) {
                res.charging = (r_bat[9] == 1);
            }
            if (r_start.size() > 12 &&
                (static_cast<uint16_t>(r_start[9]) | (static_cast<uint16_t>(r_start[10]) << 8)) == 0x36B0u) {
                uint16_t ppid = static_cast<uint16_t>(r_start[11]) | (static_cast<uint16_t>(r_start[12]) << 8);
                if (ppid == 0x3009) res.device_name = "PMO WAVE 75";
                else if (ppid == 0x3004) res.device_name = "PMO Aurora 80";
                else if (ppid == 0x302B) res.device_name = "PMO P75";
                else if (ppid == 0x3012) res.device_name = "PMO 80";
            }
            if (verbose) std::printf("[PMO-RDR] %04X:%04X (%s) -> %u%%\n", info.vid, info.pid, res.device_name.c_str(), *res.percent);
            return true;
        }
        return false;
    };

    if (prefer_via) {
        if (try_via()) return res;
        try_pmo();
    } else {
        if (try_pmo()) return res;
        try_via();
    }
    return res;
}

// ---------------------------------------------------------------------------
// 10. ATK BitMouse 引擎（373B, FF05:0001, 64B Report 0x08）
// ---------------------------------------------------------------------------
ProtocolQueryResult run_atk_bitmouse(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    auto ask_cmd = [&](uint8_t tgt, uint8_t cmd, uint8_t& val) -> bool {
        std::array<uint8_t, 64> req{};
        req[0] = 0x08; req[1] = 0x7D; req[2] = 0x72; req[3] = 0x02;
        req[4] = 0x00; req[5] = tgt;  req[6] = cmd;  req[7] = 0x01;
        dev.flush_input(4);
        if (!dev.write(req, 180)) return false;
        DWORD dl = GetTickCount() + 450u;
        std::vector<uint8_t> r;
        while (GetTickCount() < dl) {
            if (dev.read(r, std::min<DWORD>(dl - GetTickCount(), 160u)) < 8) continue;
            if (r[0] == 0x08 && r[1] == 0x72 && r[2] == 0x00 && r[5] == cmd && r[6] == 0x01) {
                val = r[7];
                return true;
            }
        }
        return false;
    };

    const uint8_t tgts[2] = {
        (info.pid == 0x1154) ? static_cast<uint8_t>(0x00) : static_cast<uint8_t>(0x01),
        (info.pid == 0x1154) ? static_cast<uint8_t>(0x01) : static_cast<uint8_t>(0x00),
    };
    for (uint8_t tgt : tgts) {
        uint8_t lvl = 0;
        if (ask_cmd(tgt, 0x07, lvl) && lvl >= 1 && lvl <= 100) {
            res.ok = true;
            res.percent = lvl;
            uint8_t st = 0;
            if (tgt == 0x00 && ask_cmd(tgt, 0x08, st) && st == 0x02) {
                res.charging = true;
            } else if (ask_cmd(tgt, 0x0F, st) && (st == 0x01 || st == 0x3B)) {
                res.charging = true;
            }
            if (verbose) std::printf("[ATK-BitMouse] %04X:%04X tgt=%u -> %u%% chg=%d\n", info.vid, info.pid, tgt, lvl, res.charging ? 1 : 0);
            return res;
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 11. ATK Holtek / MADLIONS 引擎（373B, FF10:0001: SetFeature(00 82) -> Input 82 .. [8]/[9]）
// ---------------------------------------------------------------------------
ProtocolQueryResult run_atk_holtek(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    const bool is_wired = (info.pid == 0x10D8 || info.pid == 0x112D || info.pid == 0x10EC);
    dev.flush_input(6);
    const uint8_t req[2] = {0x00, 0x82};
    if (!dev.set_feature(req)) return res;

    DWORD dl = GetTickCount() + 650u;
    std::vector<uint8_t> r;
    while (GetTickCount() < dl) {
        size_t n = dev.read(r, std::min<DWORD>(dl - GetTickCount(), 220u));
        if (n < 10) continue;
        size_t off = (r[0] == 0x00 && n >= 11 && r[1] == 0x82) ? 1u : 0u;
        if (off + 10 > n || r[off] != 0x82) continue;
        if (!is_wired && r[off + 9] == 0) return res;
        uint8_t pct = r[off + 8] & 0x7Fu;
        if (pct >= 1 && pct <= 100) {
            res.ok = true;
            res.percent = pct;
            res.charging = (r[off + 8] & 0x80u) != 0;
            if (verbose) std::printf("[ATK-Holtek] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, pct, res.charging ? 1 : 0);
            return res;
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 12. JBL Quantum 无线耳机引擎（0ECB: HIDV1 零写入 GetFeature 68/49 + HIDV3 FF12）
// ---------------------------------------------------------------------------
ProtocolQueryResult run_jbl_quantum(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;

    // 12A. HIDV3（Quantum 520 / 650 / 850 / 950, UP=FF12）
    if (info.usage_page == 0xFF12) {
        HidDevice dev;
        if (!dev.open(info.path, true)) return res;
        constexpr uint8_t kReq[11] = {0x88, 0x00, 0xDD, 0x01, 0x00, 0x01, 0x00, 0x02, 0x00, 0x0D, 0x00};
        dev.flush_input(6);
        if (!dev.set_feature(kReq)) return res;
        DWORD dl = GetTickCount() + 800u;
        std::vector<uint8_t> r;
        while (GetTickCount() < dl) {
            size_t n = dev.read(r, std::min<DWORD>(dl - GetTickCount(), 220u));
            if (n < 16) continue;
            if (r[0] != 0x86 || r[1] != 0x00 || r[2] != 0xDD || r[3] != 0x01 ||
                r[4] != 0x00 || r[5] != 0x01 || (r[10] & 0x80u) != 0) continue;
            if (r[11] != 0x0D || r[12] != 0x00 || (r[13] == 0 && r[14] == 0)) continue;
            uint8_t pct = r[15] & 0x7Fu;
            if (pct <= 100 && (pct > 0 || (r[15] & 0x80u) != 0)) {
                res.ok = true;
                res.percent = pct;
                res.charging = (r[15] & 0x80u) != 0;
                if (verbose) std::printf("[JBL-HIDV3] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, pct, res.charging ? 1 : 0);
                return res;
            }
        }
        return res;
    }

    // 12B. HIDV1（Quantum 350 / 360 / 610 / 810 / 910, 零写入只读 GetFeature 0x68 & 0x49）
    HidDevice dev;
    if (!dev.open_features_only(info.path) && !dev.open(info.path, false)) return res;
    std::vector<uint8_t> link, bat;
    if (!dev.get_feature(link, 0x68) || link.size() < 2 || link[0] != 0x68 || link[1] != 0x01) {
        return res;
    }
    if (dev.get_feature(bat, 0x49) && bat.size() >= 2 && bat[0] == 0x49 && bat[1] <= 100) {
        res.ok = true;
        res.percent = bat[1];
        if (verbose) std::printf("[JBL-HIDV1] %04X:%04X -> %u%%\n", info.vid, info.pid, bat[1]);
    }
    return res;
}

// ---------------------------------------------------------------------------
// 13. Jabra GN Protocol (GNP) 引擎（0B0E: Link 380 / Link 390 / USB 有线耳机）
// ---------------------------------------------------------------------------
ProtocolQueryResult run_jabra_gnp(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open(info.path, true)) return res;

    static std::atomic<uint8_t> seq_ctr{0x20};
    const uint8_t target_addr = (info.pid >= 0x2517 && info.pid <= 0x2548) ? 0x08u : 0x04u;

    auto gnp_get = [&](uint8_t cmd, uint8_t sub, std::vector<uint8_t>& payload, bool& nak) -> bool {
        nak = false;
        uint8_t seq = seq_ctr.fetch_add(1, std::memory_order_relaxed);
        std::array<uint8_t, 64> req{};
        req[0] = 0x05; req[1] = target_addr; req[2] = 0x00; req[3] = seq;
        req[4] = 0x46; req[5] = cmd; req[6] = sub;
        dev.flush_input(4);
        if (!dev.write(req, 240)) return false;

        DWORD dl = GetTickCount() + 650u;
        std::vector<uint8_t> r;
        while (GetTickCount() < dl) {
            size_t n = dev.read(r, std::min<DWORD>(dl - GetTickCount(), 220u));
            if (n < 7) continue;
            if (r[0] != 0x05 || r[1] != 0x00 || r[2] != target_addr || r[3] != seq || (r[4] >> 6) != 3u) continue;
            if (r[5] == 0xFE) { nak = true; return false; }
            size_t plen = r[4] & 0x3Fu;
            if (r[5] != cmd || r[6] != sub || plen < 6 || plen + 1 > n) continue;
            payload.assign(r.begin() + 7, r.begin() + static_cast<std::ptrdiff_t>(plen + 1));
            return true;
        }
        return false;
    };

    std::vector<uint8_t> pay;
    bool nak = false;
    if (!gnp_get(0x12, 0x02, pay, nak) || pay.size() < 2) return res;
    uint8_t flags = pay[0];
    uint8_t pct   = pay[1];
    if (pct > 100) return res;
    res.ok = true;
    res.percent = pct;
    res.charging = (flags & 0x01u) != 0;

    // 顺带查询真实耳机名称（02 00）
    std::vector<uint8_t> npay;
    bool nnak = false;
    if (gnp_get(0x02, 0x00, npay, nnak) && !npay.empty()) {
        size_t start = 0, len = npay.size();
        if (npay[0] > 0 && static_cast<size_t>(npay[0]) < npay.size()) {
            start = 1;
            len = npay[0];
        }
        std::string nm;
        for (size_t i = 0; i < len; ++i) {
            uint8_t c = npay[start + i];
            if (c == 0) break;
            if (c >= 0x20 && c < 0x7F) nm.push_back(static_cast<char>(c));
        }
        if (!nm.empty()) res.device_name = nm;
    }
    if (verbose) std::printf("[Jabra-GNP] %04X:%04X (%s) -> %u%% chg=%d\n", info.vid, info.pid, res.device_name.c_str(), pct, res.charging ? 1 : 0);
    return res;
}

// ---------------------------------------------------------------------------
// 14. SXS-W910 / Yixintong 方案（B6A4 / 36A4 / B832, FF01:0001, 41B Feature 0x06）
// ---------------------------------------------------------------------------
ProtocolQueryResult run_sxs_w910(const HidDeviceInfo& info, bool verbose) {
    ProtocolQueryResult res;
    HidDevice dev;
    if (!dev.open_features_only(info.path) && !dev.open(info.path, true)) return res;

    static std::atomic<uint8_t> seq_ctr{1};
    const uint8_t seq = seq_ctr.fetch_add(1, std::memory_order_relaxed);
    const uint8_t sel = (info.vid == 0xB832) ? 0x10u : ((info.vid == 0xB6A4 && info.pid == 0x4101) ? 0x01u : 0x00u);
    const bool cable = (info.pid == 0x4000 || info.pid == 0x4100 || info.pid == 0x4080 || info.pid == 0x0010);

    std::array<uint8_t, 9> req = {0x06, 0x00, sel, 0x81, seq, 0x00, 0x00, 0x00, 0x03};
    if (!dev.set_feature(req)) return res;

    const int polls = (sel == 0x10) ? 8 : 4;
    std::vector<uint8_t> r;
    for (int i = 0; i < polls; ++i) {
        Sleep(50);
        if (!dev.get_feature(r, 0x06) || r.size() < 12) continue;
        if (std::memcmp(r.data(), req.data(), req.size()) != 0) continue;
        if (r[9] != 0x01 && !cable) continue;
        uint8_t pct = r[10] & 0x7Fu;
        if (pct >= 1 && pct <= 100) {
            res.ok = true;
            res.percent = pct;
            res.charging = (r[10] & 0x80u) != 0;
            if (verbose) std::printf("[SXS-W910] %04X:%04X -> %u%% chg=%d\n", info.vid, info.pid, pct, res.charging ? 1 : 0);
            return res;
        }
    }
    return res;
}

} // namespace bl::engines_ext
