#pragma once

#include "core/provider.hpp"

namespace bl::providers {

// USB / HID UPS 不间断电源 Provider（纯 Win32 GUID_DEVICE_BATTERY + BATTERY_IS_SHORT_TERM）
// 严格排除笔记本内置电池，零第三方依赖，无 UPS 时近零开销
class UpsProvider final : public IDeviceProvider {
public:
    std::string_view name() const override { return "UPS"; }
    std::vector<DeviceBattery> poll(bool verbose = false) override;
};

} // namespace bl::providers
