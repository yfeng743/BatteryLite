#include "providers/ups_provider.hpp"

#include <windows.h>
#include <batclass.h>
#include <devguid.h>
#include <setupapi.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace bl::providers {

namespace {

// {72631E54-78A4-11D0-BCF7-00AA00B7B32A} GUID_DEVICE_BATTERY
constexpr GUID kGuidDeviceBattery = {
    0x72631E54, 0x78A4, 0x11D0, {0xBC, 0xF7, 0x00, 0xAA, 0x00, 0xB7, 0xB3, 0x2A}
};

std::wstring query_battery_string(HANDLE h, ULONG tag, BATTERY_QUERY_INFORMATION_LEVEL level) {
    BATTERY_QUERY_INFORMATION bqi{};
    bqi.BatteryTag = tag;
    bqi.InformationLevel = level;
    wchar_t buf[256]{};
    DWORD ret = 0;
    if (!DeviceIoControl(h, IOCTL_BATTERY_QUERY_INFORMATION,
                         &bqi, sizeof(bqi),
                         buf, sizeof(buf) - sizeof(wchar_t), &ret, nullptr) ||
        ret < sizeof(wchar_t)) {
        return {};
    }
    buf[255] = L'\0';
    return std::wstring(buf);
}

std::string make_ups_id(const std::wstring& unique_id, const std::wstring& path) {
    std::string src = wide_to_utf8(unique_id.empty() ? path : unique_id);
    std::string clean;
    clean.reserve(src.size() + 4);
    clean = "ups:";
    for (char c : src) {
        unsigned char uc = static_cast<unsigned char>(c);
        if ((uc >= 'a' && uc <= 'z') || (uc >= 'A' && uc <= 'Z') ||
            (uc >= '0' && uc <= '9') || uc == '-' || uc == '_') {
            clean.push_back(static_cast<char>(std::tolower(uc)));
        }
    }
    if (clean.size() <= 4) clean += "0";
    if (clean.size() > 64) clean.resize(64);
    return clean;
}

} // namespace

std::vector<DeviceBattery> UpsProvider::poll(bool verbose) {
    std::vector<DeviceBattery> out;

    HDEVINFO devs = SetupDiGetClassDevsW(
        &kGuidDeviceBattery, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devs == INVALID_HANDLE_VALUE) return out;

    SP_DEVICE_INTERFACE_DATA iface{};
    iface.cbSize = sizeof(iface);

    for (DWORD idx = 0; SetupDiEnumDeviceInterfaces(devs, nullptr, &kGuidDeviceBattery, idx, &iface); ++idx) {
        DWORD req = 0;
        SetupDiGetDeviceInterfaceDetailW(devs, &iface, nullptr, 0, &req, nullptr);
        if (req == 0) continue;

        std::vector<uint8_t> buf(req);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(devs, &iface, detail, req, nullptr, nullptr)) {
            continue;
        }

        HANDLE h = CreateFileW(detail->DevicePath, GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;

        ULONG wait_ms = 0;
        ULONG tag = 0;
        DWORD ret = 0;
        if (!DeviceIoControl(h, IOCTL_BATTERY_QUERY_TAG,
                             &wait_ms, sizeof(wait_ms),
                             &tag, sizeof(tag), &ret, nullptr) ||
            tag == 0) {
            CloseHandle(h);
            continue;
        }

        BATTERY_QUERY_INFORMATION bqi{};
        bqi.BatteryTag = tag;
        bqi.InformationLevel = BatteryInformation;
        BATTERY_INFORMATION bi{};
        if (!DeviceIoControl(h, IOCTL_BATTERY_QUERY_INFORMATION,
                             &bqi, sizeof(bqi),
                             &bi, sizeof(bi), &ret, nullptr)) {
            CloseHandle(h);
            continue;
        }

        // 仅收录外部 UPS（BATTERY_IS_SHORT_TERM），严格过滤笔记本/平板内置主电池
        if ((bi.Capabilities & BATTERY_IS_SHORT_TERM) == 0) {
            CloseHandle(h);
            continue;
        }

        BATTERY_WAIT_STATUS bws{};
        bws.BatteryTag = tag;
        BATTERY_STATUS bs{};
        if (!DeviceIoControl(h, IOCTL_BATTERY_QUERY_STATUS,
                             &bws, sizeof(bws),
                             &bs, sizeof(bs), &ret, nullptr)) {
            CloseHandle(h);
            continue;
        }

        std::wstring dev_name = query_battery_string(h, tag, BatteryDeviceName);
        std::wstring mfr_name = query_battery_string(h, tag, BatteryManufactureName);
        std::wstring uniq_id  = query_battery_string(h, tag, BatteryUniqueID);
        CloseHandle(h);

        std::optional<uint8_t> pct;
        if (bs.Capacity != BATTERY_UNKNOWN_CAPACITY) {
            if (bi.Capabilities & BATTERY_CAPACITY_RELATIVE) {
                if (bs.Capacity <= 100) pct = static_cast<uint8_t>(bs.Capacity);
            } else {
                ULONG full = (bi.FullChargedCapacity > 0 && bi.FullChargedCapacity != BATTERY_UNKNOWN_CAPACITY)
                    ? bi.FullChargedCapacity
                    : bi.DesignedCapacity;
                if (full > 0 && full != BATTERY_UNKNOWN_CAPACITY) {
                    uint64_t p = (static_cast<uint64_t>(bs.Capacity) * 100ull + full / 2ull) / full;
                    pct = static_cast<uint8_t>(std::min<uint64_t>(p, 100ull));
                } else if (bs.Capacity <= 100) {
                    pct = static_cast<uint8_t>(bs.Capacity);
                }
            }
        }
        if (!pct.has_value()) continue;

        std::wstring display = dev_name;
        if (display.empty()) display = mfr_name.empty() ? L"USB UPS" : (mfr_name + L" UPS");
        else if (!mfr_name.empty() && display.find(mfr_name) == std::wstring::npos) {
            display = mfr_name + L" " + display;
        }

        DeviceBattery item;
        item.id = make_ups_id(uniq_id, detail->DevicePath);
        item.name = std::move(display);
        item.provider_name = "UPS";
        item.kind = DeviceKind::Generic;
        item.connection = ConnectionType::Wireless24G; // 有线/外置供电设备
        item.percent = pct;
        item.charging = (bs.PowerState & BATTERY_CHARGING) != 0;
        item.online = true;

        if (verbose) {
            std::printf("[UPS] %s -> %u%% chg=%d (on_ac=%d)\n",
                        wide_to_utf8(item.name).c_str(), *pct,
                        item.charging ? 1 : 0,
                        (bs.PowerState & BATTERY_POWER_ON_LINE) ? 1 : 0);
        }
        out.push_back(std::move(item));
    }

    SetupDiDestroyDeviceInfoList(devs);
    return out;
}

} // namespace bl::providers
