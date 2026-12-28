#pragma once

#include "core/provider.hpp"

namespace bl::providers {

// 通用 Windows 蓝牙电量 Provider：
// 1. 经典蓝牙 & Windows 缓存 BLE：读取 PnP DEVPKEY_Bluetooth_Battery
// 2. BLE GATT Battery Service (0x180F / 0x2A19)：直连读取实时 1% 精度电量
class BluetoothProvider final : public IDeviceProvider {
public:
    std::string_view name() const override { return "Bluetooth"; }
    std::vector<DeviceBattery> poll(bool verbose = false) override;
};

} // namespace bl::providers
