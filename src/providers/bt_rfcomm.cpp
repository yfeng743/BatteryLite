#include "providers/bt_rfcomm.hpp"

#include "core/win_sync.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace bl::providers {

namespace {

#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif

// ---------------------------------------------------------------------------
// 1. 纯动态加载 System32\ws2_32.dll（零静态链接，未连接目标耳机时不加载）
// ---------------------------------------------------------------------------
using BtSocket = uintptr_t;
constexpr BtSocket kInvalidBtSocket = ~static_cast<BtSocket>(0);
constexpr int kAfBth = 32;
constexpr int kSockStream = 1;
constexpr int kBthProtoRfcomm = 3;
constexpr int kSolSocket = 0xFFFF;
constexpr int kSoSndTimeo = 0x1005;
constexpr int kSoRcvTimeo = 0x1006;

#pragma pack(push, 1)
struct SockAddrBth {
    USHORT addressFamily;
    ULONGLONG btAddr;
    GUID serviceClassId;
    ULONG port;
};
#pragma pack(pop)
static_assert(sizeof(SockAddrBth) == 30, "SOCKADDR_BTH must be 30 bytes");

struct WsaDataRaw {
    uint8_t pad[512];
};

using FnWsaStartup  = int (WINAPI*)(WORD, WsaDataRaw*);
using FnSocket      = BtSocket (WINAPI*)(int, int, int);
using FnConnect     = int (WINAPI*)(BtSocket, const void*, int);
using FnSend        = int (WINAPI*)(BtSocket, const char*, int, int);
using FnRecv        = int (WINAPI*)(BtSocket, char*, int, int);
using FnSetSockOpt  = int (WINAPI*)(BtSocket, int, int, const char*, int);
using FnCloseSocket = int (WINAPI*)(BtSocket);

struct Ws2Api {
    HMODULE mod = nullptr;
    FnWsaStartup  wsa_startup = nullptr;
    FnSocket      sock = nullptr;
    FnConnect     connect = nullptr;
    FnSend        send = nullptr;
    FnRecv        recv = nullptr;
    FnSetSockOpt  setsockopt = nullptr;
    FnCloseSocket closesocket = nullptr;
    bool loaded = false;
    bool ready = false;
};

const Ws2Api& ws2_api() {
    static Ws2Api api;
    static WinMutex mtx;
    WinLockGuard lk(mtx);
    if (!api.loaded) {
        api.loaded = true;
        api.mod = LoadLibraryExW(L"ws2_32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (api.mod) {
            api.wsa_startup = reinterpret_cast<FnWsaStartup>(reinterpret_cast<void*>(GetProcAddress(api.mod, "WSAStartup")));
            api.sock        = reinterpret_cast<FnSocket>(reinterpret_cast<void*>(GetProcAddress(api.mod, "socket")));
            api.connect     = reinterpret_cast<FnConnect>(reinterpret_cast<void*>(GetProcAddress(api.mod, "connect")));
            api.send        = reinterpret_cast<FnSend>(reinterpret_cast<void*>(GetProcAddress(api.mod, "send")));
            api.recv        = reinterpret_cast<FnRecv>(reinterpret_cast<void*>(GetProcAddress(api.mod, "recv")));
            api.setsockopt  = reinterpret_cast<FnSetSockOpt>(reinterpret_cast<void*>(GetProcAddress(api.mod, "setsockopt")));
            api.closesocket = reinterpret_cast<FnCloseSocket>(reinterpret_cast<void*>(GetProcAddress(api.mod, "closesocket")));
            if (api.wsa_startup && api.sock && api.connect && api.send && api.recv && api.setsockopt && api.closesocket) {
                WsaDataRaw wd{};
                if (api.wsa_startup(0x0202, &wd) == 0) {
                    api.ready = true;
                }
            }
        }
    }
    return api;
}

class RfcommConn {
public:
    RfcommConn() = default;
    ~RfcommConn() { close(); }
    RfcommConn(const RfcommConn&) = delete;
    RfcommConn& operator=(const RfcommConn&) = delete;

    bool connect_uuid(uint64_t addr, const GUID& svc, DWORD timeout_ms = 3500) {
        return connect_impl(addr, svc, 0, timeout_ms);
    }

    bool connect_channel(uint64_t addr, ULONG ch, DWORD timeout_ms = 3500) {
        GUID zero{};
        return connect_impl(addr, zero, ch, timeout_ms);
    }

    void close() {
        if (s_ != kInvalidBtSocket) {
            const auto& api = ws2_api();
            if (api.closesocket) api.closesocket(s_);
            s_ = kInvalidBtSocket;
        }
    }

    bool send_all(const uint8_t* data, size_t len) {
        if (s_ == kInvalidBtSocket || !data || len == 0) return false;
        const auto& api = ws2_api();
        int sent = api.send(s_, reinterpret_cast<const char*>(data), static_cast<int>(len), 0);
        return sent == static_cast<int>(len);
    }

    bool recv_some(std::vector<uint8_t>& dst, DWORD timeout_ms) {
        if (s_ == kInvalidBtSocket) return false;
        const auto& api = ws2_api();
        DWORD t = (timeout_ms == 0) ? 1u : timeout_ms;
        api.setsockopt(s_, kSolSocket, kSoRcvTimeo, reinterpret_cast<const char*>(&t), sizeof(t));
        uint8_t tmp[512];
        int n = api.recv(s_, reinterpret_cast<char*>(tmp), static_cast<int>(sizeof(tmp)), 0);
        if (n <= 0) return false;
        dst.insert(dst.end(), tmp, tmp + n);
        return true;
    }

private:
    bool connect_impl(uint64_t addr, const GUID& svc, ULONG port, DWORD timeout_ms) {
        close();
        const auto& api = ws2_api();
        if (!api.ready || addr == 0) return false;
        BtSocket s = api.sock(kAfBth, kSockStream, kBthProtoRfcomm);
        if (s == kInvalidBtSocket) return false;
        api.setsockopt(s, kSolSocket, kSoSndTimeo, reinterpret_cast<const char*>(&timeout_ms), sizeof(timeout_ms));
        api.setsockopt(s, kSolSocket, kSoRcvTimeo, reinterpret_cast<const char*>(&timeout_ms), sizeof(timeout_ms));
        SockAddrBth sa{};
        sa.addressFamily = static_cast<USHORT>(kAfBth);
        sa.btAddr = addr;
        sa.serviceClassId = svc;
        sa.port = port;
        if (api.connect(s, &sa, static_cast<int>(sizeof(sa))) != 0) {
            api.closesocket(s);
            return false;
        }
        s_ = s;
        return true;
    }

    BtSocket s_ = kInvalidBtSocket;
};

// ---------------------------------------------------------------------------
// 2. 辅助函数与服务 UUID 定义
// ---------------------------------------------------------------------------
constexpr GUID kUuidHeyMelody    = {0x0000079A, 0xD102, 0x11E1, {0x9B, 0x23, 0x00, 0x02, 0x5B, 0x00, 0xA5, 0xA5}};
constexpr GUID kUuidSonyMdrV2    = {0x956C7B26, 0xD49A, 0x4BA8, {0xB0, 0x3F, 0xB1, 0x7D, 0x39, 0x3C, 0xB6, 0xE2}};
constexpr GUID kUuidSonyMdrV1    = {0x96CC203E, 0x5068, 0x46AD, {0xB3, 0x2D, 0xE3, 0x16, 0xF5, 0xE0, 0x69, 0xBA}};
constexpr GUID kUuidGalaxyBuds   = {0x2E73A4AD, 0x332D, 0x41FC, {0x90, 0xE2, 0x16, 0xBE, 0xF0, 0x65, 0x23, 0xF2}};
constexpr GUID kUuidGalaxyLegacy = {0x00001102, 0x0000, 0x1000, {0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB}};
constexpr GUID kUuidSpp          = {0x00001101, 0x0000, 0x1000, {0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB}};
constexpr GUID kUuidNothingEar   = {0xAEAC4A03, 0xDFF5, 0x498F, {0x84, 0x3A, 0x34, 0x48, 0x7C, 0xF1, 0x33, 0xEB}};

std::string to_lower_ascii(const std::wstring& w) {
    std::string out;
    out.reserve(w.size());
    for (wchar_t ch : w) {
        if (ch < 128) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

bool has_uuid(const BtRfcommDeviceInfo& dev, const char* upper_uuid) {
    for (const auto& u : dev.service_uuids) {
        if (u == upper_uuid) return true;
    }
    return false;
}

bool parse_guid_str(const std::string& s, GUID& out) {
    if (s.size() != 36) return false;
    unsigned int d1 = 0, d2 = 0, d3 = 0;
    unsigned int d4[8]{};
    if (std::sscanf(s.c_str(), "%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X",
                    &d1, &d2, &d3,
                    &d4[0], &d4[1], &d4[2], &d4[3], &d4[4], &d4[5], &d4[6], &d4[7]) != 11) {
        return false;
    }
    out.Data1 = d1;
    out.Data2 = static_cast<USHORT>(d2);
    out.Data3 = static_cast<USHORT>(d3);
    for (int i = 0; i < 8; ++i) out.Data4[i] = static_cast<BYTE>(d4[i]);
    return true;
}

bool is_audio_cod(uint32_t cod) {
    return cod == 0 || (((cod >> 8) & 0x1Fu) == 0x04u);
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

uint16_t crc16_modbus(const uint8_t* data, size_t len) {
    uint16_t crc = 0xFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 1u) ? static_cast<uint16_t>((crc >> 1) ^ 0xA001u)
                             : static_cast<uint16_t>(crc >> 1);
        }
    }
    return crc;
}

BtRfcommReading finalize_buds(std::optional<uint8_t> left, bool l_chg,
                              std::optional<uint8_t> right, bool r_chg,
                              std::optional<uint8_t> case_p, const char* proto) {
    BtRfcommReading r;
    r.left = left;
    r.right = right;
    r.case_pct = case_p;
    r.protocol = proto;
    if (left.has_value() && right.has_value()) {
        // 优先取在放电的耳机（若一耳在盒充另一耳佩戴），否则取两耳最低电量
        if (l_chg != r_chg) {
            r.percent = l_chg ? *right : *left;
            r.charging = false;
        } else {
            r.percent = std::min(*left, *right);
            r.charging = (l_chg && r_chg) && (r.percent < 100);
        }
        r.ok = true;
    } else if (left.has_value()) {
        r.percent = *left;
        r.charging = l_chg && (*left < 100);
        r.ok = true;
    } else if (right.has_value()) {
        r.percent = *right;
        r.charging = r_chg && (*right < 100);
        r.ok = true;
    } else if (case_p.has_value()) {
        r.percent = *case_p;
        r.charging = false;
        r.ok = true;
    }
    return r;
}

// ---------------------------------------------------------------------------
// 3. 六大品牌协议查询实现
// ---------------------------------------------------------------------------

// A. OPPO / OnePlus / realme HeyMelody
BtRfcommReading query_heymelody(const BtRfcommDeviceInfo& dev) {
    RfcommConn conn;
    if (!conn.connect_uuid(dev.bt_addr, kUuidHeyMelody, 3500)) return {};
    static constexpr uint8_t kReq[9] = {0xAA, 0x07, 0x00, 0x00, 0x06, 0x01, 0xF0, 0x00, 0x00};
    if (!conn.send_all(kReq, sizeof(kReq))) return {};
    std::vector<uint8_t> buf;
    DWORD dl = GetTickCount() + 2600u;
    while (GetTickCount() < dl && buf.size() < 4096) {
        if (!conn.recv_some(buf, std::min<DWORD>(dl - GetTickCount(), 800u))) break;
        auto r = bt_rfcomm_parsers::parse_heymelody(buf);
        if (r.ok) return r;
    }
    return {};
}

// B. HUAWEI FreeBuds (RFCOMM Channel 1)
BtRfcommReading query_huawei_freebuds(const BtRfcommDeviceInfo& dev) {
    RfcommConn conn;
    if (!conn.connect_channel(dev.bt_addr, 1, 4000)) return {};
    static constexpr uint8_t kReq[14] = {
        0x5A, 0x00, 0x09, 0x00, 0x01, 0x08,
        0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0xFB, 0xB9
    };
    if (!conn.send_all(kReq, sizeof(kReq))) return {};
    std::vector<uint8_t> buf;
    DWORD dl = GetTickCount() + 2800u;
    while (GetTickCount() < dl && buf.size() < 4096) {
        if (!conn.recv_some(buf, std::min<DWORD>(dl - GetTickCount(), 900u))) break;
        auto r = bt_rfcomm_parsers::parse_huawei_freebuds(buf);
        if (r.ok) return r;
    }
    return {};
}

// C. Samsung Galaxy Buds (零写入纯被动监听)
BtRfcommReading query_galaxy_buds(const BtRfcommDeviceInfo& dev) {
    const GUID svcs[] = {kUuidGalaxyBuds, kUuidSpp, kUuidGalaxyLegacy};
    for (const auto& svc : svcs) {
        RfcommConn conn;
        if (!conn.connect_uuid(dev.bt_addr, svc, 2800)) continue;
        std::vector<uint8_t> buf;
        DWORD dl = GetTickCount() + 2800u;
        while (GetTickCount() < dl && buf.size() < 4096) {
            if (!conn.recv_some(buf, std::min<DWORD>(dl - GetTickCount(), 900u))) break;
            auto r = bt_rfcomm_parsers::parse_galaxy_buds(buf);
            if (r.ok) return r;
        }
    }
    return {};
}

// D. Sony WH/WF-1000XM3~5 (严格按 SDP UUID 区分 V1/V2，严禁在 V1 上发 0x22)
std::vector<uint8_t> sony_encode(uint8_t kind, uint8_t seq, const uint8_t* payload, size_t plen) {
    std::vector<uint8_t> raw;
    raw.reserve(7 + plen);
    raw.push_back(kind);
    raw.push_back(seq);
    raw.push_back(static_cast<uint8_t>((plen >> 24) & 0xFF));
    raw.push_back(static_cast<uint8_t>((plen >> 16) & 0xFF));
    raw.push_back(static_cast<uint8_t>((plen >> 8) & 0xFF));
    raw.push_back(static_cast<uint8_t>(plen & 0xFF));
    if (payload && plen > 0) raw.insert(raw.end(), payload, payload + plen);
    uint8_t sum = 0;
    for (uint8_t b : raw) sum = static_cast<uint8_t>(sum + b);
    raw.push_back(sum);

    std::vector<uint8_t> out;
    out.reserve(raw.size() + 8);
    out.push_back(0x3E);
    for (uint8_t b : raw) {
        if (b >= 0x3C && b <= 0x3E) {
            out.push_back(0x3D);
            out.push_back(static_cast<uint8_t>(b & 0xEFu));
        } else {
            out.push_back(b);
        }
    }
    out.push_back(0x3C);
    return out;
}

bool sony_take_frame(std::vector<uint8_t>& buf, uint8_t& out_kind, uint8_t& out_seq, std::vector<uint8_t>& out_payload) {
    while (true) {
        auto it_end = std::find(buf.begin(), buf.end(), 0x3C);
        if (it_end == buf.end()) return false;
        size_t end_pos = static_cast<size_t>(it_end - buf.begin());
        size_t start_pos = static_cast<size_t>(-1);
        for (size_t i = end_pos; i > 0; --i) {
            if (buf[i - 1] == 0x3E) { start_pos = i - 1; break; }
        }
        std::vector<uint8_t> inner;
        if (start_pos != static_cast<size_t>(-1)) {
            inner.assign(buf.begin() + static_cast<std::ptrdiff_t>(start_pos + 1),
                         buf.begin() + static_cast<std::ptrdiff_t>(end_pos));
        }
        buf.erase(buf.begin(), it_end + 1);
        if (inner.size() < 7) continue;

        std::vector<uint8_t> raw;
        raw.reserve(inner.size());
        bool bad = false;
        for (size_t i = 0; i < inner.size(); ++i) {
            if (inner[i] == 0x3D) {
                if (i + 1 >= inner.size()) { bad = true; break; }
                raw.push_back(static_cast<uint8_t>(inner[++i] | 0x10u));
            } else {
                raw.push_back(inner[i]);
            }
        }
        if (bad || raw.size() < 7) continue;
        uint8_t sum = 0;
        for (size_t i = 0; i + 1 < raw.size(); ++i) sum = static_cast<uint8_t>(sum + raw[i]);
        if (sum != raw.back()) continue;
        uint32_t plen = (static_cast<uint32_t>(raw[2]) << 24) |
                        (static_cast<uint32_t>(raw[3]) << 16) |
                        (static_cast<uint32_t>(raw[4]) << 8)  |
                        static_cast<uint32_t>(raw[5]);
        if (plen != raw.size() - 7) continue;
        out_kind = raw[0];
        out_seq = raw[1];
        out_payload.assign(raw.begin() + 6, raw.end() - 1);
        return true;
    }
}

BtRfcommReading query_sony_mdr_version(uint64_t addr, bool v2) {
    RfcommConn conn;
    if (!conn.connect_uuid(addr, v2 ? kUuidSonyMdrV2 : kUuidSonyMdrV1, 3500)) return {};

    uint8_t seq = 0;
    std::vector<uint8_t> buf;
    auto ask = [&](uint8_t cmd, uint8_t sub, std::vector<uint8_t>& reply_payload) -> bool {
        const uint8_t p[2] = {cmd, sub};
        auto pkt = sony_encode(0x0C, seq, p, 2);
        seq = static_cast<uint8_t>(1u - seq);
        if (!conn.send_all(pkt.data(), pkt.size())) return false;

        DWORD dl = GetTickCount() + 1400u;
        while (GetTickCount() < dl && buf.size() < 4096) {
            uint8_t rk = 0, rseq = 0;
            std::vector<uint8_t> rp;
            while (sony_take_frame(buf, rk, rseq, rp)) {
                if (rk == 0x0C || rk == 0x0E) {
                    auto ack = sony_encode(0x01, static_cast<uint8_t>(1u - rseq), nullptr, 0);
                    conn.send_all(ack.data(), ack.size());
                }
                if (rk == 0x0C && rp.size() >= 2 && rp[0] == static_cast<uint8_t>(cmd + 1) && rp[1] == sub) {
                    reply_payload = std::move(rp);
                    return true;
                }
            }
            if (!conn.recv_some(buf, std::min<DWORD>(dl - GetTickCount(), 450u))) break;
        }
        return false;
    };

    const uint8_t get_cmd = v2 ? 0x22u : 0x10u; // 红线：绝不对 V1 发送 0x22！
    std::vector<uint8_t> rp;
    // 1. 尝试单电池头戴耳机 (0x00)
    if (ask(get_cmd, 0x00, rp)) {
        auto r = bt_rfcomm_parsers::parse_sony_mdr_payload(rp[0], rp.data(), rp.size());
        if (r.ok) return r;
    }
    // 2. 尝试真无线双耳 (V1: 0x01; V2: 0x01 / 0x09)
    const uint8_t bud_subs[2] = {0x01, static_cast<uint8_t>(v2 ? 0x09 : 0x01)};
    for (size_t i = 0; i < (v2 ? 2u : 1u); ++i) {
        if (ask(get_cmd, bud_subs[i], rp)) {
            auto r = bt_rfcomm_parsers::parse_sony_mdr_payload(rp[0], rp.data(), rp.size());
            if (r.ok) return r;
        }
    }
    return {};
}

BtRfcommReading query_sony_mdr(const BtRfcommDeviceInfo& dev) {
    const bool has_v2 = has_uuid(dev, "956C7B26-D49A-4BA8-B03F-B17D393CB6E2");
    const bool has_v1 = has_uuid(dev, "96CC203E-5068-46AD-B32D-E316F5E069BA");
    // 仅在 SDP 明确记录了 V2 时才连 V2；仅在 SDP 明确记录了 V1 时才连 V1；都不存在时按先 V2 后 V1 各自仅发各自版本命令
    if (has_v2) {
        auto r = query_sony_mdr_version(dev.bt_addr, true);
        if (r.ok) return r;
    }
    if (has_v1) {
        auto r = query_sony_mdr_version(dev.bt_addr, false);
        if (r.ok) return r;
    }
    if (!has_v2 && !has_v1 && dev.is_sony_vid && is_audio_cod(dev.cod)) {
        auto r = query_sony_mdr_version(dev.bt_addr, true);
        if (r.ok) return r;
        return query_sony_mdr_version(dev.bt_addr, false);
    }
    return {};
}

// E. Anker Soundcore
BtRfcommReading query_soundcore(const BtRfcommDeviceInfo& dev) {
    std::vector<GUID> svcs;
    for (const auto& u : dev.service_uuids) {
        if (u.rfind("0CF12D31-FAC3-4553-BD80-D6832E7", 0) == 0) {
            GUID g{};
            if (parse_guid_str(u, g)) svcs.push_back(g);
        }
    }
    svcs.push_back(kUuidSpp);

    auto make_req = [](uint8_t id) {
        std::array<uint8_t, 10> req = {0x08, 0xEE, 0x00, 0x00, 0x00, 0x01, id, 0x0A, 0x00, 0x00};
        uint8_t s = 0;
        for (size_t i = 0; i < 9; ++i) s = static_cast<uint8_t>(s + req[i]);
        req[9] = s;
        return req;
    };

    for (const auto& svc : svcs) {
        RfcommConn conn;
        if (!conn.connect_uuid(dev.bt_addr, svc, 3000)) continue;
        std::vector<uint8_t> buf;
        for (uint8_t cmd : {uint8_t{0x03}, uint8_t{0x04}, uint8_t{0x01}}) {
            auto req = make_req(cmd);
            if (!conn.send_all(req.data(), req.size())) break;
            DWORD dl = GetTickCount() + 900u;
            while (GetTickCount() < dl && buf.size() < 4096) {
                if (!conn.recv_some(buf, 350u)) break;
            }
        }
        auto r = bt_rfcomm_parsers::parse_soundcore(buf);
        if (r.ok) return r;
    }
    return {};
}

// F. Nothing Ear / CMF Buds
BtRfcommReading query_nothing_ear(const BtRfcommDeviceInfo& dev) {
    RfcommConn conn;
    if (!conn.connect_uuid(dev.bt_addr, kUuidNothingEar, 3500)) return {};
    uint8_t req[10] = {0x55, 0x60, 0x01, 0x07, 0xC0, 0x00, 0x00, 0x01, 0x00, 0x00};
    uint16_t crc = crc16_modbus(req, 8);
    req[8] = static_cast<uint8_t>(crc & 0xFF);
    req[9] = static_cast<uint8_t>(crc >> 8);
    if (!conn.send_all(req, sizeof(req))) return {};
    std::vector<uint8_t> buf;
    DWORD dl = GetTickCount() + 2600u;
    while (GetTickCount() < dl && buf.size() < 4096) {
        if (!conn.recv_some(buf, std::min<DWORD>(dl - GetTickCount(), 800u))) break;
        auto r = bt_rfcomm_parsers::parse_nothing_ear(buf);
        if (r.ok) return r;
    }
    return {};
}

// ---------------------------------------------------------------------------
// 4. 5 分钟每 MAC 缓存与路由器
// ---------------------------------------------------------------------------
struct RfcommCacheEntry {
    uint64_t last_try_ms = 0;
    uint64_t last_ok_ms = 0;
    BtRfcommReading reading;
};

WinMutex g_rfcomm_mtx;
std::unordered_map<uint64_t, RfcommCacheEntry> g_rfcomm_cache;

constexpr uint64_t kRfcommPollIntervalMs = 300000; // 5 分钟
constexpr uint64_t kRfcommRetryFailMs    = 180000; // 失败 3 分钟冷却
constexpr uint64_t kRfcommKeepReadingMs  = 660000; // 11 分钟保活

enum class RfcommBrand { None, HeyMelody, HuaweiFreeBuds, GalaxyBuds, SonyMdr, Soundcore, NothingEar };

RfcommBrand detect_rfcomm_brand(const BtRfcommDeviceInfo& dev) {
    const std::string low = to_lower_ascii(dev.name);
    if (has_uuid(dev, "0000079A-D102-11E1-9B23-00025B00A5A5")) return RfcommBrand::HeyMelody;
    if (has_uuid(dev, "AEAC4A03-DFF5-498F-843A-34487CF133EB")) return RfcommBrand::NothingEar;
    if (has_uuid(dev, "956C7B26-D49A-4BA8-B03F-B17D393CB6E2") ||
        has_uuid(dev, "96CC203E-5068-46AD-B32D-E316F5E069BA") ||
        (dev.is_sony_vid && is_audio_cod(dev.cod))) {
        return RfcommBrand::SonyMdr;
    }
    if (has_uuid(dev, "2E73A4AD-332D-41FC-90E2-16BEF06523F2") ||
        has_uuid(dev, "00001102-0000-1000-8000-00805F9B34FB") ||
        low.find("galaxy buds") != std::string::npos) {
        return RfcommBrand::GalaxyBuds;
    }
    for (const auto& u : dev.service_uuids) {
        if (u.rfind("0CF12D31-FAC3-4553-BD80-D6832E7", 0) == 0) return RfcommBrand::Soundcore;
    }
    if (low.find("freebuds") != std::string::npos ||
        (low.find("huawei") != std::string::npos && is_audio_cod(dev.cod) &&
         (low.find("buds") != std::string::npos || low.find("clip") != std::string::npos ||
          low.find("lace") != std::string::npos || low.find("studio") != std::string::npos))) {
        return RfcommBrand::HuaweiFreeBuds;
    }
    if (is_audio_cod(dev.cod) &&
        (low.find("soundcore") != std::string::npos || low.find("life q") != std::string::npos ||
         low.find("space q") != std::string::npos || low.find("space one") != std::string::npos ||
         low.find("liberty ") != std::string::npos)) {
        return RfcommBrand::Soundcore;
    }
    if (is_audio_cod(dev.cod) &&
        (low.find("oppo enco") != std::string::npos || low.find("oneplus buds") != std::string::npos ||
         low.find("realme buds") != std::string::npos)) {
        return RfcommBrand::HeyMelody;
    }
    return RfcommBrand::None;
}

} // namespace

// ---------------------------------------------------------------------------
// 5. 导出纯解析函数实现
// ---------------------------------------------------------------------------
namespace bt_rfcomm_parsers {

BtRfcommReading parse_heymelody(const std::vector<uint8_t>& buf) {
    // 帧结构：AA <len:1> 00 00 <cmd_lo> <cmd_hi> F0 <plen_lo> <plen_hi> <payload[plen]>
    // total = len + 2，payload 起始于 i + 9（与 OPPO / OnePlus / realme HeyMelody 实机抓包一致）
    size_t i = 0;
    while (i + 9 <= buf.size()) {
        if (buf[i] != 0xAA) { ++i; continue; }
        size_t total = static_cast<size_t>(buf[i + 1]) + 2u;
        if (total < 9u || i + total > buf.size()) { ++i; continue; }

        uint16_t cmd = static_cast<uint16_t>(buf[i + 4] | (static_cast<uint16_t>(buf[i + 5]) << 8));
        size_t plen = static_cast<size_t>(buf[i + 7] | (static_cast<size_t>(buf[i + 8]) << 8));
        size_t pstart = i + 9;
        size_t pend = std::min(pstart + plen, i + total);
        if (pstart < pend) {
            const uint8_t* p = buf.data() + pstart;
            size_t len = pend - pstart;
            bool is_bat = false;
            if (cmd == 0x8106) {
                is_bat = true;
            } else if (cmd == 0x0204 && len >= 2 && p[0] == 0x01) {
                ++p; --len; is_bat = true;
            } else if (cmd == 0x8202 && len >= 3 && p[0] == 0x00 && p[1] == 0x01) {
                p += 2; len -= 2; is_bat = true;
            }
            if (is_bat && len >= 1) {
                // 可选前导 0x00 状态字节
                if (len >= 2 && p[0] == 0x00) { ++p; --len; }
                uint8_t count = p[0];
                std::optional<uint8_t> lp, rp, cp;
                bool lc = false, rc = false;
                auto put = [&](uint8_t comp, uint8_t pct, bool chg) {
                    if (pct == 0 || pct > 100) return;
                    if (comp == 1) { lp = pct; lc = chg; }
                    else if (comp == 2) { rp = pct; rc = chg; }
                    else if (comp == 3) { cp = pct; }
                };

                bool tagged_pairs = (count > 0 && count <= 8 && len >= 1u + static_cast<size_t>(count) * 2u);
                if (tagged_pairs) {
                    for (uint8_t k = 0; k < count; ++k) {
                        uint8_t comp = p[1u + k * 2u];
                        if (comp < 1 || comp > 3) { tagged_pairs = false; break; }
                    }
                }
                if (tagged_pairs) {
                    for (uint8_t k = 0; k < count; ++k) {
                        uint8_t comp = p[1u + k * 2u];
                        uint8_t raw  = p[2u + k * 2u];
                        put(comp, raw & 0x7Fu, (raw & 0x80u) != 0);
                    }
                } else if (count == 4 && len >= 7) {
                    put(1, p[1], p[2] != 0);
                    put(2, p[3], p[4] != 0);
                    put(3, p[5], p[6] != 0);
                } else {
                    for (size_t k = 0; k + 1 < len; k += 2) {
                        uint8_t comp = p[k];
                        uint8_t raw  = p[k + 1];
                        put(comp, raw & 0x7Fu, (raw & 0x80u) != 0);
                    }
                }
                auto r = finalize_buds(lp, lc, rp, rc, cp, "HeyMelody");
                if (r.ok) return r;
            }
        }
        i += total;
    }
    return {};
}

BtRfcommReading parse_huawei_freebuds(const std::vector<uint8_t>& buf) {
    // 5A <len:2BE> 00 <cmd:2BE> <TLVs...> <crc16_xmodem:2BE>
    for (size_t i = 0; i + 8 <= buf.size(); ++i) {
        if (buf[i] != 0x5A || buf[i + 3] != 0x00) continue;
        size_t length = (static_cast<size_t>(buf[i + 1]) << 8) | buf[i + 2];
        size_t total = length + 5;
        if (length < 3 || total > 1024 || i + total > buf.size()) continue;
        uint16_t got_crc = static_cast<uint16_t>((static_cast<uint16_t>(buf[i + total - 2]) << 8) | buf[i + total - 1]);
        if (crc16_xmodem(buf.data() + i, total - 2) != got_crc) continue;

        uint16_t cmd = static_cast<uint16_t>((static_cast<uint16_t>(buf[i + 4]) << 8) | buf[i + 5]);
        if (cmd != 0x0108 && cmd != 0x0127) continue;

        std::optional<uint8_t> lp, rp, cp, overall;
        bool lc = false, rc = false;
        size_t p = i + 6;
        size_t pend = i + total - 2;
        while (p + 2 <= pend) {
            uint8_t t = buf[p], l = buf[p + 1];
            if (p + 2 + l > pend) break;
            if (t == 1 && l == 1 && buf[p + 2] <= 100) overall = buf[p + 2];
            else if (t == 2 && l == 3) {
                if (buf[p + 2] >= 1 && buf[p + 2] <= 100) lp = buf[p + 2];
                if (buf[p + 3] >= 1 && buf[p + 3] <= 100) rp = buf[p + 3];
                if (buf[p + 4] >= 1 && buf[p + 4] <= 100) cp = buf[p + 4];
            } else if (t == 3 && l == 3) {
                lc = (buf[p + 2] != 0);
                rc = (buf[p + 3] != 0);
            }
            p += 2 + l;
        }
        auto r = finalize_buds(lp, lc, rp, rc, cp, "FreeBuds");
        if (r.ok) return r;
        if (overall.has_value()) {
            r.ok = true; r.percent = *overall; r.charging = (lc || rc) && (*overall < 100); r.protocol = "FreeBuds";
            return r;
        }
    }
    return {};
}

BtRfcommReading parse_galaxy_buds(const std::vector<uint8_t>& buf) {
    for (bool legacy : {false, true}) {
        uint8_t start = legacy ? 0xFE : 0xFD;
        uint8_t stop  = legacy ? 0xEE : 0xDD;
        for (size_t i = 0; i + 6 < buf.size(); ++i) {
            if (buf[i] != start) continue;
            size_t size = 0;
            if (legacy) {
                size = buf[i + 2];
            } else {
                uint16_t hdr = static_cast<uint16_t>(buf[i + 1] | (static_cast<uint16_t>(buf[i + 2]) << 8));
                if (hdr & 0x2000u) continue;
                size = hdr & 0x3FFu;
            }
            if (size < 3 || i + 3 + size >= buf.size() || buf[i + 3 + size] != stop) continue;
            const uint8_t* body = buf.data() + i + 3;
            uint16_t calc = crc16_xmodem(body, size - 2);
            uint16_t got = static_cast<uint16_t>(body[size - 2] | (static_cast<uint16_t>(body[size - 1]) << 8));
            if (calc != got) continue;

            uint8_t id = body[0];
            size_t first = (id == 0x61) ? 2u : (id == 0x60 ? 1u : static_cast<size_t>(-1));
            if (first == static_cast<size_t>(-1)) continue;
            const uint8_t* pl = body + 1;
            size_t plen = size - 3;
            auto lvl = [&](size_t idx) -> std::optional<uint8_t> {
                if (idx < plen && pl[idx] >= 1 && pl[idx] <= 100) return pl[idx];
                return std::nullopt;
            };
            auto lp = lvl(first);
            auto rp = lvl(first + 1);
            auto cp = (!legacy) ? lvl(first + 5) : std::nullopt;
            auto r = finalize_buds(lp, false, rp, false, cp, "GalaxyBuds");
            if (r.ok) return r;
        }
    }
    return {};
}

BtRfcommReading parse_sony_mdr_payload(uint8_t cmd, const uint8_t* payload, size_t len) {
    BtRfcommReading r;
    if (!payload || len < 4) return r;
    if (cmd != 0x11 && cmd != 0x23) return r;
    uint8_t sub = payload[1];
    if (sub == 0x00 && len >= 4) {
        if (payload[2] <= 100) {
            r.ok = true;
            r.percent = payload[2];
            r.charging = (payload[3] == 1) && (r.percent < 100);
            r.protocol = "SonyMDR";
        }
        return r;
    }
    if ((sub == 0x01 || sub == 0x09) && len >= 6) {
        std::optional<uint8_t> lp = (payload[2] >= 1 && payload[2] <= 100) ? std::optional<uint8_t>(payload[2]) : std::nullopt;
        bool lc = (payload[3] == 1);
        std::optional<uint8_t> rp = (payload[4] >= 1 && payload[4] <= 100) ? std::optional<uint8_t>(payload[4]) : std::nullopt;
        bool rc = (payload[5] == 1);
        return finalize_buds(lp, lc, rp, rc, std::nullopt, "SonyMDR");
    }
    return r;
}

BtRfcommReading parse_soundcore(const std::vector<uint8_t>& buf) {
    auto find_pkt = [&](uint8_t id, std::vector<uint8_t>& body) -> bool {
        for (size_t i = 0; i + 10 <= buf.size(); ++i) {
            if (buf[i] != 0x09 || buf[i + 1] != 0xFF || buf[i + 2] != 0x00 ||
                buf[i + 3] != 0x00 || buf[i + 4] != 0x01 || buf[i + 5] != 0x01 || buf[i + 6] != id) {
                continue;
            }
            uint16_t len = static_cast<uint16_t>(buf[i + 7] | (static_cast<uint16_t>(buf[i + 8]) << 8));
            if (len < 10 || i + len > buf.size()) continue;
            uint8_t sum = 0;
            for (size_t j = 0; j + 1 < len; ++j) sum = static_cast<uint8_t>(sum + buf[i + j]);
            if (sum != buf[i + len - 1]) continue;
            body.assign(buf.begin() + static_cast<std::ptrdiff_t>(i + 9),
                        buf.begin() + static_cast<std::ptrdiff_t>(i + len - 1));
            return true;
        }
        return false;
    };

    auto to_pct = [](uint8_t raw) -> std::optional<uint8_t> {
        if (raw == 0xFF) return std::nullopt;
        if (raw <= 5) return static_cast<uint8_t>(raw * 20);
        if (raw <= 10) return static_cast<uint8_t>(raw * 10);
        if (raw <= 100) return raw;
        return std::nullopt;
    };

    std::vector<uint8_t> lvl_body, chg_body;
    if (find_pkt(0x03, lvl_body) && !lvl_body.empty()) {
        find_pkt(0x04, chg_body);
        if (lvl_body.size() == 1) {
            auto p = to_pct(lvl_body[0]);
            if (p.has_value()) {
                BtRfcommReading r;
                r.ok = true;
                r.percent = *p;
                r.charging = (!chg_body.empty() && chg_body[0] == 1 && *p < 100);
                r.protocol = "Soundcore";
                return r;
            }
        } else {
            auto lp = to_pct(lvl_body[0]);
            auto rp = to_pct(lvl_body[1]);
            bool lc = (chg_body.size() >= 1 && chg_body[0] == 1);
            bool rc = (chg_body.size() >= 2 && chg_body[1] == 1);
            auto r = finalize_buds(lp, lc, rp, rc, std::nullopt, "Soundcore");
            if (r.ok) return r;
        }
    }
    return {};
}

BtRfcommReading parse_nothing_ear(const std::vector<uint8_t>& buf) {
    // 55 60 01 <cmd_lo> <cmd_hi> <len> 00 <seq> <payload...> <crc16_modbus LE>
    for (size_t i = 0; i + 10 <= buf.size(); ++i) {
        if (buf[i] != 0x55 || buf[i + 1] != 0x60) continue;
        uint16_t cmd = static_cast<uint16_t>(buf[i + 3] | (static_cast<uint16_t>(buf[i + 4]) << 8));
        if (cmd != 0xC007 && cmd != 0xE001) continue;
        size_t plen = buf[i + 5];
        size_t total = 8 + plen + 2;
        if (plen < 2 || i + total > buf.size()) continue;
        uint16_t calc = crc16_modbus(buf.data() + i, 8 + plen);
        uint16_t got = static_cast<uint16_t>(buf[i + 8 + plen] | (static_cast<uint16_t>(buf[i + 9 + plen]) << 8));
        if (calc != got) continue;

        std::optional<uint8_t> lp, rp, cp;
        bool lc = false, rc = false;
        size_t p = i + 8;
        size_t end = p + plen;
        // 若首字节为 count (1..4) 且 1 + 2*count <= plen，跳过 count
        if (plen >= 3 && buf[p] >= 1 && buf[p] <= 4 && 1u + 2u * buf[p] <= plen) {
            ++p;
        }
        while (p + 1 < end) {
            uint8_t dev_id = buf[p], val = buf[p + 1];
            uint8_t pct = val & 0x7Fu;
            bool chg = (val & 0x80u) != 0;
            if (pct >= 1 && pct <= 100) {
                if (dev_id == 0x02) { lp = pct; lc = chg; }
                else if (dev_id == 0x03) { rp = pct; rc = chg; }
                else if (dev_id == 0x04) { cp = pct; }
            }
            p += 2;
        }
        auto r = finalize_buds(lp, lc, rp, rc, cp, "NothingEar");
        if (r.ok) return r;
    }
    return {};
}

} // namespace bt_rfcomm_parsers

BtRfcommReading query_bt_rfcomm_cached(const BtRfcommDeviceInfo& dev, bool force_refresh, bool verbose) {
    if (dev.bt_addr == 0) return {};
    RfcommBrand brand = detect_rfcomm_brand(dev);
    if (brand == RfcommBrand::None) return {};

    const uint64_t now = GetTickCount64();
    {
        WinLockGuard lk(g_rfcomm_mtx);
        auto it = g_rfcomm_cache.find(dev.bt_addr);
        if (it != g_rfcomm_cache.end() && !force_refresh) {
            const auto& e = it->second;
            const uint64_t wait_ms = e.reading.ok ? kRfcommPollIntervalMs : kRfcommRetryFailMs;
            if (e.last_try_ms != 0 && (now - e.last_try_ms) < wait_ms) {
                if (e.reading.ok && (now - e.last_ok_ms) <= kRfcommKeepReadingMs) {
                    return e.reading;
                }
                return {};
            }
        }
    }

    BtRfcommReading fresh;
    switch (brand) {
        case RfcommBrand::HeyMelody:      fresh = query_heymelody(dev); break;
        case RfcommBrand::HuaweiFreeBuds: fresh = query_huawei_freebuds(dev); break;
        case RfcommBrand::GalaxyBuds:     fresh = query_galaxy_buds(dev); break;
        case RfcommBrand::SonyMdr:        fresh = query_sony_mdr(dev); break;
        case RfcommBrand::Soundcore:      fresh = query_soundcore(dev); break;
        case RfcommBrand::NothingEar:     fresh = query_nothing_ear(dev); break;
        default: break;
    }

    if (verbose && fresh.ok) {
        std::printf("[BT-RFCOMM/%s] %s -> %u%% chg=%d\n",
                    fresh.protocol ? fresh.protocol : "RFCOMM",
                    [&]() {
                        std::string s;
                        for (wchar_t c : dev.name) if (c < 128) s.push_back(static_cast<char>(c));
                        return s;
                    }().c_str(),
                    fresh.percent, fresh.charging ? 1 : 0);
    }

    WinLockGuard lk(g_rfcomm_mtx);
    auto& entry = g_rfcomm_cache[dev.bt_addr];
    entry.last_try_ms = now;
    if (fresh.ok) {
        entry.last_ok_ms = now;
        entry.reading = fresh;
        return fresh;
    }
    if (entry.reading.ok && (now - entry.last_ok_ms) <= kRfcommKeepReadingMs) {
        return entry.reading;
    }
    entry.reading = {};
    return {};
}

void bt_rfcomm_prune_disconnected(const std::vector<uint64_t>& connected_addrs) {
    WinLockGuard lk(g_rfcomm_mtx);
    for (auto it = g_rfcomm_cache.begin(); it != g_rfcomm_cache.end(); ) {
        if (std::find(connected_addrs.begin(), connected_addrs.end(), it->first) == connected_addrs.end()) {
            it = g_rfcomm_cache.erase(it);
        } else {
            ++it;
        }
    }
}

} // namespace bl::providers
