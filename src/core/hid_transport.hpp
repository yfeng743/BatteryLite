#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>
#include <windows.h>

namespace bl {

struct HidDeviceInfo {
    std::wstring path;
    std::wstring product;
    std::wstring manufacturer;
    std::string container_id; // 物理 USB 设备容器 ID（区分同 VID:PID 的多台接收器）
    uint16_t vid = 0;
    uint16_t pid = 0;
    uint16_t usage_page = 0;
    uint16_t usage = 0;
    uint16_t input_report_len = 0;
    uint16_t output_report_len = 0;
    uint16_t feature_report_len = 0;
};

// 极简 Win32 异步 HID 通信封装（带超时防卡死，不依赖第三方 hidapi DLL）
class HidDevice {
public:
    HidDevice() = default;
    ~HidDevice();

    HidDevice(const HidDevice&) = delete;
    HidDevice& operator=(const HidDevice&) = delete;
    HidDevice(HidDevice&& other) noexcept;
    HidDevice& operator=(HidDevice&& other) noexcept;

    // 枚举当前系统中所有可访问的 HID 接口
    static std::vector<HidDeviceInfo> enumerate(uint16_t filter_vid = 0, uint16_t filter_pid = 0);

    // 按设备路径打开（始终以 OVERLAPPED 模式打开，支持安全超时读取）
    bool open(const std::wstring& path, bool read_write = true);
    // 仅以 0 访问权限打开 Feature/元数据通道（可绕过 Windows 对标准鼠键集合的独占拒绝）
    bool open_features_only(const std::wstring& path);
    void close();
    bool is_open() const { return handle_ != INVALID_HANDLE_VALUE; }
    HANDLE native_handle() const { return handle_; }

    uint16_t input_report_len() const { return input_len_; }
    uint16_t output_report_len() const { return output_len_; }
    uint16_t feature_report_len() const { return feature_len_; }

    // 写入输出报告（自动按 output_report_len 补齐 0，避免 Windows ERROR_INVALID_USER_BUFFER）
    bool write(std::span<const uint8_t> data, uint32_t timeout_ms = 250) const;

    // 读取输入报告（带超时，返回实际读取字节数，超时或出错返回 0）
    size_t read(std::vector<uint8_t>& out, uint32_t timeout_ms = 250) const;

    // 清空残留输入队列
    void flush_input(uint32_t max_packets = 16) const;

    // Feature Report / 控制传输读写（供赛睿/雷蛇/海盗船/手柄/零写入快照等协议使用）
    bool set_feature(std::span<const uint8_t> data) const;
    bool set_feature_len(std::span<const uint8_t> data, size_t exact_len) const;
    bool get_feature(std::vector<uint8_t>& buf, uint8_t report_id = 0) const;
    bool get_feature_len(std::vector<uint8_t>& buf, uint8_t report_id, size_t exact_len) const;
    bool get_input_report(std::vector<uint8_t>& buf, uint8_t report_id, size_t exact_len = 0) const;
    bool set_output_report(std::span<const uint8_t> data, size_t exact_len = 0) const;

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    uint16_t input_len_ = 0;
    uint16_t output_len_ = 0;
    uint16_t feature_len_ = 0;
};

} // namespace bl
