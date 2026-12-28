#include "providers/bluetooth_provider.hpp"

#include <algorithm>
#include <bluetoothapis.h>
#include <bluetoothleapis.h>
#include <cfgmgr32.h>
#include <cstdio>
#include <cwctype>
#include <devpropdef.h>
#include <setupapi.h>
#include <unordered_map>

namespace bl::providers {

namespace {

constexpr DEVPROPKEY kPkeyBtBattery = {
    {0x104EA319, 0x6EE2, 0x4701, {0xBD, 0x47, 0x8D, 0xDB, 0xF4, 0x25, 0xBB, 0xE5}}, 2};
constexpr DEVPROPKEY kPkeyBtAddress = {
    {0x2BD67D8B, 0x8BEB, 0x48D5, {0x87, 0xE0, 0x6C, 0xDA, 0x34, 0x28, 0x04, 0x0A}}, 1};
constexpr DEVPROPKEY kPkeyIsConnected = {
    {0x83DA6326, 0x97A6, 0x4088, {0x94, 0x53, 0xA1, 0x92, 0x3F, 0x57, 0x3B, 0x29}}, 15};
constexpr DEVPROPKEY kPkeyContainerId = {
    {0x8C7ED206, 0x3F8A, 0x4827, {0xB3, 0xAB, 0xAE, 0x9E, 0x1F, 0xAE, 0xFC, 0x6C}}, 2};
constexpr DEVPROPKEY kPkeyFriendlyName = {
    {0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 14};
constexpr DEVPROPKEY kPkeyDeviceDesc = {
    {0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 2};

// BLE GATT Battery Service GUID: {0000180F-0000-1000-8000-00805F9B34FB}
constexpr GUID kGuidBleBatteryService = {
    0x0000180F, 0x0000, 0x1000, {0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB}};

std::wstring to_lower_w(std::wstring s) {
    for (auto& ch : s) ch = static_cast<wchar_t>(std::towlower(ch));
    return s;
}

std::string to_upper_ascii(std::string s) {
    for (auto& ch : s) {
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    }
    return s;
}

std::string guid_to_string(const GUID& g) {
    char buf[48]{};
    std::snprintf(buf, sizeof(buf),
                  "%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                  g.Data1, g.Data2, g.Data3,
                  g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
                  g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return buf;
}

std::string format_bt_mac(const BLUETOOTH_ADDRESS& addr) {
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "%02X%02X%02X%02X%02X%02X",
                  addr.rgBytes[5], addr.rgBytes[4], addr.rgBytes[3],
                  addr.rgBytes[2], addr.rgBytes[1], addr.rgBytes[0]);
    return buf;
}

std::string extract_mac_from_instance_id(const std::wstring& inst) {
    std::string u = to_upper_ascii(wide_to_utf8(inst));
    // 匹配 DEV_8892CCE78AE1 或 &8892CCE78AE1_
    auto is_hex12 = [&](size_t pos) {
        if (pos + 12 > u.size()) return false;
        for (size_t i = 0; i < 12; ++i) {
            char c = u[pos + i];
            bool ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F');
            if (!ok) return false;
        }
        return true;
    };

    size_t p = u.find("DEV_");
    if (p != std::string::npos && is_hex12(p + 4)) {
        return u.substr(p + 4, 12);
    }

    // BTHENUM\{0000111E-...}_...&8892CCE78AE1_C00000000
    for (size_t i = u.size(); i >= 12; --i) {
        size_t start = i - 12;
        if (is_hex12(start)) {
            char prev = (start > 0) ? u[start - 1] : '&';
            char next = (start + 12 < u.size()) ? u[start + 12] : '_';
            if ((prev == '&' || prev == '_') && (next == '_' || next == '\\' || next == '\0')) {
                std::string cand = u.substr(start, 12);
                if (cand != "000000000000" && cand != "0000111E0000") {
                    return cand;
                }
            }
        }
        if (i == 12) break;
    }
    return {};
}

std::wstring read_dev_string(HDEVINFO info, SP_DEVINFO_DATA* data, const DEVPROPKEY& key) {
    DEVPROPTYPE type = 0;
    DWORD needed = 0;
    SetupDiGetDevicePropertyW(info, data, &key, &type, nullptr, 0, &needed, 0);
    if (needed == 0 || type != DEVPROP_TYPE_STRING) return {};
    std::wstring buf(needed / sizeof(wchar_t), L'\0');
    if (!SetupDiGetDevicePropertyW(info, data, &key, &type,
                                   reinterpret_cast<PBYTE>(buf.data()), needed, nullptr, 0)) {
        return {};
    }
    while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    return buf;
}

std::optional<uint8_t> read_dev_byte(HDEVINFO info, SP_DEVINFO_DATA* data, const DEVPROPKEY& key) {
    DEVPROPTYPE type = 0;
    BYTE val = 0;
    DWORD needed = 0;
    if (SetupDiGetDevicePropertyW(info, data, &key, &type, &val, sizeof(val), &needed, 0) &&
        type == DEVPROP_TYPE_BYTE) {
        return val;
    }
    return std::nullopt;
}

std::optional<bool> read_dev_bool(HDEVINFO info, SP_DEVINFO_DATA* data, const DEVPROPKEY& key) {
    DEVPROPTYPE type = 0;
    DEVPROP_BOOLEAN val = 0;
    DWORD needed = 0;
    if (SetupDiGetDevicePropertyW(info, data, &key, &type,
                                  reinterpret_cast<PBYTE>(&val), sizeof(val), &needed, 0) &&
        type == DEVPROP_TYPE_BOOLEAN) {
        return val != 0;
    }
    return std::nullopt;
}

std::optional<GUID> read_dev_guid(HDEVINFO info, SP_DEVINFO_DATA* data, const DEVPROPKEY& key) {
    DEVPROPTYPE type = 0;
    GUID g{};
    DWORD needed = 0;
    if (SetupDiGetDevicePropertyW(info, data, &key, &type,
                                  reinterpret_cast<PBYTE>(&g), sizeof(g), &needed, 0) &&
        type == DEVPROP_TYPE_GUID) {
        return g;
    }
    return std::nullopt;
}

DeviceKind kind_from_bt_cod(ULONG cod) {
    uint32_t major = (cod >> 8) & 0x1F;
    uint32_t minor = (cod >> 2) & 0x3F;
    if (major == 0x04) {
        return DeviceKind::Headset; // Audio/Video
    }
    if (major == 0x05) {
        // Peripheral: bits 7..6 => 01 Keyboard, 10 Pointing(Mouse), 11 Combo
        uint32_t sub = (minor >> 4) & 0x03;
        uint32_t low = minor & 0x0F;
        if (low == 0x01 || low == 0x02) return DeviceKind::Gamepad; // Joystick / Gamepad
        if (sub == 0x02) return DeviceKind::Mouse;
        if (sub == 0x01) return DeviceKind::Keyboard;
    }
    return DeviceKind::Generic;
}

DeviceKind infer_bt_kind(const std::wstring& name, const std::wstring& instance_id, ULONG cod) {
    DeviceKind by_cod = kind_from_bt_cod(cod);
    if (by_cod != DeviceKind::Generic) return by_cod;

    std::wstring low = to_lower_w(name);
    auto has = [&](const wchar_t* kw) { return low.find(kw) != std::wstring::npos; };

    if (has(L"mouse") || has(L"鼠标") || has(L"mx master") || has(L"viper") || has(L"deathadder")) {
        return DeviceKind::Mouse;
    }
    if (has(L"controller") || has(L"gamepad") || has(L"xbox") || has(L"dualsense") ||
        has(L"dualshock") || has(L"gamesir") || has(L"easysmx") || has(L"8bitdo") || has(L"手柄")) {
        return DeviceKind::Gamepad;
    }
    if (has(L"keyboard") || has(L"keychron") || has(L"rainy") || has(L"键盘")) {
        return DeviceKind::Keyboard;
    }
    if (has(L"headset") || has(L"headphone") || has(L"buds") || has(L"pods") || has(L"ear") ||
        has(L"enco") || has(L"oppo") || has(L"audio") || has(L"sony") || has(L"wh-") ||
        has(L"wf-") || has(L"yy29") || has(L"bose") || has(L"jbl") || has(L"beats") || has(L"耳机") ||
        to_lower_w(instance_id).find(L"0000111e") != std::wstring::npos) {
        return DeviceKind::Headset;
    }
    return DeviceKind::Generic;
}

std::wstring clean_bt_name(std::wstring name) {
    static constexpr const wchar_t* kSuffixes[] = {
        L" Hands-Free AG Audio",
        L" Hands-Free AG",
        L" Hands-Free",
        L" Stereo",
        L" Avrcp Transport",
        L" Battery Service",
    };
    for (const auto* sfx : kSuffixes) {
        size_t pos = name.find(sfx);
        if (pos != std::wstring::npos && pos > 0) {
            name.resize(pos);
        }
    }
    return name;
}

std::optional<uint8_t> read_ble_gatt_battery_level(const std::wstring& iface_path) {
    HANDLE h = CreateFileW(
        iface_path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return std::nullopt;
    }

    std::optional<uint8_t> percent;
    USHORT char_count = 0;
    HRESULT hr = BluetoothGATTGetCharacteristics(
        h, nullptr, 0, nullptr, &char_count, BLUETOOTH_GATT_FLAG_NONE);

    if ((hr == HRESULT_FROM_WIN32(ERROR_MORE_DATA) || SUCCEEDED(hr)) && char_count > 0) {
        std::vector<BTH_LE_GATT_CHARACTERISTIC> chars(char_count);
        USHORT actual = 0;
        if (SUCCEEDED(BluetoothGATTGetCharacteristics(
                h, nullptr, char_count, chars.data(), &actual, BLUETOOTH_GATT_FLAG_NONE))) {
            for (USHORT i = 0; i < actual; ++i) {
                const auto& ch = chars[i];
                if (ch.CharacteristicUuid.IsShortUuid && ch.CharacteristicUuid.Value.ShortUuid == 0x2A19) {
                    USHORT val_size = 0;
                    HRESULT hr2 = BluetoothGATTGetCharacteristicValue(
                        h, const_cast<PBTH_LE_GATT_CHARACTERISTIC>(&ch),
                        0, nullptr, &val_size, BLUETOOTH_GATT_FLAG_FORCE_READ_FROM_DEVICE);
                    DWORD flags = BLUETOOTH_GATT_FLAG_FORCE_READ_FROM_DEVICE;
                    if (val_size == 0) {
                        hr2 = BluetoothGATTGetCharacteristicValue(
                            h, const_cast<PBTH_LE_GATT_CHARACTERISTIC>(&ch),
                            0, nullptr, &val_size, BLUETOOTH_GATT_FLAG_NONE);
                        flags = BLUETOOTH_GATT_FLAG_NONE;
                    }
                    if ((hr2 == HRESULT_FROM_WIN32(ERROR_MORE_DATA) || SUCCEEDED(hr2)) && val_size > 0) {
                        std::vector<uint8_t> raw(val_size);
                        auto* val = reinterpret_cast<PBTH_LE_GATT_CHARACTERISTIC_VALUE>(raw.data());
                        if (SUCCEEDED(BluetoothGATTGetCharacteristicValue(
                                h, const_cast<PBTH_LE_GATT_CHARACTERISTIC>(&ch),
                                val_size, val, nullptr, flags)) &&
                            val->DataSize >= 1 && val->Data[0] <= 100) {
                            percent = val->Data[0];
                        }
                    }
                    break;
                }
            }
        }
    }

    CloseHandle(h);
    return percent;
}

struct BtRadioRecord {
    std::wstring name;
    bool connected = false;
    ULONG cod = 0;
};

struct AggregatedBt {
    std::string id;
    std::string mac;
    std::wstring name;
    std::wstring sample_inst;
    std::optional<uint8_t> percent;
    bool connected = false;
    ULONG cod = 0;
    bool from_ble_gatt = false;
};

} // namespace

std::vector<DeviceBattery> BluetoothProvider::poll(bool verbose) {
    // 1. 通过 Win32 原生 BluetoothFindFirstRadio + BluetoothFindFirstDevice + BluetoothGetDeviceInfo
    //    每次轮询主动拉取最新实时连接状态（避免缓存旧状态导致“后开机仍显示离线”）
    std::unordered_map<std::string, BtRadioRecord> radio_by_mac;
    std::unordered_map<std::wstring, BtRadioRecord> radio_by_name;
    {
        HANDLE h_radio = nullptr;
        BLUETOOTH_FIND_RADIO_PARAMS rparams{sizeof(BLUETOOTH_FIND_RADIO_PARAMS)};
        HBLUETOOTH_RADIO_FIND rfind = BluetoothFindFirstRadio(&rparams, &h_radio);
        if (rfind) BluetoothFindRadioClose(rfind);

        BLUETOOTH_DEVICE_SEARCH_PARAMS sp{};
        sp.dwSize = sizeof(sp);
        sp.fReturnAuthenticated = TRUE;
        sp.fReturnRemembered = TRUE;
        sp.fReturnConnected = TRUE;
        sp.fReturnUnknown = FALSE;
        sp.fIssueInquiry = FALSE;
        sp.cTimeoutMultiplier = 0;
        sp.hRadio = h_radio;

        BLUETOOTH_DEVICE_INFO btdi{};
        btdi.dwSize = sizeof(btdi);
        HBLUETOOTH_DEVICE_FIND hfind = BluetoothFindFirstDevice(&sp, &btdi);
        if (hfind) {
            do {
                // 强制刷新单个设备的实时连接状态
                BluetoothGetDeviceInfo(h_radio, &btdi);

                std::string mac = format_bt_mac(btdi.Address);
                BtRadioRecord rec;
                rec.name = btdi.szName;
                rec.connected = (btdi.fConnected != FALSE);
                rec.cod = btdi.ulClassofDevice;
                if (verbose) {
                    std::printf("[Bluetooth/Radio] MAC=%s name=%s connected=%d cod=0x%06lx\n",
                                mac.c_str(), wide_to_utf8(rec.name).c_str(),
                                rec.connected ? 1 : 0, rec.cod);
                }
                if (!rec.name.empty()) {
                    radio_by_name[to_lower_w(rec.name)] = rec;
                }
                radio_by_mac[mac] = std::move(rec);
            } while (BluetoothFindNextDevice(hfind, &btdi));
            BluetoothFindDeviceClose(hfind);
        }
        if (h_radio) CloseHandle(h_radio);
    }

    // 2. 扫描 BTHENUM / BTHLE / BTHLEDEVICE 全部节点（不限 Class，捕获挂在 System 分类的 HFP 电量！）
    //    并按 ContainerId 合并父节点连接状态与子节点电量
    std::unordered_map<std::string, AggregatedBt> by_container;

    const wchar_t* enumerators[] = {L"BTHENUM", L"BTHLE", L"BTHLEDEVICE"};
    for (const wchar_t* en : enumerators) {
        HDEVINFO dev_info = SetupDiGetClassDevsW(
            nullptr, en, nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
        if (dev_info == INVALID_HANDLE_VALUE) continue;

        SP_DEVINFO_DATA dev_data{};
        dev_data.cbSize = sizeof(dev_data);
        for (DWORD idx = 0; SetupDiEnumDeviceInfo(dev_info, idx, &dev_data); ++idx) {
            auto cid = read_dev_guid(dev_info, &dev_data, kPkeyContainerId);
            if (!cid.has_value()) continue;
            std::string ckey = guid_to_string(*cid);

            wchar_t inst_buf[256]{};
            SetupDiGetDeviceInstanceIdW(dev_info, &dev_data, inst_buf, 256, nullptr);
            std::wstring inst_id(inst_buf);

            auto bat = read_dev_byte(dev_info, &dev_data, kPkeyBtBattery);
            auto is_conn = read_dev_bool(dev_info, &dev_data, kPkeyIsConnected);
            std::wstring bt_addr_w = read_dev_string(dev_info, &dev_data, kPkeyBtAddress);
            std::string mac = bt_addr_w.empty()
                ? extract_mac_from_instance_id(inst_id)
                : to_upper_ascii(wide_to_utf8(bt_addr_w));

            // 如果既没有电量、也没有已知的 MAC/连接信息且该容器还没建条目，只先记录关键信息
            auto& agg = by_container[ckey];
            if (agg.id.empty()) agg.id = "bt:" + ckey;
            if (!mac.empty() && agg.mac.empty()) agg.mac = mac;
            if (is_conn.value_or(false)) agg.connected = true;

            if (bat.has_value() && *bat <= 100) {
                agg.percent = *bat;
                agg.sample_inst = inst_id;
                std::wstring fn = read_dev_string(dev_info, &dev_data, kPkeyFriendlyName);
                if (fn.empty()) fn = read_dev_string(dev_info, &dev_data, kPkeyDeviceDesc);
                fn = clean_bt_name(std::move(fn));
                if (!fn.empty() && agg.name.empty()) {
                    agg.name = fn;
                }
                if (verbose) {
                    std::printf("[Bluetooth/PnP] %s cid=%s mac=%s bat=%u%% node_conn=%d\n",
                                wide_to_utf8(fn).c_str(), ckey.c_str(), mac.c_str(),
                                *bat, is_conn.value_or(false) ? 1 : 0);
                }
            } else if (inst_id.find(L"DEV_") != std::wstring::npos || inst_id.find(L"Dev_") != std::wstring::npos) {
                // 父节点名字最干净（例如 "OPPO Enco Free4"）
                std::wstring fn = read_dev_string(dev_info, &dev_data, kPkeyFriendlyName);
                if (!fn.empty()) {
                    agg.name = clean_bt_name(std::move(fn));
                }
            }
        }
        SetupDiDestroyDeviceInfoList(dev_info);
    }

    // 3. 扫描 BLE GATT Battery Service (0x180F)，实时直读 1% 精度电量
    HDEVINFO ble_info = SetupDiGetClassDevsW(
        &kGuidBleBatteryService, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (ble_info != INVALID_HANDLE_VALUE) {
        SP_DEVICE_INTERFACE_DATA iface{};
        iface.cbSize = sizeof(iface);

        for (DWORD idx = 0; SetupDiEnumDeviceInterfaces(ble_info, nullptr, &kGuidBleBatteryService, idx, &iface); ++idx) {
            DWORD req = 0;
            SetupDiGetDeviceInterfaceDetailW(ble_info, &iface, nullptr, 0, &req, nullptr);
            if (req == 0) continue;

            std::vector<uint8_t> detail_buf(req);
            auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(detail_buf.data());
            detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

            SP_DEVINFO_DATA dev_data{};
            dev_data.cbSize = sizeof(dev_data);
            if (!SetupDiGetDeviceInterfaceDetailW(ble_info, &iface, detail, req, nullptr, &dev_data)) {
                continue;
            }

            auto cid = read_dev_guid(ble_info, &dev_data, kPkeyContainerId);
            std::string ckey = cid.has_value() ? guid_to_string(*cid) : wide_to_utf8(detail->DevicePath);
            auto is_conn = read_dev_bool(ble_info, &dev_data, kPkeyIsConnected);
            if (!is_conn.value_or(true)) continue;

            auto percent = read_ble_gatt_battery_level(detail->DevicePath);
            if (!percent.has_value()) continue;

            auto& agg = by_container[ckey];
            if (agg.id.empty()) agg.id = "bt:" + ckey;
            agg.percent = *percent;
            agg.connected = true;
            agg.from_ble_gatt = true;
            agg.sample_inst = detail->DevicePath;

            if (agg.name.empty()) {
                DEVINST parent_inst = 0;
                if (CM_Get_Parent(&parent_inst, dev_data.DevInst, 0) == CR_SUCCESS) {
                    wchar_t pbuf[256]{};
                    ULONG psize = sizeof(pbuf);
                    if (CM_Get_DevNode_Registry_PropertyW(parent_inst, CM_DRP_FRIENDLYNAME, nullptr, pbuf, &psize, 0) == CR_SUCCESS && pbuf[0]) {
                        agg.name = clean_bt_name(pbuf);
                    }
                }
            }
            if (verbose) {
                std::printf("[Bluetooth/BLE-GATT] %s -> %u%%\n", wide_to_utf8(agg.name).c_str(), *percent);
            }
        }
        SetupDiDestroyDeviceInfoList(ble_info);
    }

    // 4. 用 Radio 层的权威连接状态 & 名称校准每个带电量的蓝牙设备（支持 MAC 与名称双兜底）
    std::vector<DeviceBattery> result;
    for (auto& [_, agg] : by_container) {
        if (!agg.percent.has_value()) continue;

        bool matched_radio = false;
        if (!agg.mac.empty()) {
            auto it = radio_by_mac.find(agg.mac);
            if (it != radio_by_mac.end()) {
                if (!it->second.name.empty()) agg.name = it->second.name;
                if (it->second.connected) agg.connected = true;
                agg.cod = it->second.cod;
                matched_radio = true;
            }
        }
        if (!matched_radio && !agg.name.empty()) {
            auto it = radio_by_name.find(to_lower_w(agg.name));
            if (it != radio_by_name.end()) {
                if (it->second.connected) agg.connected = true;
                agg.cod = it->second.cod;
            }
        }
        if (agg.name.empty()) agg.name = L"蓝牙设备";

        DeviceBattery item;
        item.id = agg.id;
        item.name = agg.name;
        item.provider_name = agg.from_ble_gatt ? "Bluetooth-BLE" : "Bluetooth";
        item.kind = infer_bt_kind(agg.name, agg.sample_inst, agg.cod);
        item.connection = ConnectionType::Bluetooth;
        item.percent = agg.percent;
        item.online = agg.connected;
        result.push_back(std::move(item));
    }

    return result;
}

} // namespace bl::providers
