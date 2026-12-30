#include "setup/catalog_updater.hpp"

#include "core/config.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <windows.h>
#include <winhttp.h>

namespace bl::setup {

namespace {

constexpr size_t kMinCatalogBytes = 1024;
constexpr size_t kMaxCatalogBytes = 512 * 1024;
constexpr size_t kMinValidRules   = 50;
constexpr size_t kMaxValidRules   = 2000;

#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif
#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 0x00000800
#endif
#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3 0x00002000
#endif

struct WinHttpApi {
    HMODULE mod = nullptr;
    decltype(&WinHttpOpen) open = nullptr;
    decltype(&WinHttpSetTimeouts) set_timeouts = nullptr;
    decltype(&WinHttpSetOption) set_option = nullptr;
    decltype(&WinHttpConnect) connect = nullptr;
    decltype(&WinHttpOpenRequest) open_request = nullptr;
    decltype(&WinHttpSendRequest) send_request = nullptr;
    decltype(&WinHttpReceiveResponse) receive_response = nullptr;
    decltype(&WinHttpQueryHeaders) query_headers = nullptr;
    decltype(&WinHttpQueryDataAvailable) query_data = nullptr;
    decltype(&WinHttpReadData) read_data = nullptr;
    decltype(&WinHttpCloseHandle) close_handle = nullptr;

    bool load() {
        // 严格限定仅从 System32 加载系统组件，杜绝当前目录 DLL 搜索路径劫持
        mod = LoadLibraryExW(L"winhttp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!mod) return false;
        auto load_fn = [this](auto& fn, const char* name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(
                reinterpret_cast<void*>(GetProcAddress(mod, name)));
            return fn != nullptr;
        };
        return load_fn(open, "WinHttpOpen") &&
               load_fn(set_timeouts, "WinHttpSetTimeouts") &&
               load_fn(set_option, "WinHttpSetOption") &&
               load_fn(connect, "WinHttpConnect") &&
               load_fn(open_request, "WinHttpOpenRequest") &&
               load_fn(send_request, "WinHttpSendRequest") &&
               load_fn(receive_response, "WinHttpReceiveResponse") &&
               load_fn(query_headers, "WinHttpQueryHeaders") &&
               load_fn(query_data, "WinHttpQueryDataAvailable") &&
               load_fn(read_data, "WinHttpReadData") &&
               load_fn(close_handle, "WinHttpCloseHandle");
    }

    ~WinHttpApi() {
        if (mod) {
            FreeLibrary(mod);
            mod = nullptr;
        }
    }
};

struct CatalogEndpoint {
    const char* name;
    const wchar_t* host;
    const wchar_t* path;
};

constexpr CatalogEndpoint kEndpoints[] = {
    {"jsDelivr",   L"cdn.jsdelivr.net",        L"/gh/yfeng743/BatteryLite@main/catalog/protocols.conf"},
    {"GitHub Raw", L"raw.githubusercontent.com", L"/yfeng743/BatteryLite/main/catalog/protocols.conf"},
};

bool https_get_text(const WinHttpApi& api, const wchar_t* host, const wchar_t* path,
                    std::string& out_body, DWORD& out_http_status) {
    out_body.clear();
    out_http_status = 0;

    std::wstring ua = L"BatteryLite-Setup/" + utf8_to_wide(kAppVersion);
    HINTERNET h_session = api.open(ua.c_str(),
                                   WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                   WINHTTP_NO_PROXY_NAME,
                                   WINHTTP_NO_PROXY_BYPASS, 0);
    if (!h_session) {
        h_session = api.open(ua.c_str(),
                             WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                             WINHTTP_NO_PROXY_NAME,
                             WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!h_session) return false;

    api.set_timeouts(h_session, 6000, 6000, 6000, 10000);

    // 显式锁定 TLS 1.2 / TLS 1.3，拒绝旧版弱协议降级
    DWORD tls_protos = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    if (!api.set_option(h_session, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls_protos, sizeof(tls_protos))) {
        tls_protos = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        api.set_option(h_session, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls_protos, sizeof(tls_protos));
    }

    bool ok = false;
    HINTERNET h_conn = api.connect(h_session, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (h_conn) {
        HINTERNET h_req = api.open_request(h_conn, L"GET", path, nullptr,
                                           WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES,
                                           WINHTTP_FLAG_SECURE);
        if (h_req) {
            // 禁止任意 3xx 重定向与 HTTPS->HTTP 降级（静态直链端点不应重定向）
            DWORD redir_policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
            api.set_option(h_req, WINHTTP_OPTION_REDIRECT_POLICY, &redir_policy, sizeof(redir_policy));

            const wchar_t* hdrs = L"Accept: text/plain\r\nCache-Control: no-cache\r\n";
            if (api.send_request(h_req, hdrs, static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                api.receive_response(h_req, nullptr)) {
                DWORD status = 0;
                DWORD sz = sizeof(status);
                if (api.query_headers(h_req,
                                      WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                      WINHTTP_HEADER_NAME_BY_INDEX,
                                      &status, &sz, WINHTTP_NO_HEADER_INDEX)) {
                    out_http_status = status;
                }
                if (out_http_status == 200) {
                    bool overflow = false;
                    for (;;) {
                        DWORD avail = 0;
                        if (!api.query_data(h_req, &avail) || avail == 0) break;
                        if (out_body.size() + avail > kMaxCatalogBytes) {
                            overflow = true;
                            break;
                        }
                        size_t old_sz = out_body.size();
                        out_body.resize(old_sz + avail);
                        DWORD got = 0;
                        if (!api.read_data(h_req, out_body.data() + old_sz, avail, &got)) {
                            out_body.resize(old_sz);
                            overflow = true;
                            break;
                        }
                        out_body.resize(old_sz + got);
                        if (got == 0) break;
                    }
                    ok = !overflow && !out_body.empty();
                }
            }
            api.close_handle(h_req);
        }
        api.close_handle(h_conn);
    }
    api.close_handle(h_session);
    return ok;
}

bool is_allowed_remote_engine(const std::string& eng) {
    static constexpr const char* kAllowed[] = {
        "rawm", "builtin_rawm", "hid_std_batt", "hidpp20", "logitech_centurion",
        "razer", "razer_headset", "gamesir_24g", "betop_24g", "flydigi_24g",
        "cmedia_headset", "hecate_headset", "sony_pad", "sony_inzone",
        "mchose_v3", "mchose_legacy", "bytech_mouse", "bytech_8k", "rapoo_24g",
        "leadjoy_zhiwan", "asus_rog", "steelseries_mouse", "steelseries_headset",
        "hyperx_headset", "corsair_headset", "switch_pro",
        "hid_query", "hid_feature", "hid_passive",
        "beken_passive", "airoha_race", "compx_split", "eightbitdo",
        "bigbigwon_a5", "nordic_a1", "pmo_rdr", "atk_bitmouse", "atk_holtek",
        "jbl_quantum", "jabra_gnp", "sxs_w910",
        "finalmouse_ulx", "zowie_dw", "delux_m800", "a4tech_bloody",
        "sinowealth_05", "sony_pulse_3d", "ps_link", "alienware_aw920h",
        "epos_h3pro", "poly_bt600", "roccat_syn", "edifier_halo",
        "logitech_g735", "apple_magic_hid", "legion_go_hid",
        "glorious_i2_passive", "razer_pa_headset",
    };
    for (const char* a : kAllowed) {
        if (eng == a) return true;
    }
    return false;
}

bool is_safe_remote_rule(const DeviceProtocolRule& r) {
    if (!is_allowed_remote_engine(r.engine)) return false;
    if (r.is_ble_sidechannel() || r.ble_addr != 0) return false;
    if (r.id.empty() || r.id.size() > 80 || r.name.size() > 160) return false;
    for (unsigned char c : r.id) {
        if (c < 0x20 || c == 0x7F) return false;
    }
    if (r.tx_bytes.size() > 65 || r.tx2_bytes.size() > 65) return false;
    if (r.delay_ms > 500 || r.read_retries < 1 || r.read_retries > 16) return false;
    if (!r.checksum.empty() &&
        r.checksum != "compx" && r.checksum != "xor" &&
        r.checksum != "sum8" && r.checksum != "neg_sum8") {
        return false;
    }

    // 禁止远端注入高危设备写入：
    // - 4131:8008 (LiteEMF 待机休眠 PID)
    // - 24AE Feature (雷柏 Feature 0x2B 变砖红线)
    // - 10D6 (Actions ATS28xx FF90 写 0x55 触发 ADFU 变砖红线)
    // - 046D:0800..09FF (罗技 USB 摄像头死锁红线)
    // - 3837:6008 (迈从 V9 充电底座)
    if (r.vid == 0x4131 && r.pid == 0x8008) return false;
    if (r.vid == 0x24AE && r.engine == "hid_feature") return false;
    if (r.vid == 0x10D6) return false;
    if (r.vid == 0x3837 && r.pid == 0x6008) return false;
    if (r.vid == 0x046D) {
        if (r.pid >= 0x0800 && r.pid <= 0x09FF) return false;
        if (r.pid == 0 && (r.pid_min != 0 || r.pid_max != 0) &&
            r.pid_min <= 0x09FF && r.pid_max >= 0x0800) {
            return false;
        }
    }

    // 严禁远端注入任意 vid=0000 泛写规则：仅放行严格限定 17B 的只读 CompX 08 04 兜底
    if (r.vid == 0) {
        bool is_safe_compx = (r.engine == "hid_query" && r.checksum == "compx" &&
                              r.usage_page == 0xFF02 && r.usage == 0x0002 &&
                              r.req_in_len == 17 && r.req_out_len == 17 &&
                              r.tx_bytes.size() >= 2 && r.tx_bytes[0] == 0x08 && r.tx_bytes[1] == 0x04);
        if (!is_safe_compx) return false;
    }

    // 通用声明式规则必须明确限定 UsagePage，且对非厂商通道强制要求精确 PID（杜绝泛写系统 HID）
    if (r.engine == "hid_query" || r.engine == "hid_feature") {
        if (r.usage_page == 0) return false;
        const bool is_vendor_up = (r.usage_page >= 0xFF00) || ((r.usage_page & 0x00FFu) == 0x00FFu);
        if (!is_vendor_up && r.pid == 0 && (r.pid_min == 0 || r.pid_max == 0 || r.pid_max < r.pid_min)) {
            return false;
        }
    }
    if (r.engine == "hid_passive") {
        if (r.usage_page == 0 || r.vid == 0) return false;
    }
    return true;
}

bool validate_catalog_text(const std::string& body, size_t& out_rule_count) {
    out_rule_count = 0;
    if (body.size() < kMinCatalogBytes || body.size() > kMaxCatalogBytes) return false;

    // 拒绝二进制 NUL 字节
    if (body.find('\0') != std::string::npos) return false;

    // 拒绝 HTML 报错页或被劫持页
    std::string head = body.substr(0, std::min<size_t>(body.size(), 256));
    for (char& c : head) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (head.find("<!doctype") != std::string::npos ||
        head.find("<html") != std::string::npos ||
        head.find("<head") != std::string::npos) {
        return false;
    }

    if (body.find("[device]") == std::string::npos) return false;

    auto rules = load_protocol_rules_from_string(body);
    if (rules.size() < kMinValidRules || rules.size() > kMaxValidRules) return false;

    for (const auto& r : rules) {
        if (!is_safe_remote_rule(r)) return false;
    }

    out_rule_count = rules.size();
    return true;
}

bool is_reparse_point_path(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

bool atomic_write_file(const std::wstring& dst_path, const std::string& data) {
    if (is_reparse_point_path(dst_path)) return false;
    std::wstring tmp_path = dst_path + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    if (is_reparse_point_path(tmp_path)) return false;

    FILE* fp = _wfopen(tmp_path.c_str(), L"wb");
    if (!fp) return false;
    size_t written = std::fwrite(data.data(), 1, data.size(), fp);
    int flush_rc = std::fflush(fp);
    int close_rc = std::fclose(fp);
    if (written != data.size() || flush_rc != 0 || close_rc != 0) {
        DeleteFileW(tmp_path.c_str());
        return false;
    }
    if (!MoveFileExW(tmp_path.c_str(), dst_path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp_path.c_str());
        return false;
    }
    return true;
}

} // namespace

CatalogUpdateResult download_and_validate_catalog(bool zh) {
    CatalogUpdateResult res;
    WinHttpApi api;
    if (!api.load()) {
        res.error_msg = zh ? L"无法加载系统 WinHTTP 组件" : L"Failed to load WinHTTP";
        return res;
    }

    std::string body;
    DWORD last_status = 0;
    bool got_valid = false;

    for (const auto& ep : kEndpoints) {
        DWORD status = 0;
        if (!https_get_text(api, ep.host, ep.path, body, status)) {
            if (status != 0) last_status = status;
            continue;
        }
        size_t count = 0;
        if (validate_catalog_text(body, count)) {
            res.rule_count = count;
            res.source_name = ep.name;
            got_valid = true;
            break;
        }
    }

    if (!got_valid) {
        if (last_status != 0) {
            res.error_msg = zh
                ? (L"下载或校验失败 (HTTP " + std::to_wstring(last_status) + L")，已保留本地规则库")
                : (L"Download or validation failed (HTTP " + std::to_wstring(last_status) + L")");
        } else {
            res.error_msg = zh
                ? L"网络连接失败或内容校验未通过，已保留本地规则库"
                : L"Network unavailable or validation failed; local catalog kept";
        }
        return res;
    }

    std::wstring dir = get_exe_dir();
    std::wstring cat_dir = dir + L"\\catalog";
    CreateDirectoryW(cat_dir.c_str(), nullptr);
    if (is_reparse_point_path(cat_dir)) {
        res.error_msg = zh ? L"检测到 catalog 目录为符号链接，出于安全原因拒绝写入"
                           : L"Refused to write into reparse-point catalog directory";
        return res;
    }
    std::wstring dst = cat_dir + L"\\protocols.conf";

    if (!atomic_write_file(dst, body)) {
        res.error_msg = zh ? L"无法写入本地 catalog\\protocols.conf（请检查目录权限）"
                           : L"Failed to write catalog\\protocols.conf (check permissions)";
        return res;
    }

    res.ok = true;
    res.saved_path = dst;
    return res;
}

} // namespace bl::setup
