#include "core/hid_transport.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <devpropdef.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <setupapi.h>

namespace bl {

namespace {

constexpr DEVPROPKEY kPkeyHidContainerId = {
    {0x8C7ED206, 0x3F8A, 0x4827, {0xB3, 0xAB, 0xAE, 0x9E, 0x1F, 0xAE, 0xFC, 0x6C}}, 2};

std::string query_hid_container_id(HDEVINFO dev_info, SP_DEVINFO_DATA* dev_data, const wchar_t* path) {
    if (dev_data) {
        DEVPROPTYPE type = 0;
        GUID g{};
        DWORD needed = 0;
        if (SetupDiGetDevicePropertyW(dev_info, dev_data, &kPkeyHidContainerId, &type,
                                      reinterpret_cast<PBYTE>(&g), sizeof(g), &needed, 0) &&
            type == DEVPROP_TYPE_GUID) {
            char buf[40]{};
            std::snprintf(buf, sizeof(buf),
                          "%08lx%04x%04x%02x%02x%02x%02x%02x%02x%02x%02x",
                          g.Data1, g.Data2, g.Data3,
                          g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
                          g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
            return buf;
        }
    }
    // 兜底：对设备路径去除 &colXX 后做 FNV-1a 32 位哈希
    uint32_t h = 2166136261u;
    if (path) {
        std::string norm;
        for (const wchar_t* p = path; *p; ++p) {
            wchar_t c = *p;
            if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
            norm.push_back(static_cast<char>(c & 0xFFu));
        }
        size_t pos = norm.find("&col");
        if (pos != std::string::npos) {
            size_t end = pos + 4;
            while (end < norm.size() &&
                   ((norm[end] >= '0' && norm[end] <= '9') ||
                    (norm[end] >= 'a' && norm[end] <= 'f'))) {
                ++end;
            }
            norm.erase(pos, end - pos);
        }
        for (char c : norm) {
            h ^= static_cast<uint32_t>(static_cast<unsigned char>(c));
            h *= 16777619u;
        }
    }
    char fb[12]{};
    std::snprintf(fb, sizeof(fb), "%08x", h);
    return fb;
}

std::wstring query_hid_string(HANDLE h, BOOLEAN(WINAPI* fn)(HANDLE, PVOID, ULONG)) {
    wchar_t buf[128]{};
    if (fn(h, buf, sizeof(buf))) {
        buf[127] = L'\0';
        return std::wstring(buf);
    }
    return {};
}

bool query_caps(HANDLE h, uint16_t& usage_page, uint16_t& usage,
                uint16_t& in_len, uint16_t& out_len, uint16_t& feat_len) {
    PHIDP_PREPARSED_DATA preparsed = nullptr;
    if (!HidD_GetPreparsedData(h, &preparsed) || !preparsed) {
        return false;
    }
    HIDP_CAPS caps{};
    NTSTATUS st = HidP_GetCaps(preparsed, &caps);
    HidD_FreePreparsedData(preparsed);
    if (st != HIDP_STATUS_SUCCESS) {
        return false;
    }
    usage_page = caps.UsagePage;
    usage = caps.Usage;
    in_len = caps.InputReportByteLength;
    out_len = caps.OutputReportByteLength;
    feat_len = caps.FeatureReportByteLength;
    return true;
}

} // namespace

HidDevice::~HidDevice() {
    close();
}

HidDevice::HidDevice(HidDevice&& other) noexcept
    : handle_(other.handle_),
      input_len_(other.input_len_),
      output_len_(other.output_len_),
      feature_len_(other.feature_len_) {
    other.handle_ = INVALID_HANDLE_VALUE;
}

HidDevice& HidDevice::operator=(HidDevice&& other) noexcept {
    if (this != &other) {
        close();
        handle_ = other.handle_;
        input_len_ = other.input_len_;
        output_len_ = other.output_len_;
        feature_len_ = other.feature_len_;
        other.handle_ = INVALID_HANDLE_VALUE;
    }
    return *this;
}

std::vector<HidDeviceInfo> HidDevice::enumerate(uint16_t filter_vid, uint16_t filter_pid) {
    std::vector<HidDeviceInfo> result;

    GUID hid_guid{};
    HidD_GetHidGuid(&hid_guid);

    HDEVINFO dev_info = SetupDiGetClassDevsW(
        &hid_guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (dev_info == INVALID_HANDLE_VALUE) {
        return result;
    }

    SP_DEVICE_INTERFACE_DATA iface_data{};
    iface_data.cbSize = sizeof(SP_DEVICE_INTERFACE_DATA);

    for (DWORD idx = 0; SetupDiEnumDeviceInterfaces(dev_info, nullptr, &hid_guid, idx, &iface_data); ++idx) {
        DWORD req_size = 0;
        SetupDiGetDeviceInterfaceDetailW(dev_info, &iface_data, nullptr, 0, &req_size, nullptr);
        if (req_size == 0) continue;

        std::vector<uint8_t> detail_buf(req_size);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(detail_buf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

        SP_DEVINFO_DATA dev_data{};
        dev_data.cbSize = sizeof(SP_DEVINFO_DATA);
        if (!SetupDiGetDeviceInterfaceDetailW(dev_info, &iface_data, detail, req_size, nullptr, &dev_data)) {
            continue;
        }

        // 以 0 访问权限（仅元数据查询）打开，避免触发独占或权限拒绝
        HANDLE h = CreateFileW(
            detail->DevicePath,
            0,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            continue;
        }

        HIDD_ATTRIBUTES attrs{};
        attrs.Size = sizeof(attrs);
        if (HidD_GetAttributes(h, &attrs)) {
            bool match_vid = (filter_vid == 0 || attrs.VendorID == filter_vid);
            bool match_pid = (filter_pid == 0 || attrs.ProductID == filter_pid);
            if (match_vid && match_pid) {
                HidDeviceInfo info;
                info.path = detail->DevicePath;
                info.container_id = query_hid_container_id(dev_info, &dev_data, detail->DevicePath);
                info.vid = attrs.VendorID;
                info.pid = attrs.ProductID;
                query_caps(h, info.usage_page, info.usage,
                           info.input_report_len, info.output_report_len, info.feature_report_len);
                info.product = query_hid_string(h, HidD_GetProductString);
                info.manufacturer = query_hid_string(h, HidD_GetManufacturerString);
                result.push_back(std::move(info));
            }
        }
        CloseHandle(h);
    }

    SetupDiDestroyDeviceInfoList(dev_info);
    return result;
}

bool HidDevice::open(const std::wstring& path, bool read_write) {
    close();
    DWORD access = read_write ? (GENERIC_READ | GENERIC_WRITE) : GENERIC_READ;
    handle_ = CreateFileW(
        path.c_str(),
        access,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED,
        nullptr);
    if (handle_ == INVALID_HANDLE_VALUE) {
        return false;
    }
    uint16_t up = 0, u = 0;
    query_caps(handle_, up, u, input_len_, output_len_, feature_len_);
    return true;
}

bool HidDevice::open_features_only(const std::wstring& path) {
    close();
    handle_ = CreateFileW(
        path.c_str(),
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr);
    if (handle_ == INVALID_HANDLE_VALUE) {
        return false;
    }
    uint16_t up = 0, u = 0;
    query_caps(handle_, up, u, input_len_, output_len_, feature_len_);
    return true;
}

void HidDevice::close() {
    if (handle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
    }
    input_len_ = output_len_ = feature_len_ = 0;
}

bool HidDevice::write(std::span<const uint8_t> data, uint32_t timeout_ms) const {
    if (!is_open() || data.empty()) return false;

    const size_t report_len = (output_len_ > 0) ? output_len_ : data.size();
    std::vector<uint8_t> buf(report_len, 0);
    std::memcpy(buf.data(), data.data(), std::min(buf.size(), data.size()));

    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) return false;

    DWORD written = 0;
    BOOL ok = WriteFile(handle_, buf.data(), static_cast<DWORD>(buf.size()), &written, &ov);
    if (!ok) {
        if (GetLastError() == ERROR_IO_PENDING) {
            DWORD wait = WaitForSingleObject(ov.hEvent, timeout_ms);
            if (wait == WAIT_OBJECT_0) {
                ok = GetOverlappedResult(handle_, &ov, &written, FALSE);
            } else {
                CancelIoEx(handle_, &ov);
                GetOverlappedResult(handle_, &ov, &written, TRUE);
                ok = FALSE;
            }
        }
    }

    CloseHandle(ov.hEvent);
    return ok != FALSE;
}

size_t HidDevice::read(std::vector<uint8_t>& out, uint32_t timeout_ms) const {
    if (!is_open()) return 0;

    const size_t report_len = (input_len_ > 0) ? input_len_ : 65;
    out.assign(report_len, 0);

    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) return 0;

    DWORD bytes_read = 0;
    BOOL ok = ReadFile(handle_, out.data(), static_cast<DWORD>(out.size()), &bytes_read, &ov);
    if (!ok) {
        if (GetLastError() == ERROR_IO_PENDING) {
            DWORD wait = WaitForSingleObject(ov.hEvent, timeout_ms);
            if (wait == WAIT_OBJECT_0) {
                ok = GetOverlappedResult(handle_, &ov, &bytes_read, FALSE);
            } else {
                CancelIoEx(handle_, &ov);
                GetOverlappedResult(handle_, &ov, &bytes_read, TRUE);
                ok = FALSE;
                bytes_read = 0;
            }
        } else {
            bytes_read = 0;
        }
    }

    CloseHandle(ov.hEvent);
    if (!ok) {
        out.clear();
        return 0;
    }
    out.resize(bytes_read);
    return bytes_read;
}

void HidDevice::flush_input(uint32_t max_packets) const {
    if (!is_open()) return;
    HidD_FlushQueue(handle_);
    std::vector<uint8_t> tmp;
    for (uint32_t i = 0; i < max_packets; ++i) {
        if (read(tmp, 5) == 0) break;
    }
}

bool HidDevice::set_feature(std::span<const uint8_t> data) const {
    if (!is_open() || data.empty()) return false;
    const size_t len = (feature_len_ > 0) ? feature_len_ : data.size();
    return set_feature_len(data, len);
}

bool HidDevice::set_feature_len(std::span<const uint8_t> data, size_t exact_len) const {
    if (!is_open() || data.empty() || exact_len == 0) return false;
    std::vector<uint8_t> buf(exact_len, 0);
    std::memcpy(buf.data(), data.data(), std::min(buf.size(), data.size()));
    return HidD_SetFeature(handle_, buf.data(), static_cast<ULONG>(buf.size())) != FALSE;
}

bool HidDevice::get_feature(std::vector<uint8_t>& buf, uint8_t report_id) const {
    if (!is_open()) return false;
    const size_t len = (feature_len_ > 0) ? feature_len_ : 65;
    return get_feature_len(buf, report_id, len);
}

bool HidDevice::get_feature_len(std::vector<uint8_t>& buf, uint8_t report_id, size_t exact_len) const {
    if (!is_open() || exact_len == 0) return false;
    buf.assign(exact_len, 0);
    buf[0] = report_id;
    return HidD_GetFeature(handle_, buf.data(), static_cast<ULONG>(buf.size())) != FALSE;
}

bool HidDevice::get_input_report(std::vector<uint8_t>& buf, uint8_t report_id, size_t exact_len) const {
    if (!is_open()) return false;
    const size_t len = (exact_len > 0) ? exact_len : ((input_len_ > 0) ? input_len_ : 65);
    buf.assign(len, 0);
    buf[0] = report_id;
    return HidD_GetInputReport(handle_, buf.data(), static_cast<ULONG>(buf.size())) != FALSE;
}

bool HidDevice::set_output_report(std::span<const uint8_t> data, size_t exact_len) const {
    if (!is_open() || data.empty()) return false;
    const size_t len = (exact_len > 0) ? exact_len : ((output_len_ > 0) ? output_len_ : data.size());
    std::vector<uint8_t> buf(len, 0);
    std::memcpy(buf.data(), data.data(), std::min(buf.size(), data.size()));
    return HidD_SetOutputReport(handle_, buf.data(), static_cast<ULONG>(buf.size())) != FALSE;
}

} // namespace bl
