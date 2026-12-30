#include "setup/setup_scanner.hpp"

#include "core/embedded_catalog.hpp"
#include "providers/bluetooth_provider.hpp"
#include "providers/ups_provider.hpp"
#include "providers/xinput_provider.hpp"
#ifdef BL_ENABLE_BLE_SIDECHANNEL
#include "providers/ble_sidechannel_provider.hpp"
#endif

#include <algorithm>
#include <bluetoothapis.h>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <devpropdef.h>
#include <map>
#include <set>
#include <setupapi.h>
#include <shellapi.h>
#include <windows.h>

namespace bl::setup {

namespace {

constexpr UINT WM_RELOAD_CONFIG = WM_APP + 11;
constexpr DEVPROPKEY kPkeyBusReportedDesc = {
    {0x540B947E, 0x8B40, 0x45BC, {0xA8, 0xA2, 0x6A, 0x0B, 0x89, 0x4C, 0xBD, 0xA2}}, 4};
constexpr DEVPROPKEY kPkeyFriendlyName = {
    {0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 14};

bool is_vendor_usage_page(uint16_t up) {
    return up >= 0xFF00 || (up & 0x00FFu) == 0x00FFu;
}

bool is_non_peripheral_device(const HidDeviceInfo& info) {
    if (info.usage_page == 0x0059) return true;                // LampArray
    if (info.vid == 0x2F4C || info.vid == 0x10D6) return true; // 主板 RGB / Actions ADFU 变砖红线
    if (info.vid == 0x046D && info.pid >= 0x0800 && info.pid <= 0x09FF) return true; // 罗技 USB 摄像头
    if (info.vid == 0x3837 && info.pid == 0x6008) return true; // 迈从 V9 充电底座
    if (info.vid == 0x1532 && (info.pid == 0x0A4C || info.pid == 0x0A59)) return true; // Wolverine V3 Pro
    if (info.vid == 0x0CF2 && info.pid == 0x7750) return true; // MSI MS-ARGB
    if (info.vid == 0xFFAA && info.pid == 0xAAFF) return true; // Tencent Virtual HID
    if (info.vid == 0x00FF && info.pid == 0xBACC) return true; // Virtual Multitouch Device
    if (info.vid == 0x17EF && info.pid == 0xF006) return true; // Lenovo EC Fn
    if (info.vid == 0x048D) return true;                       // ITE EC
    if (info.vid == 0x04F3 && info.output_report_len == 0) return true; // ELAN Touchpad
    if (info.vid == 0x37D7 && info.pid >= 0x1001 && info.pid <= 0x1004) return true; // 飞智 BS1~BS3 Pro 笔记本散热器（无电池）
    if (info.input_report_len == 0 && info.output_report_len == 0 && info.feature_report_len == 0) return true;

    std::string p = wide_to_utf8(info.product);
    std::string low = p;
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (p.find("MS-ARGB") != std::string::npos ||
        p.find("MYSTIC LIGHT") != std::string::npos ||
        p.find("HIDI2C") != std::string::npos ||
        p.find("Virtual Hid") != std::string::npos ||
        p.find("Virtual Multitouch") != std::string::npos ||
        p.find("Virtual Touch") != std::string::npos ||
        p.find("Idea5003") != std::string::npos ||
        p.find("ITE Device") != std::string::npos ||
        low.find("dfu") != std::string::npos ||
        low.find("bootloader") != std::string::npos ||
        low.find("updater") != std::string::npos ||
        low.find("aura led") != std::string::npos) {
        return true;
    }
    return false;
}

bool requires_live_verify(const DeviceProtocolRule& r) {
    if (r.engine == "rawm" || r.engine == "builtin_rawm") return false;
    if (r.vid == 0x3554 && r.pid == 0xFA09) return true; // 3554:FA09 接收器同时存在键盘(13 4A)与鼠标(08 04)
    if (r.pid != 0 || r.pid_min != 0 || r.pid_max != 0) return false;
    if (r.engine == "betop_24g" && r.usage != 0) return false;
    return r.engine == "razer" ||
           r.engine == "razer_headset" ||
           r.engine == "hidpp20" ||
           r.engine == "logitech_centurion" ||
           r.engine == "asus_rog" ||
           r.engine == "steelseries_mouse" ||
           r.engine == "steelseries_headset" ||
           r.engine == "hyperx_headset" ||
           r.engine == "corsair_headset" ||
           r.engine == "sony_inzone" ||
           r.engine == "mchose_legacy" ||
           r.engine == "bytech_mouse" ||
           r.engine == "bytech_8k" ||
           r.engine == "betop_24g" ||
           r.engine == "cmedia_headset" ||
           r.engine == "hecate_headset" ||
           r.engine == "beken_passive" ||
           r.engine == "airoha_race" ||
           r.engine == "compx_split" ||
           r.engine == "eightbitdo" ||
           r.engine == "atk_bitmouse" ||
           r.engine == "atk_holtek" ||
           r.engine == "jbl_quantum" ||
           r.engine == "jabra_gnp" ||
           r.engine == "sxs_w910" ||
           r.engine == "edifier_halo" ||
           r.engine == "a4tech_bloody" ||
           r.vid == 0x25A7 || r.vid == 0x260D || r.vid == 0x320F;
}

std::vector<XInputControllerEntry> find_xinput_controllers(const std::vector<HidDeviceInfo>& all_hid) {
    std::set<std::string> vids_with_vendor_hid;
    for (const auto& h : all_hid) {
        if (is_vendor_usage_page(h.usage_page)) {
            char vp[16]{};
            std::snprintf(vp, sizeof(vp), "%04X:%04X", h.vid, h.pid);
            vids_with_vendor_hid.insert(vp);
        }
    }

    std::vector<XInputControllerEntry> out;
    std::set<std::string> seen;

    HDEVINFO usb = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (usb == INVALID_HANDLE_VALUE) return out;

    SP_DEVINFO_DATA dd{};
    dd.cbSize = sizeof(dd);
    for (DWORD i = 0; SetupDiEnumDeviceInfo(usb, i, &dd); ++i) {
        wchar_t cls[64]{};
        SetupDiGetDeviceRegistryPropertyW(usb, &dd, SPDRP_CLASS, nullptr,
                                          reinterpret_cast<PBYTE>(cls), sizeof(cls), nullptr);
        std::wstring cls_w(cls);
        bool is_xinput = (cls_w == L"XnaComposite" || cls_w == L"XboxComposite" || cls_w == L"XboxGip");

        wchar_t inst[256]{};
        if (!SetupDiGetDeviceInstanceIdW(usb, &dd, inst, 256, nullptr)) continue;
        std::wstring inst_w(inst);
        if (inst_w.find(L"&MI_") != std::wstring::npos) continue;
        if (!is_xinput && inst_w.find(L"VID_045E&PID_028E") == std::wstring::npos) continue;

        size_t vp_pos = inst_w.find(L"VID_");
        size_t pid_pos = inst_w.find(L"&PID_");
        if (vp_pos == std::wstring::npos || pid_pos == std::wstring::npos) continue;
        std::string vp = wide_to_utf8(inst_w.substr(vp_pos + 4, 4)) + ":" +
                         wide_to_utf8(inst_w.substr(pid_pos + 5, 4));
        if (vids_with_vendor_hid.contains(vp) || !seen.insert(vp).second) continue;

        std::string name = "XInput Controller";
        DEVPROPTYPE t = 0;
        wchar_t nb[256]{};
        DWORD sz = sizeof(nb);
        if (SetupDiGetDevicePropertyW(usb, &dd, &kPkeyBusReportedDesc, &t,
                                      reinterpret_cast<PBYTE>(nb), sz, nullptr, 0) && nb[0]) {
            name = wide_to_utf8(nb);
        } else if (SetupDiGetDevicePropertyW(usb, &dd, &kPkeyFriendlyName, &t,
                                             reinterpret_cast<PBYTE>(nb), sz, nullptr, 0) && nb[0]) {
            name = wide_to_utf8(nb);
        }
        out.push_back(XInputControllerEntry{vp, name});
    }
    SetupDiDestroyDeviceInfoList(usb);
    return out;
}

std::wstring ensure_and_find_external_catalog() {
    std::wstring dir = get_exe_dir();
    std::wstring local_cat = dir + L"\\catalog\\protocols.conf";
    std::wstring parent_cat = dir + L"\\..\\catalog\\protocols.conf";

    if (GetFileAttributesW(local_cat.c_str()) != INVALID_FILE_ATTRIBUTES) return local_cat;
    if (GetFileAttributesW(parent_cat.c_str()) != INVALID_FILE_ATTRIBUTES) return parent_cat;

    std::wstring cat_dir = dir + L"\\catalog";
    CreateDirectoryW(cat_dir.c_str(), nullptr);
    FILE* fp = _wfopen(local_cat.c_str(), L"wb");
    if (fp) {
        std::fputs(kEmbeddedCatalogConf, fp);
        std::fclose(fp);
    }
    return local_cat;
}

std::string extract_mi_tag(const std::wstring& path) {
    std::string s = wide_to_utf8(path);
    std::string low = s;
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    size_t pos = low.find("mi_");
    if (pos != std::string::npos && pos + 5 <= s.size()) {
        std::string tag = s.substr(pos, 5);
        for (char& c : tag) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return tag;
    }
    return "-";
}

std::string format_report_ids(const std::vector<uint8_t>& ids) {
    if (ids.empty()) return "none";
    std::string out;
    char buf[8]{};
    for (size_t i = 0; i < ids.size(); ++i) {
        if (i > 0) out += ",";
        std::snprintf(buf, sizeof(buf), "0x%02X", ids[i]);
        out += buf;
    }
    return out;
}

std::string get_windows_os_label() {
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    OSVERSIONINFOW osv{};
    osv.dwOSVersionInfoSize = sizeof(osv);
    if (ntdll) {
        auto fn = reinterpret_cast<RtlGetVersionFn>(
            reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")));
        if (fn && fn(&osv) == 0 && osv.dwMajorVersion > 0) {
            const char* name = (osv.dwMajorVersion == 10 && osv.dwBuildNumber >= 22000)
                ? "Windows 11"
                : ((osv.dwMajorVersion == 10) ? "Windows 10" : "Windows");
            char buf[64]{};
            std::snprintf(buf, sizeof(buf), "%s (Build %lu) %s",
                          name, static_cast<unsigned long>(osv.dwBuildNumber),
                          (sizeof(void*) == 8) ? "x64" : "x86");
            return buf;
        }
    }
    return (sizeof(void*) == 8) ? "Windows x64" : "Windows x86";
}

struct BtRadioDiag {
    bool radio_active = false;
    bool adapter_present = false;
};

BtRadioDiag probe_bluetooth_radio_diag() {
    BtRadioDiag d;
    BLUETOOTH_FIND_RADIO_PARAMS rp{};
    rp.dwSize = sizeof(rp);
    HANDLE h_radio = nullptr;
    HBLUETOOTH_RADIO_FIND rfind = BluetoothFindFirstRadio(&rp, &h_radio);
    if (rfind) {
        d.radio_active = true;
        d.adapter_present = true;
        if (h_radio) CloseHandle(h_radio);
        BluetoothFindRadioClose(rfind);
        return d;
    }

    static constexpr GUID kGuidDevClassBluetooth = {
        0xe0cbf06c, 0xcd8b, 0x4647, {0xbb, 0x8a, 0x26, 0x3b, 0x43, 0xf0, 0xf9, 0x74}};
    HDEVINFO bth = SetupDiGetClassDevsW(&kGuidDevClassBluetooth, nullptr, nullptr, DIGCF_PRESENT);
    if (bth != INVALID_HANDLE_VALUE) {
        SP_DEVINFO_DATA dd{};
        dd.cbSize = sizeof(dd);
        if (SetupDiEnumDeviceInfo(bth, 0, &dd)) {
            d.adapter_present = true;
        }
        SetupDiDestroyDeviceInfoList(bth);
    }
    return d;
}

#ifdef BL_ENABLE_BLE_SIDECHANNEL
bool has_paired_apple_audio_device() {
    BLUETOOTH_FIND_RADIO_PARAMS rp{sizeof(BLUETOOTH_FIND_RADIO_PARAMS)};
    HANDLE h_radio = nullptr;
    HBLUETOOTH_RADIO_FIND rfind = BluetoothFindFirstRadio(&rp, &h_radio);
    if (rfind) BluetoothFindRadioClose(rfind);

    BLUETOOTH_DEVICE_SEARCH_PARAMS sp{};
    sp.dwSize = sizeof(sp);
    sp.fReturnAuthenticated = TRUE;
    sp.fReturnRemembered = TRUE;
    sp.fReturnConnected = TRUE;
    sp.fReturnUnknown = FALSE;
    sp.fIssueInquiry = FALSE;
    sp.hRadio = h_radio;

    bool found = false;
    BLUETOOTH_DEVICE_INFO btdi{};
    btdi.dwSize = sizeof(btdi);
    HBLUETOOTH_DEVICE_FIND hfind = BluetoothFindFirstDevice(&sp, &btdi);
    if (hfind) {
        do {
            std::string low = wide_to_utf8(btdi.szName);
            for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (low.find("beats") != std::string::npos ||
                low.find("airpods") != std::string::npos ||
                low.find("powerbeats") != std::string::npos ||
                low.find("solo") != std::string::npos) {
                found = true;
                break;
            }
        } while (BluetoothFindNextDevice(hfind, &btdi));
        BluetoothFindDeviceClose(hfind);
    }
    if (h_radio) CloseHandle(h_radio);
    return found;
}
#endif

std::string make_hid_runtime_id(uint16_t vid, uint16_t pid,
                                const std::string& container_id, bool multi_instance,
                                uint16_t usage_page = 0, bool dual_role = false) {
    char id_buf[80]{};
    if (dual_role && usage_page != 0) {
        if (multi_instance && !container_id.empty()) {
            std::string short_cid = container_id.substr(0, 8);
            std::snprintf(id_buf, sizeof(id_buf), "cfg:%04x:%04x:%04x#%s", vid, pid, usage_page, short_cid.c_str());
        } else {
            std::snprintf(id_buf, sizeof(id_buf), "cfg:%04x:%04x:%04x", vid, pid, usage_page);
        }
        return id_buf;
    }
    if (multi_instance && !container_id.empty()) {
        std::string short_cid = container_id.substr(0, 8);
        std::snprintf(id_buf, sizeof(id_buf), "cfg:%04x:%04x#%s", vid, pid, short_cid.c_str());
    } else {
        std::snprintf(id_buf, sizeof(id_buf), "cfg:%04x:%04x", vid, pid);
    }
    return id_buf;
}

bool is_dual_role_dongle(uint16_t vid, uint16_t pid) {
    return vid == 0x0B05 && (pid == 0x1ACE || pid == 0x1AD0);
}

std::wstring trim_wide(std::wstring s) {
    auto is_ws = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n'; };
    while (!s.empty() && is_ws(s.front())) s.erase(s.begin());
    while (!s.empty() && is_ws(s.back())) s.pop_back();
    return s;
}

std::string build_developer_feedback_report(const std::vector<HidDeviceInfo>& unknown_hid,
                                            const std::vector<XInputControllerEntry>& unresolved_xinput,
                                            const SetupScanResult& scan_res,
                                            bool deep_probe) {
    if (unknown_hid.empty() && unresolved_xinput.empty()) return {};

    size_t bt_count = 0;
    for (const auto& item : scan_res.supported_items) {
        if (item.connection == ConnectionType::Bluetooth) ++bt_count;
    }
    BtRadioDiag bt_diag = probe_bluetooth_radio_diag();

    std::string out;
    out.reserve(1600);
    char line[256]{};
    out += "----- BEGIN BATTERYLITE DEVICE REPORT -----\n";
    std::snprintf(line, sizeof(line), "App: BatteryLite-Setup v%s (%s)\n",
                  kAppVersion, scan_res.ble_edition ? "BLE" : "Standard");
    out += line;
    out += "OS: " + get_windows_os_label() + "\n";
    if (bt_diag.radio_active) {
        std::snprintf(line, sizeof(line), "Bluetooth: on (radio active, %zu paired/cached)\n", bt_count);
    } else if (bt_diag.adapter_present) {
        std::snprintf(line, sizeof(line), "Bluetooth: off/disabled (adapter present, %zu cached)\n", bt_count);
    } else {
        std::snprintf(line, sizeof(line), "Bluetooth: no adapter detected\n");
    }
    out += line;
    std::snprintf(line, sizeof(line), "Catalog: %zu rules (embedded=%zu, external=%zu)\n",
                  scan_res.catalog_rule_count,
                  scan_res.embedded_rule_count,
                  scan_res.external_rule_count);
    out += line;
    out += "ProbeMode: ";
    out += deep_probe ? "deep (--deep-probe)\n" : "strict (default safe whitelist)\n";
    out += "Privacy: local only, no username / path / serial included\n";

    // 输出已命中 2.4G 设备的状态摘要，方便排查“命中规则但读电失败/离线”问题
    for (const auto& item : scan_res.supported_items) {
        if (item.connection != ConnectionType::Wireless24G || item.vid_pid.empty()) continue;
        std::string status = item.online
            ? (item.percent.has_value()
                ? ("ok(" + std::to_string(*item.percent) + "%" + (item.charging ? ",chg" : "") + ")")
                : (item.charging ? "ok(chg)" : "ok"))
            : "offline";
        out += "[Matched] VID:PID=" + item.vid_pid
            + " Engine=" + (item.engine.empty() ? "-" : item.engine)
            + " Status=" + status + "\n";
    }

    for (const auto& u : unknown_hid) {
        auto fp = inspect_hid_report_fingerprint(u.path);
        auto sample = passive_read_hid_sample(u.path, 140);
        std::string mi = extract_mi_tag(u.path);
        std::string mfr = u.manufacturer.empty() ? "-" : wide_to_utf8(u.manufacturer);
        std::string prod = u.product.empty() ? "Unnamed HID Device" : wide_to_utf8(u.product);

        std::snprintf(line, sizeof(line),
                      "[HID] VID=%04X PID=%04X MI=%s Mfr=%s Product=%s\n",
                      u.vid, u.pid, mi.c_str(), mfr.c_str(), prod.c_str());
        out += line;
        std::snprintf(line, sizeof(line),
                      "      UP=%04X U=%04X In=%u Out=%u Feat=%u StdBatt=%s\n",
                      u.usage_page, u.usage,
                      u.input_report_len, u.output_report_len, u.feature_report_len,
                      fp.has_std_battery ? "yes" : "no");
        out += line;
        if (fp.valid) {
            out += "      InIDs=[" + format_report_ids(fp.input_report_ids)
                + "] OutIDs=[" + format_report_ids(fp.output_report_ids)
                + "] FeatIDs=[" + format_report_ids(fp.feature_report_ids) + "]\n";
        }
        if (!sample.empty()) {
            out += "      PassiveSample=" + format_hex_bytes(sample) + "\n";
        }
        if (u.vid == 0x4131 && u.pid == 0x8008) {
            out += "      Note=LiteEMF/LeadJoy standby dongle PID (power on gamepad -> 4131:830A and rescan)\n";
        }
    }

    for (const auto& x : unresolved_xinput) {
        out += "[XInput] VID:PID=" + x.vid_pid + " Name=" + x.name
            + " (Pure XInput, no vendor HID channel)\n";
    }
    if (scan_res.ble_edition && !unresolved_xinput.empty() && !bt_diag.radio_active) {
        out += "[Note] Bluetooth radio is OFF/unavailable; BLE side-channel scan skipped (enable Windows Bluetooth and rescan)\n";
    }

    if (!unknown_hid.empty()) {
        const auto& first = unknown_hid.front();
        std::string prod = first.product.empty() ? "My Wireless Device" : wide_to_utf8(first.product);
        out += "\n# Ready-to-edit [device] template (catalog/protocols.conf):\n";
        std::snprintf(line, sizeof(line),
                      "[device]\nid = custom:%04x:%04x\nname = %s\nkind = mouse\n"
                      "vid = %04X\npid = %04X\nusage_page = %04X\nusage = %04X\n"
                      "engine = hid_query\ntx_hex = 08 04\nmatch_offset = 1\nmatch_value = 04\nbat_offset = 6\n",
                      first.vid, first.pid, prod.c_str(),
                      first.vid, first.pid, first.usage_page, first.usage);
        out += line;
    }

    out += "----- END BATTERYLITE DEVICE REPORT -----\n";
    return out;
}

} // namespace

SetupScanResult run_setup_scan(bool deep_probe,
                               bool dump_feedback,
                               bool auto_accept_probed,
                               bool zh) {
    SetupScanResult res;
    res.deep_probe = deep_probe;
    res.dump_feedback = dump_feedback;
#ifdef BL_ENABLE_BLE_SIDECHANNEL
    res.ble_edition = true;
#else
    res.ble_edition = false;
#endif

    const std::wstring exe_dir = get_exe_dir();
    res.cfg_path = exe_dir + L"\\devices.conf";
    res.report_path = exe_dir + L"\\unknown_devices_report.txt";
    const std::wstring catalog_path = ensure_and_find_external_catalog();

    // 0. 读取已保存的自定义设备显示名 ([alias])
    res.aliases = load_device_aliases(res.cfg_path);

    auto apply_alias = [&](SetupDeviceItem& item) {
        item.default_name = item.name;
        if (!item.device_id.empty()) {
            auto it = res.aliases.find(item.device_id);
            if (it != res.aliases.end() && !it->second.empty()) {
                item.name = it->second;
            }
        }
    };

    // 1. 蓝牙 + 原生无线 XInput
    providers::BluetoothProvider bt_provider;
    auto bt_devs = bt_provider.poll(false);
    for (const auto& d : bt_devs) {
        SetupDeviceItem item;
        item.state = SetupItemState::BuiltIn;
        item.device_id = d.id;
        item.name = d.name;
        item.subtitle = zh
            ? (d.online ? L"蓝牙 HFP/BLE · 实时同步电量" : L"蓝牙 HFP/BLE · 离线 (上次已知电量)")
            : (d.online ? L"Bluetooth HFP/BLE · Live battery" : L"Bluetooth HFP/BLE · Offline (Last known)");
        item.engine = "Bluetooth";
        item.kind = d.kind;
        item.connection = ConnectionType::Bluetooth;
        item.percent = d.percent;
        item.online = d.online;
        item.charging = d.charging;
        apply_alias(item);
        res.supported_items.push_back(std::move(item));
    }

    providers::XInputProvider xinput_provider;
    auto xi_devs = xinput_provider.poll(false);
    for (const auto& d : xi_devs) {
        SetupDeviceItem item;
        item.state = SetupItemState::BuiltIn;
        item.device_id = d.id;
        item.name = d.name;
        item.subtitle = zh ? L"原生无线 XInput · 系统直接读电" : L"Native Wireless XInput · OS Battery";
        item.engine = "XInput";
        item.kind = DeviceKind::Gamepad;
        item.connection = ConnectionType::Wireless24G;
        item.percent = d.percent;
        item.online = true;
        item.charging = d.charging;
        apply_alias(item);
        res.supported_items.push_back(std::move(item));
    }

    providers::UpsProvider ups_provider;
    auto ups_devs = ups_provider.poll(false);
    for (const auto& d : ups_devs) {
        SetupDeviceItem item;
        item.state = SetupItemState::BuiltIn;
        item.device_id = d.id;
        item.name = d.name;
        item.subtitle = zh ? L"USB/HID UPS 不间断电源 · 系统直读" : L"USB/HID UPS · Native OS Battery";
        item.engine = "UPS";
        item.kind = DeviceKind::Generic;
        item.connection = ConnectionType::Wireless24G;
        item.percent = d.percent;
        item.online = true;
        item.charging = d.charging;
        apply_alias(item);
        res.supported_items.push_back(std::move(item));
    }

    // 2. 加载内置 + 外置协议库
    res.active_rules = load_protocol_rules(res.cfg_path);
    auto embedded_rules = load_protocol_rules_from_string(kEmbeddedCatalogConf);
    auto external_rules = load_protocol_rules(catalog_path);
    auto catalog_rules = merge_protocol_rules(embedded_rules, external_rules);
    res.embedded_rule_count = embedded_rules.size();
    res.external_rule_count = external_rules.size();
    res.catalog_rule_count = catalog_rules.size();

    auto all_hid = HidDevice::enumerate(0, 0);

    // 统计每个 VID:PID 连接了多少台独立物理接收器（用于同 VID:PID 多设备拆分，如黑武士4 + 八爪鱼4）
    std::map<std::string, std::set<std::string>> vp_containers;
    for (const auto& h : all_hid) {
        if (is_non_peripheral_device(h) || h.vid == 0) continue;
        char vp[16]{};
        std::snprintf(vp, sizeof(vp), "%04X:%04X", h.vid, h.pid);
        vp_containers[vp].insert(h.container_id);
    }

    auto find_active_rule_mut = [&](uint16_t vid, uint16_t pid, uint16_t up) -> DeviceProtocolRule* {
        for (auto& r : res.active_rules) {
            if (!r.is_ble_sidechannel() && r.vid == vid &&
                (r.pid == 0 || r.pid == pid) && (r.usage_page == 0 || r.usage_page == up)) {
                return &r;
            }
        }
        return nullptr;
    };

    std::set<std::string> handled_instances; // vp_key + "#" + container_id（允许同 VID:PID 多台物理接收器分别呈现）
    std::set<std::string> handled_vid_pid;
    std::set<std::string> skipped_wired_vp;
    std::set<std::string> seen_iface;

    // 2.1 协议库匹配
    for (const auto& h : all_hid) {
        if (is_non_peripheral_device(h)) continue;
        char vp_key[16]{};
        std::snprintf(vp_key, sizeof(vp_key), "%04X:%04X", h.vid, h.pid);
        const bool dual_role = is_dual_role_dongle(h.vid, h.pid);
        char up_suffix[12]{};
        if (dual_role) std::snprintf(up_suffix, sizeof(up_suffix), ":%04X", h.usage_page);
        std::string inst_key = std::string(vp_key) + "#" + h.container_id + up_suffix;
        if (handled_instances.contains(inst_key)) continue;

        const bool multi_inst = (vp_containers[vp_key].size() >= 2);
        bool matched_any_broad = false;
        for (const auto& cr : catalog_rules) {
            bool is_generic_compx = (cr.vid == 0);
            if (is_generic_compx && h.usage_page < 0xFF00) continue;
            if (!cr.matches_device(h.vid, h.pid, h.usage_page, h.usage, h.product,
                                   h.input_report_len, h.output_report_len)) {
                continue;
            }

            std::string prod = h.product.empty() ? cr.name : wide_to_utf8(h.product);

            if (auto* existing = find_active_rule_mut(h.vid, h.pid, h.usage_page)) {
                // 若旧版 devices.conf 用通用 hid_query/hid_feature，而新版协议库升级为专用 C++ 引擎，自动平滑升级并清空陈旧 tx/match 字段
                const bool old_generic = (existing->engine == "hid_query" || existing->engine == "hid_feature");
                const bool new_dedicated = (cr.engine != "hid_query" && cr.engine != "hid_feature" && cr.engine != "hid_passive");
                if (old_generic && new_dedicated) {
                    existing->engine = cr.engine;
                    existing->product_contains.clear();
                    existing->tx_bytes.clear();
                    existing->tx2_bytes.clear();
                    existing->match_pattern.clear();
                    existing->match2_pattern.clear();
                    existing->checksum.clear();
                    res.config_dirty = true;
                }
                handled_instances.insert(inst_key);
                handled_vid_pid.insert(vp_key);
                auto qr = query_protocol_rule(*existing, h, false, false);
                SetupDeviceItem item;
                item.state = SetupItemState::ActiveRule;
                item.device_id = make_hid_runtime_id(h.vid, h.pid, h.container_id, multi_inst, h.usage_page, dual_role);
                std::string disp = !qr.device_name.empty()
                    ? qr.device_name
                    : (existing->name.empty() ? prod : existing->name);
                item.name = utf8_to_wide(disp);
                item.vid_pid = vp_key;
                item.engine = existing->engine;
                item.kind = existing->kind;
                item.connection = ConnectionType::Wireless24G;
                item.online = qr.ok;
                item.percent = qr.percent;
                item.charging = qr.charging;
                item.subtitle = utf8_to_wide("2.4G · " + std::string(vp_key) + " · " + existing->engine);
                apply_alias(item);
                res.supported_items.push_back(std::move(item));
                break;
            }

            DeviceProtocolRule custom = cr;
            char cid[64]{};
            if (dual_role) {
                std::snprintf(cid, sizeof(cid), "auto:%04x:%04x:%04x", h.vid, h.pid, h.usage_page);
            } else {
                std::snprintf(cid, sizeof(cid), "auto:%04x:%04x", h.vid, h.pid);
            }
            custom.id = cid;
            custom.vid = h.vid;
            custom.pid = h.pid;
            custom.pid_min = 0;
            custom.pid_max = 0;
            custom.usage_page = h.usage_page;
            custom.usage = h.usage;
            custom.product_contains.clear();
            if (!h.product.empty()) custom.name = prod;

            auto qr = query_protocol_rule(custom, h, false, is_generic_compx);
            bool need_live = is_generic_compx || requires_live_verify(cr);
            if (need_live && !qr.ok) {
                if (!is_generic_compx) matched_any_broad = true;
                continue;
            }
            if (!qr.device_name.empty() && (qr.ok || !multi_inst)) {
                custom.name = qr.device_name;
            }

            handled_instances.insert(inst_key);
            handled_vid_pid.insert(vp_key);
            if (!find_active_rule_mut(h.vid, h.pid, h.usage_page)) {
                res.active_rules.push_back(custom);
                ++res.added_count;
            }

            SetupDeviceItem item;
            item.state = SetupItemState::CatalogAdded;
            item.device_id = make_hid_runtime_id(h.vid, h.pid, h.container_id, multi_inst, h.usage_page, dual_role);
            item.name = utf8_to_wide(!qr.device_name.empty() ? qr.device_name : custom.name);
            item.vid_pid = vp_key;
            item.engine = custom.engine;
            item.kind = custom.kind;
            item.connection = ConnectionType::Wireless24G;
            item.online = qr.ok;
            item.percent = qr.percent;
            item.charging = qr.charging;
            item.subtitle = utf8_to_wide("2.4G · " + std::string(vp_key) + " · " + custom.engine) +
                            (qr.ok ? L"" : (zh ? L" · 唤醒后可见" : L" · Wake to read"));
            apply_alias(item);
            res.supported_items.push_back(std::move(item));
            break;
        }

        if (!handled_instances.contains(inst_key) && matched_any_broad) {
            skipped_wired_vp.insert(vp_key);
        }
    }

    auto handle_probe_hit = [&](const std::string& vp_key, const HidDeviceInfo& h, const AutoProbeMatch& probe) {
        handled_instances.insert(vp_key + "#" + h.container_id);
        handled_vid_pid.insert(vp_key);
        const bool multi_inst = (vp_containers[vp_key].size() >= 2);
        SetupDeviceItem item;
        item.device_id = make_hid_runtime_id(h.vid, h.pid, h.container_id, multi_inst);
        item.name = utf8_to_wide(probe.synthesized_rule.name);
        item.vid_pid = vp_key;
        item.engine = probe.synthesized_rule.engine;
        item.match_reason = probe.match_reason;
        item.kind = probe.synthesized_rule.kind;
        item.connection = ConnectionType::Wireless24G;
        item.online = true;
        item.percent = probe.live_result.percent;
        item.charging = probe.live_result.charging;
        item.strong_verified = probe.strong_verified;
        item.pending_rule = probe.synthesized_rule;

        std::wstring pct_str = item.percent.has_value()
            ? (std::to_wstring(*item.percent) + L"%")
            : (zh ? L"充电中" : L"Charging");
        item.subtitle = utf8_to_wide(vp_key + " · " + probe.synthesized_rule.engine +
                                     " (" + probe.match_reason + ") · ") +
                        (zh ? L"实测 " : L"Live ") + pct_str;
        apply_alias(item);

        bool accept_now = auto_accept_probed && (probe.strong_verified || deep_probe);
        if (accept_now) {
            item.state = SetupItemState::CatalogAdded;
            res.active_rules.push_back(probe.synthesized_rule);
            ++res.added_count;
            res.supported_items.push_back(std::move(item));
        } else {
            item.state = SetupItemState::PendingConfirm;
            res.pending_items.push_back(std::move(item));
        }
    };

    // 2.2 第一点五阶段（零写入）：标准 HID 电池用量扫描
    for (const auto& h : all_hid) {
        if (h.vid == 0 || is_non_peripheral_device(h)) continue;
        char vp_key[16]{};
        std::snprintf(vp_key, sizeof(vp_key), "%04X:%04X", h.vid, h.pid);
        if (handled_vid_pid.contains(vp_key) || skipped_wired_vp.contains(vp_key)) continue;
        if (!has_standard_hid_battery_cap(h.path)) continue;

        if (const auto* existing = find_active_rule_mut(h.vid, h.pid, h.usage_page)) {
            handled_instances.insert(std::string(vp_key) + "#" + h.container_id);
            handled_vid_pid.insert(vp_key);
            const bool multi_inst = (vp_containers[vp_key].size() >= 2);
            auto qr = query_protocol_rule(*existing, h, false, false);
            SetupDeviceItem item;
            item.state = SetupItemState::ActiveRule;
            item.device_id = make_hid_runtime_id(h.vid, h.pid, h.container_id, multi_inst);
            item.name = utf8_to_wide(existing->name.empty() ? "Standard HID Battery" : existing->name);
            item.vid_pid = vp_key;
            item.engine = existing->engine;
            item.kind = existing->kind;
            item.online = qr.ok;
            item.percent = qr.percent;
            item.charging = qr.charging;
            item.subtitle = utf8_to_wide("2.4G · " + std::string(vp_key) + " · hid_std_batt");
            apply_alias(item);
            res.supported_items.push_back(std::move(item));
            continue;
        }

        auto probe = auto_probe_unlisted_hid(h, false, false);
        if (probe.matched) {
            handle_probe_hit(vp_key, h, probe);
        }
    }

    // 2.3 未收录厂商 HID 通道收集与安全自动试探
    std::vector<XInputControllerEntry> xinput_only_hid;
    std::set<std::string> seen_xinput_hid;
    std::vector<HidDeviceInfo> probe_candidates;
    for (const auto& h : all_hid) {
        if (is_non_peripheral_device(h)) continue;
        char vp_key[16]{};
        std::snprintf(vp_key, sizeof(vp_key), "%04X:%04X", h.vid, h.pid);
        if (handled_vid_pid.contains(vp_key) || skipped_wired_vp.contains(vp_key)) continue;

        bool is_vendor = is_vendor_usage_page(h.usage_page);
        bool is_gamepad = (h.usage_page == 0x0001 && h.usage == 0x0005 && !(h.vid == 0x045E && h.pid == 0x028E));
        if (!is_vendor && !is_gamepad) continue;

        std::string prod = h.product.empty() ? "Unnamed HID Device" : wide_to_utf8(h.product);
        if (is_gamepad && !is_vendor && h.output_report_len == 0 && h.feature_report_len == 0 &&
            (prod.find("XINPUT") != std::string::npos || prod.find("XInput") != std::string::npos ||
             prod.find("XBOX") != std::string::npos || prod.find("Xbox") != std::string::npos)) {
            if (seen_xinput_hid.insert(vp_key).second) {
                xinput_only_hid.push_back(XInputControllerEntry{vp_key, prod});
            }
            continue;
        }

        char ikey[36]{};
        std::snprintf(ikey, sizeof(ikey), "%s:%04X:%04X", vp_key, h.usage_page, h.usage);
        if (!seen_iface.insert(ikey).second) continue;

        if (const auto* existing = find_active_rule_mut(h.vid, h.pid, h.usage_page)) {
            handled_instances.insert(std::string(vp_key) + "#" + h.container_id);
            handled_vid_pid.insert(vp_key);
            const bool multi_inst = (vp_containers[vp_key].size() >= 2);
            auto qr = query_protocol_rule(*existing, h, false, false);
            SetupDeviceItem item;
            item.state = SetupItemState::ActiveRule;
            item.device_id = make_hid_runtime_id(h.vid, h.pid, h.container_id, multi_inst);
            item.name = utf8_to_wide(existing->name.empty() ? prod : existing->name);
            item.vid_pid = vp_key;
            item.engine = existing->engine;
            item.kind = existing->kind;
            item.online = qr.ok;
            item.percent = qr.percent;
            item.charging = qr.charging;
            item.subtitle = utf8_to_wide("2.4G · " + std::string(vp_key) + " · " + existing->engine);
            apply_alias(item);
            res.supported_items.push_back(std::move(item));
            continue;
        }

        probe_candidates.push_back(h);
    }

    for (const auto& h : probe_candidates) {
        char vp_key[16]{};
        std::snprintf(vp_key, sizeof(vp_key), "%04X:%04X", h.vid, h.pid);
        if (handled_vid_pid.contains(vp_key)) continue;

        auto probe = auto_probe_unlisted_hid(h, false, deep_probe);
        if (probe.matched) {
            handle_probe_hit(vp_key, h, probe);
        }
    }

    for (const auto& h : probe_candidates) {
        char vp_key[16]{};
        std::snprintf(vp_key, sizeof(vp_key), "%04X:%04X", h.vid, h.pid);
        if (handled_vid_pid.contains(vp_key)) continue;
        res.unknown_hid.push_back(h);
    }

    // 2.4 纯 XInput 检测与并发 BLE 侧信道扫描
    auto xinputs = find_xinput_controllers(all_hid);
    std::set<std::string> vp_with_vendor;
    for (const auto& h : all_hid) {
        if (!is_non_peripheral_device(h) && is_vendor_usage_page(h.usage_page)) {
            char vp[16]{};
            std::snprintf(vp, sizeof(vp), "%04X:%04X", h.vid, h.pid);
            vp_with_vendor.insert(vp);
        }
    }
    for (const auto& xh : xinput_only_hid) {
        if (handled_vid_pid.contains(xh.vid_pid) || vp_with_vendor.contains(xh.vid_pid)) continue;
        bool dup = false;
        for (const auto& x : xinputs) {
            if (x.vid_pid == xh.vid_pid) { dup = true; break; }
        }
        if (!dup) xinputs.push_back(xh);
    }

    bool ble_sidechannel_found = false;
#ifdef BL_ENABLE_BLE_SIDECHANNEL
    auto ble_matches = providers::scan_ble_sidechannel_gamepads(3400, false);
    const bool paired_apple_audio = has_paired_apple_audio_device();
    std::set<uint64_t> seen_ble_addrs;
    std::set<uint16_t> seen_apple_models;
    for (const auto& bm : ble_matches) {
        if (bm.engine == "ble_apple" && bm.model_id != 0) {
            seen_apple_models.insert(bm.model_id);
            char rid[32]{};
            std::snprintf(rid, sizeof(rid), "ble_apple:%04x", bm.model_id);

            bool already = false;
            std::string existing_name = bm.name;
            for (const auto& ar : res.active_rules) {
                if (ar.engine == "ble_apple" && ar.pid == bm.model_id) {
                    already = true;
                    if (!ar.name.empty()) existing_name = ar.name;
                    break;
                }
            }

            DeviceProtocolRule rule;
            rule.id = rid;
            rule.name = existing_name;
            rule.kind = DeviceKind::Headset;
            rule.vid = 0x004C;
            rule.pid = bm.model_id;
            rule.engine = "ble_apple";
            rule.xinput_gate = false;

            SetupDeviceItem item;
            item.device_id = rid;
            item.name = utf8_to_wide(existing_name);
            item.engine = "ble_apple";
            item.kind = DeviceKind::Headset;
            item.connection = ConnectionType::Bluetooth;
            item.online = true;
            item.percent = bm.percent;
            item.charging = bm.charging;
            item.strong_verified = paired_apple_audio;
            item.pending_rule = rule;

            char mhex[8]{};
            std::snprintf(mhex, sizeof(mhex), "%04X", bm.model_id);
            item.subtitle = zh
                ? (L"Apple BLE 广播 · 0x" + utf8_to_wide(mhex) + L" · 实测 " + std::to_wstring(bm.percent) + L"%")
                : (L"Apple BLE Adv · 0x" + utf8_to_wide(mhex) + L" · Live " + std::to_wstring(bm.percent) + L"%");
            apply_alias(item);

            if (already) {
                item.state = SetupItemState::ActiveRule;
                res.supported_items.push_back(std::move(item));
            } else if (paired_apple_audio || auto_accept_probed) {
                item.state = SetupItemState::CatalogAdded;
                res.active_rules.push_back(std::move(rule));
                ++res.added_count;
                res.supported_items.push_back(std::move(item));
            } else {
                // 未在本机蓝牙配对列表中找到同名 Apple/Beats 时，放入待确认区防邻居设备误加
                item.state = SetupItemState::PendingConfirm;
                res.pending_items.push_back(std::move(item));
            }
            continue;
        }

        ble_sidechannel_found = true;
        seen_ble_addrs.insert(bm.ble_addr);

        char mac_str[20]{};
        std::snprintf(mac_str, sizeof(mac_str), "%02X:%02X:%02X:%02X:%02X:%02X",
                      static_cast<unsigned>((bm.ble_addr >> 40) & 0xFF),
                      static_cast<unsigned>((bm.ble_addr >> 32) & 0xFF),
                      static_cast<unsigned>((bm.ble_addr >> 24) & 0xFF),
                      static_cast<unsigned>((bm.ble_addr >> 16) & 0xFF),
                      static_cast<unsigned>((bm.ble_addr >> 8) & 0xFF),
                      static_cast<unsigned>(bm.ble_addr & 0xFF));

        char rid[48]{};
        std::snprintf(rid, sizeof(rid), "ble:%012llx", static_cast<unsigned long long>(bm.ble_addr));
        std::string dev_id = rid;

        bool already = false;
        for (const auto& ar : res.active_rules) {
            if (ar.is_ble_sidechannel() && ar.engine != "ble_apple" && ar.ble_addr == bm.ble_addr) {
                already = true;
                dev_id = ar.id;
                break;
            }
        }
        if (!already) {
            DeviceProtocolRule rule;
            rule.id = rid;
            rule.name = bm.name;
            rule.kind = DeviceKind::Gamepad;
            rule.engine = bm.engine;
            rule.ble_addr = bm.ble_addr;
            rule.xinput_gate = !xinputs.empty() || providers::XInputProvider::is_any_connected();
            res.active_rules.push_back(std::move(rule));
            ++res.added_count;
        }

        SetupDeviceItem item;
        item.state = already ? SetupItemState::ActiveRule : SetupItemState::CatalogAdded;
        item.device_id = dev_id;
        item.name = utf8_to_wide(bm.name);
        item.subtitle = utf8_to_wide("2.4G + BLE · " + std::string(mac_str) + " · " + bm.engine);
        item.engine = bm.engine;
        item.kind = DeviceKind::Gamepad;
        item.connection = ConnectionType::Wireless24G;
        item.online = true;
        item.percent = bm.percent;
        item.charging = bm.charging;
        apply_alias(item);
        res.supported_items.push_back(std::move(item));
    }
    // 展示已配置但当前离线/休眠的 BLE 侧信道与 Apple BLE 规则
    for (const auto& ar : res.active_rules) {
        if (!ar.is_ble_sidechannel()) continue;
        if (ar.engine == "ble_apple") {
            if (seen_apple_models.contains(ar.pid)) continue;
            SetupDeviceItem item;
            item.state = SetupItemState::ActiveRule;
            item.device_id = ar.id;
            item.name = utf8_to_wide(ar.name.empty() ? "Apple/Beats Headset" : ar.name);
            item.subtitle = zh ? L"Apple BLE 广播 · 已配置 (待广播/离线)" : L"Apple BLE Adv · Configured (Offline)";
            item.engine = ar.engine;
            item.kind = DeviceKind::Headset;
            item.connection = ConnectionType::Bluetooth;
            item.online = false;
            apply_alias(item);
            res.supported_items.push_back(std::move(item));
            continue;
        }
        if (!seen_ble_addrs.contains(ar.ble_addr)) {
            SetupDeviceItem item;
            item.state = SetupItemState::ActiveRule;
            item.device_id = ar.id;
            item.name = utf8_to_wide(ar.name.empty() ? "BLE Side-Channel Gamepad" : ar.name);
            item.subtitle = utf8_to_wide("2.4G + BLE · " + ar.engine) +
                            (zh ? L" · 已配置 (休眠/离线)" : L" · Configured (Asleep/Offline)");
            item.engine = ar.engine;
            item.kind = ar.kind;
            item.connection = ConnectionType::Wireless24G;
            item.online = false;
            apply_alias(item);
            res.supported_items.push_back(std::move(item));
        }
    }
#endif

    if (!ble_sidechannel_found && xi_devs.empty()) {
        res.unresolved_xinput = xinputs;
    }

    // 3. 构建反馈报告（若传入 --dump-feedback 且无未收录设备，也强制展示所有厂商 HID 通道方便调试）
    std::vector<HidDeviceInfo> fb_hid = res.unknown_hid;
    if (dump_feedback && fb_hid.empty()) {
        std::set<std::string> seen_dump;
        for (const auto& h : all_hid) {
            if (is_non_peripheral_device(h) || !is_vendor_usage_page(h.usage_page)) continue;
            char ikey[36]{};
            std::snprintf(ikey, sizeof(ikey), "%04X:%04X:%04X:%04X", h.vid, h.pid, h.usage_page, h.usage);
            if (seen_dump.insert(ikey).second) fb_hid.push_back(h);
        }
    }
    res.feedback_report = build_developer_feedback_report(fb_hid, res.unresolved_xinput, res, deep_probe);

    // 4. 保存配置并通知运行中的 BatteryLite
    save_and_notify_setup_config(res, zh);
    return res;
}

bool save_and_notify_setup_config(SetupScanResult& res, bool zh, bool force_save) {
    bool saved = false;
    if (force_save || res.added_count > 0 || res.config_dirty ||
        GetFileAttributesW(res.cfg_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::string hdr = zh
            ? "# BatteryLite 本机专属精简设备配置（由 BatteryLite-Setup.exe 自动生成）\n"
              "# 仅包含当前电脑实际命中的外设协议与自定义名称，避免冗余扫描，保持极低内存占用。"
            : "# BatteryLite personalized device config (auto-generated by BatteryLite-Setup.exe)\n"
              "# Contains only matched device protocols & custom aliases to keep background RAM minimal.";
        saved = save_protocol_rules(res.cfg_path, res.active_rules, hdr, &res.aliases);
        res.config_saved = saved;
        if (saved) res.config_dirty = false;
    }

    if (!res.unknown_hid.empty() && !res.feedback_report.empty()) {
        FILE* rep = _wfopen(res.report_path.c_str(), L"wb");
        if (rep) {
            std::fwrite(res.feedback_report.data(), 1, res.feedback_report.size(), rep);
            std::fclose(rep);
        }
    } else if (res.unknown_hid.empty()) {
        DeleteFileW(res.report_path.c_str());
    }

    HWND running = FindWindowW(L"BatteryLiteHostWnd", nullptr);
    if (running) {
        PostMessageW(running, WM_RELOAD_CONFIG, 0, 0);
        res.notified_running_app = true;
    } else {
        res.notified_running_app = false;
    }
    return saved;
}

bool rename_supported_item(SetupScanResult& res, size_t item_idx, const std::wstring& new_name, bool zh) {
    if (item_idx >= res.supported_items.size()) return false;
    auto& item = res.supported_items[item_idx];
    if (item.device_id.empty()) return false;

    std::wstring clean = trim_wide(new_name);
    if (clean.size() > 48) clean.resize(48);

    if (clean.empty() || clean == item.default_name) {
        res.aliases.erase(item.device_id);
        item.name = item.default_name;
    } else {
        res.aliases[item.device_id] = clean;
        item.name = clean;
    }
    res.config_dirty = true;
    return save_and_notify_setup_config(res, zh, /*force_save=*/true);
}

bool confirm_pending_item(SetupScanResult& res, size_t pending_idx, bool accept, bool zh) {
    if (pending_idx >= res.pending_items.size()) return false;
    SetupDeviceItem item = std::move(res.pending_items[pending_idx]);
    res.pending_items.erase(res.pending_items.begin() + static_cast<std::ptrdiff_t>(pending_idx));

    if (accept) {
        item.state = SetupItemState::ConfirmedAdded;
        res.active_rules.push_back(item.pending_rule);
        ++res.added_count;
        res.supported_items.push_back(std::move(item));
        save_and_notify_setup_config(res, zh);
    }
    return true;
}

bool copy_utf8_to_clipboard(const std::string& utf8) {
    std::wstring w = utf8_to_wide(utf8);
    if (w.empty()) return false;
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();
    size_t bytes = (w.size() + 1) * sizeof(wchar_t);
    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hmem) {
        CloseClipboard();
        return false;
    }
    void* ptr = GlobalLock(hmem);
    if (ptr) {
        std::memcpy(ptr, w.c_str(), bytes);
        GlobalUnlock(hmem);
        SetClipboardData(CF_UNICODETEXT, hmem);
        CloseClipboard();
        return true;
    }
    GlobalFree(hmem);
    CloseClipboard();
    return false;
}

void launch_main_app() {
    std::wstring dir = get_exe_dir();
#ifdef BL_ENABLE_BLE_SIDECHANNEL
    std::wstring exe = dir + L"\\BatteryLite-BLE.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        exe = dir + L"\\BatteryLite.exe";
    }
#else
    std::wstring exe = dir + L"\\BatteryLite.exe";
#endif
    ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
}

} // namespace bl::setup
