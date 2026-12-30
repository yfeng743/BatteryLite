#include "core/config.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace bl {

namespace {

std::string trim(std::string s) {
    auto not_ws = [](unsigned char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), not_ws));
    s.erase(std::find_if(s.rbegin(), s.rend(), not_ws).base(), s.end());
    return s;
}

std::string to_lower_ascii(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

uint16_t parse_hex16(const std::string& s) {
    char* end = nullptr;
    unsigned long v = std::strtoul(s.c_str(), &end, 16);
    return (end != s.c_str()) ? static_cast<uint16_t>(v & 0xFFFF) : 0;
}

uint64_t parse_ble_mac(const std::string& s) {
    std::string hex;
    hex.reserve(12);
    for (char c : s) {
        if (std::isxdigit(static_cast<unsigned char>(c))) hex.push_back(c);
    }
    if (hex.empty()) return 0;
    char* end = nullptr;
    unsigned long long v = std::strtoull(hex.c_str(), &end, 16);
    return (end != hex.c_str()) ? static_cast<uint64_t>(v & 0xFFFFFFFFFFFFULL) : 0;
}

int parse_int_val(const std::string& s, int fallback) {
    char* end = nullptr;
    long v = std::strtol(s.c_str(), &end, 0);
    return (end != s.c_str()) ? static_cast<int>(v) : fallback;
}

} // namespace

bool DeviceProtocolRule::matches_device(uint16_t dev_vid, uint16_t dev_pid, uint16_t dev_up,
                                        uint16_t dev_u, const std::wstring& dev_product,
                                        uint16_t dev_in_len, uint16_t dev_out_len) const {
    if (vid != 0 && dev_vid != vid) return false;
    if (pid != 0) {
        if (dev_pid != pid) return false;
    } else if (pid_min != 0 || pid_max != 0) {
        if (dev_pid < pid_min || dev_pid > pid_max) return false;
    }
    if (usage_page != 0 && dev_up != usage_page) return false;
    if (usage != 0 && dev_u != usage) return false;
    if (req_in_len != 0 && dev_in_len != 0 && dev_in_len != req_in_len) return false;
    if (req_out_len != 0 && dev_out_len != 0 && dev_out_len != req_out_len) return false;
    if (!product_contains.empty()) {
        std::string prod = to_lower_ascii(wide_to_utf8(dev_product));
        if (prod.find(to_lower_ascii(product_contains)) == std::string::npos) {
            return false;
        }
    }
    return true;
}

std::wstring get_exe_dir() {
    wchar_t buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring full(buf, len);
    size_t pos = full.find_last_of(L"\\/");
    return (pos != std::wstring::npos) ? full.substr(0, pos) : L".";
}

std::vector<uint8_t> parse_hex_bytes(const std::string& hex_str) {
    std::vector<uint8_t> out;
    const char* p = hex_str.c_str();
    while (*p) {
        while (*p && std::isspace(static_cast<unsigned char>(*p))) ++p;
        if (!*p) break;
        char* end = nullptr;
        unsigned long v = std::strtoul(p, &end, 16);
        if (end == p) break;
        out.push_back(static_cast<uint8_t>(v & 0xFF));
        p = end;
    }
    return out;
}

std::vector<int16_t> parse_hex_pattern(const std::string& hex_str) {
    std::vector<int16_t> out;
    const char* p = hex_str.c_str();
    while (*p) {
        while (*p && std::isspace(static_cast<unsigned char>(*p))) ++p;
        if (!*p) break;
        if (p[0] == '?' || p[0] == '*') {
            out.push_back(-1);
            while (*p && !std::isspace(static_cast<unsigned char>(*p))) ++p;
            continue;
        }
        char* end = nullptr;
        unsigned long v = std::strtoul(p, &end, 16);
        if (end == p) break;
        out.push_back(static_cast<int16_t>(v & 0xFF));
        p = end;
    }
    return out;
}

#ifdef BL_BUILD_SETUP
std::string format_hex_bytes(const std::vector<uint8_t>& bytes) {
    std::string out;
    char buf[4]{};
    for (size_t i = 0; i < bytes.size(); ++i) {
        if (i > 0) out.push_back(' ');
        std::snprintf(buf, sizeof(buf), "%02X", bytes[i]);
        out.append(buf);
    }
    return out;
}

std::string format_hex_pattern(const std::vector<int16_t>& pat) {
    std::string out;
    char buf[4]{};
    for (size_t i = 0; i < pat.size(); ++i) {
        if (i > 0) out.push_back(' ');
        if (pat[i] < 0) {
            out.append("??");
        } else {
            std::snprintf(buf, sizeof(buf), "%02X", static_cast<unsigned>(pat[i] & 0xFF));
            out.append(buf);
        }
    }
    return out;
}

const char* kind_to_str(DeviceKind kind) {
    switch (kind) {
        case DeviceKind::Mouse:    return "mouse";
        case DeviceKind::Gamepad:  return "gamepad";
        case DeviceKind::Headset:  return "headset";
        case DeviceKind::Keyboard: return "keyboard";
        default:                   return "generic";
    }
}
#endif

DeviceKind str_to_kind(const std::string& s) {
    std::string low = to_lower_ascii(s);
    if (low == "mouse") return DeviceKind::Mouse;
    if (low == "gamepad" || low == "controller") return DeviceKind::Gamepad;
    if (low == "headset" || low == "headphone") return DeviceKind::Headset;
    if (low == "keyboard") return DeviceKind::Keyboard;
    return DeviceKind::Generic;
}

std::vector<DeviceProtocolRule> load_protocol_rules_from_string(const std::string& content) {
    std::vector<DeviceProtocolRule> rules;
    DeviceProtocolRule cur;
    bool in_section = false;

    auto flush = [&]() {
        if (in_section && (cur.vid != 0 || cur.usage_page != 0 || cur.ble_addr != 0)) {
            if (cur.id.empty()) {
                char buf[40]{};
                if (cur.ble_addr != 0) {
                    std::snprintf(buf, sizeof(buf), "ble:%012llx", static_cast<unsigned long long>(cur.ble_addr));
                } else {
                    std::snprintf(buf, sizeof(buf), "cfg:%04x:%04x", cur.vid, cur.pid);
                }
                cur.id = buf;
            }
            rules.push_back(std::move(cur));
        }
        cur = DeviceProtocolRule{};
    };

    size_t pos = 0;
    while (pos < content.size()) {
        size_t nl = content.find('\n', pos);
        std::string line = (nl == std::string::npos) ? content.substr(pos) : content.substr(pos, nl - pos);
        pos = (nl == std::string::npos) ? content.size() : nl + 1;

        if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF &&
            static_cast<unsigned char>(line[1]) == 0xBB && static_cast<unsigned char>(line[2]) == 0xBF) {
            line.erase(0, 3);
        }
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;

        if (line == "[device]") {
            flush();
            in_section = true;
            continue;
        }
        if (line.size() >= 2 && line.front() == '[' && line.back() == ']') {
            flush();
            in_section = false;
            continue;
        }
        if (!in_section) continue;

        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = to_lower_ascii(trim(line.substr(0, eq)));
        std::string v = trim(line.substr(eq + 1));

        if (k == "id") cur.id = v;
        else if (k == "name") cur.name = v;
        else if (k == "kind") cur.kind = str_to_kind(v);
        else if (k == "vid") cur.vid = parse_hex16(v);
        else if (k == "pid") cur.pid = parse_hex16(v);
        else if (k == "pid_min") cur.pid_min = parse_hex16(v);
        else if (k == "pid_max") cur.pid_max = parse_hex16(v);
        else if (k == "usage_page") cur.usage_page = parse_hex16(v);
        else if (k == "usage") cur.usage = parse_hex16(v);
        else if (k == "in_len") cur.req_in_len = static_cast<uint16_t>(std::clamp(parse_int_val(v, 0), 0, 4096));
        else if (k == "out_len") cur.req_out_len = static_cast<uint16_t>(std::clamp(parse_int_val(v, 0), 0, 4096));
        else if (k == "product_contains") cur.product_contains = v;
        else if (k == "engine") cur.engine = to_lower_ascii(v);
        else if (k == "tx_hex") cur.tx_bytes = parse_hex_bytes(v);
        else if (k == "feature_report_id") cur.feature_report_id = static_cast<uint8_t>(parse_int_val(v, 0) & 0xFF);
        else if (k == "match_offset") cur.match_offset = parse_int_val(v, -1);
        else if (k == "match_value") cur.match_value = static_cast<uint8_t>(parse_hex16(v) & 0xFF);
        else if (k == "match_hex") cur.match_pattern = parse_hex_pattern(v);
        else if (k == "bat_offset") cur.bat_offset = parse_int_val(v, 6);
        else if (k == "bat_mask") cur.bat_mask = static_cast<uint8_t>(parse_hex16(v) & 0xFF);
        else if (k == "bat_shift") cur.bat_shift = static_cast<uint8_t>(std::clamp(parse_int_val(v, 0), 0, 7));
        else if (k == "bat_format") {
            std::string fmt = to_lower_ascii(v);
            if (fmt == "u16le") cur.bat_width = 2;
            else if (fmt == "u16be") cur.bat_width = 3;
            else cur.bat_width = 1;
        }
        else if (k == "bat_invert") cur.bat_invert = (parse_int_val(v, 0) != 0);
        else if (k == "bat_zero_full") cur.bat_zero_full = (parse_int_val(v, 0) != 0);
        else if (k == "bat_min") cur.bat_min = std::max(0, parse_int_val(v, 0));
        else if (k == "bat_max") cur.bat_max = std::max(1, parse_int_val(v, 100));
        else if (k == "online_offset") cur.online_offset = parse_int_val(v, -1);
        else if (k == "online_value") cur.online_value = static_cast<int>(parse_hex16(v) & 0xFF);
        else if (k == "chg_offset") cur.chg_offset = parse_int_val(v, -1);
        else if (k == "chg_mask") cur.chg_mask = static_cast<uint8_t>(parse_hex16(v) & 0xFF);
        else if (k == "chg_value") cur.chg_value = static_cast<int>(parse_hex16(v) & 0xFF);
        else if (k == "tx2_hex") cur.tx2_bytes = parse_hex_bytes(v);
        else if (k == "match2_hex") cur.match2_pattern = parse_hex_pattern(v);
        else if (k == "match2_offset") cur.match2_offset = std::max(0, parse_int_val(v, 0));
        else if (k == "delay_ms") cur.delay_ms = static_cast<uint16_t>(std::clamp(parse_int_val(v, 0), 0, 500));
        else if (k == "read_retries") cur.read_retries = static_cast<uint8_t>(std::clamp(parse_int_val(v, 5), 1, 12));
        else if (k == "checksum") cur.checksum = to_lower_ascii(v);
        else if (k == "ble_addr") cur.ble_addr = parse_ble_mac(v);
        else if (k == "xinput_gate") cur.xinput_gate = (parse_int_val(v, 1) != 0);
    }
    flush();
    return rules;
}

std::vector<DeviceProtocolRule> load_protocol_rules(const std::wstring& file_path) {
    FILE* fp = _wfopen(file_path.c_str(), L"rb");
    if (!fp) return {};

    std::string content;
    char chunk[2048];
    size_t n = 0;
    while ((n = std::fread(chunk, 1, sizeof(chunk), fp)) > 0) {
        content.append(chunk, n);
    }
    std::fclose(fp);
    return load_protocol_rules_from_string(content);
}

DeviceAliasMap load_device_aliases_from_string(const std::string& content) {
    DeviceAliasMap aliases;
    bool in_alias = false;
    size_t pos = 0;
    while (pos < content.size()) {
        size_t nl = content.find('\n', pos);
        std::string line = (nl == std::string::npos) ? content.substr(pos) : content.substr(pos, nl - pos);
        pos = (nl == std::string::npos) ? content.size() : nl + 1;

        if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF &&
            static_cast<unsigned char>(line[1]) == 0xBB && static_cast<unsigned char>(line[2]) == 0xBF) {
            line.erase(0, 3);
        }
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;

        if (line.size() >= 2 && line.front() == '[' && line.back() == ']') {
            in_alias = (to_lower_ascii(line) == "[alias]");
            continue;
        }
        if (!in_alias) continue;

        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trim(line.substr(0, eq));
        std::string v = trim(line.substr(eq + 1));
        if (!k.empty() && !v.empty()) {
            std::wstring wv = utf8_to_wide(v);
            if (!wv.empty()) {
                aliases[k] = std::move(wv);
            }
        }
    }
    return aliases;
}

DeviceAliasMap load_device_aliases(const std::wstring& file_path) {
    FILE* fp = _wfopen(file_path.c_str(), L"rb");
    if (!fp) return {};

    std::string content;
    char chunk[2048];
    size_t n = 0;
    while ((n = std::fread(chunk, 1, sizeof(chunk), fp)) > 0) {
        content.append(chunk, n);
    }
    std::fclose(fp);
    return load_device_aliases_from_string(content);
}

#ifdef BL_BUILD_SETUP
std::vector<DeviceProtocolRule> merge_protocol_rules(const std::vector<DeviceProtocolRule>& base,
                                                     const std::vector<DeviceProtocolRule>& extra) {
    std::vector<DeviceProtocolRule> out = base;
    for (const auto& er : extra) {
        bool replaced = false;
        for (auto& br : out) {
            if (!er.id.empty() && br.id == er.id) {
                br = er;
                replaced = true;
                break;
            }
        }
        if (!replaced) out.push_back(er);
    }
    return out;
}

bool save_protocol_rules(const std::wstring& file_path,
                         const std::vector<DeviceProtocolRule>& rules,
                         const std::string& header_comment,
                         const DeviceAliasMap* aliases) {
    FILE* fp = _wfopen(file_path.c_str(), L"wb");
    if (!fp) return false;

    if (!header_comment.empty()) {
        std::fprintf(fp, "%s\n\n", header_comment.c_str());
    }

    for (const auto& r : rules) {
        std::fprintf(fp, "[device]\n");
        std::fprintf(fp, "id=%s\n", r.id.c_str());
        std::fprintf(fp, "name=%s\n", r.name.c_str());
        std::fprintf(fp, "kind=%s\n", kind_to_str(r.kind));
        if (r.is_ble_sidechannel()) {
            std::fprintf(fp, "engine=%s\n", r.engine.c_str());
            if (r.engine == "ble_apple") {
                std::fprintf(fp, "vid=%04X\n", r.vid ? r.vid : 0x004Cu);
                std::fprintf(fp, "pid=%04X\n", r.pid);
                std::fprintf(fp, "xinput_gate=0\n");
            } else {
                std::fprintf(fp, "ble_addr=%012llX\n", static_cast<unsigned long long>(r.ble_addr));
                std::fprintf(fp, "xinput_gate=%d\n", r.xinput_gate ? 1 : 0);
            }
            std::fprintf(fp, "\n");
            continue;
        }
        std::fprintf(fp, "vid=%04X\n", r.vid);
        if (r.pid != 0) std::fprintf(fp, "pid=%04X\n", r.pid);
        if (r.pid_min != 0 || r.pid_max != 0) {
            std::fprintf(fp, "pid_min=%04X\n", r.pid_min);
            std::fprintf(fp, "pid_max=%04X\n", r.pid_max);
        }
        std::fprintf(fp, "usage_page=%04X\n", r.usage_page);
        if (r.usage != 0) std::fprintf(fp, "usage=%04X\n", r.usage);
        if (r.req_in_len != 0) std::fprintf(fp, "in_len=%u\n", static_cast<unsigned>(r.req_in_len));
        if (r.req_out_len != 0) std::fprintf(fp, "out_len=%u\n", static_cast<unsigned>(r.req_out_len));
        if (!r.product_contains.empty()) std::fprintf(fp, "product_contains=%s\n", r.product_contains.c_str());
        std::fprintf(fp, "engine=%s\n", r.engine.c_str());
        const bool is_declarative = (r.engine == "hid_query" || r.engine == "hid_feature" || r.engine == "hid_passive");
        if (is_declarative) {
            if (!r.tx_bytes.empty() && r.engine != "hid_passive") {
                std::string hx = format_hex_bytes(r.tx_bytes);
                std::fprintf(fp, "tx_hex=%s\n", hx.c_str());
            }
            if (r.engine == "hid_feature") {
                std::fprintf(fp, "feature_report_id=%d\n", static_cast<int>(r.feature_report_id));
            }
            if (!r.match_pattern.empty()) {
                if (r.match_offset > 0) std::fprintf(fp, "match_offset=%d\n", r.match_offset);
                std::string mh = format_hex_pattern(r.match_pattern);
                std::fprintf(fp, "match_hex=%s\n", mh.c_str());
            } else if (r.match_offset >= 0) {
                std::fprintf(fp, "match_offset=%d\n", r.match_offset);
                std::fprintf(fp, "match_value=%02X\n", r.match_value);
            }
            std::fprintf(fp, "bat_offset=%d\n", r.bat_offset);
            if (r.bat_mask != 0xFF) std::fprintf(fp, "bat_mask=%02X\n", r.bat_mask);
            if (r.bat_shift != 0) std::fprintf(fp, "bat_shift=%u\n", static_cast<unsigned>(r.bat_shift));
            if (r.bat_width == 2) std::fprintf(fp, "bat_format=u16le\n");
            else if (r.bat_width == 3) std::fprintf(fp, "bat_format=u16be\n");
            if (r.bat_invert) std::fprintf(fp, "bat_invert=1\n");
            if (r.bat_zero_full) std::fprintf(fp, "bat_zero_full=1\n");
            if (r.bat_min != 0) std::fprintf(fp, "bat_min=%d\n", r.bat_min);
            if (r.bat_max != 100) std::fprintf(fp, "bat_max=%d\n", r.bat_max);
            if (r.online_offset >= 0) {
                std::fprintf(fp, "online_offset=%d\n", r.online_offset);
                if (r.online_value >= 0) std::fprintf(fp, "online_value=%02X\n", static_cast<unsigned>(r.online_value));
            }
            if (r.chg_offset >= 0) {
                std::fprintf(fp, "chg_offset=%d\n", r.chg_offset);
                std::fprintf(fp, "chg_mask=%02X\n", r.chg_mask);
                if (r.chg_value >= 0) std::fprintf(fp, "chg_value=%02X\n", static_cast<unsigned>(r.chg_value));
            }
            if (!r.tx2_bytes.empty() && r.engine != "hid_passive") {
                std::string hx2 = format_hex_bytes(r.tx2_bytes);
                std::fprintf(fp, "tx2_hex=%s\n", hx2.c_str());
            }
            if (!r.match2_pattern.empty()) {
                if (r.match2_offset > 0) std::fprintf(fp, "match2_offset=%d\n", r.match2_offset);
                std::string m2 = format_hex_pattern(r.match2_pattern);
                std::fprintf(fp, "match2_hex=%s\n", m2.c_str());
            }
            if (r.delay_ms != 0) std::fprintf(fp, "delay_ms=%u\n", static_cast<unsigned>(r.delay_ms));
            if (r.read_retries != 5) std::fprintf(fp, "read_retries=%u\n", static_cast<unsigned>(r.read_retries));
            if (!r.checksum.empty()) std::fprintf(fp, "checksum=%s\n", r.checksum.c_str());
        }
        std::fprintf(fp, "\n");
    }

    if (aliases && !aliases->empty()) {
        std::vector<std::pair<std::string, std::string>> sorted;
        sorted.reserve(aliases->size());
        for (const auto& [k, wv] : *aliases) {
            std::string v = trim(wide_to_utf8(wv));
            v.erase(std::remove_if(v.begin(), v.end(), [](unsigned char c) {
                return c == '\r' || c == '\n';
            }), v.end());
            if (!k.empty() && !v.empty()) {
                sorted.emplace_back(k, std::move(v));
            }
        }
        if (!sorted.empty()) {
            std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
                return a.first < b.first;
            });
            std::fprintf(fp, "[alias]\n");
            for (const auto& [k, v] : sorted) {
                std::fprintf(fp, "%s=%s\n", k.c_str(), v.c_str());
            }
            std::fprintf(fp, "\n");
        }
    }

    std::fclose(fp);
    return true;
}
#endif

} // namespace bl
