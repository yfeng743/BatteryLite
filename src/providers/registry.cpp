#include "providers/registry.hpp"

#include "core/config.hpp"
#include "providers/bluetooth_provider.hpp"
#include "providers/config_hid_provider.hpp"
#include "providers/ups_provider.hpp"
#include "providers/xinput_provider.hpp"
#ifdef BL_ENABLE_BLE_SIDECHANNEL
#include "providers/ble_sidechannel_provider.hpp"
#endif

namespace bl::providers {

std::vector<std::unique_ptr<IDeviceProvider>> create_default_providers() {
    std::vector<std::unique_ptr<IDeviceProvider>> list;

    // 1. Windows 通用蓝牙（经典蓝牙 HFP + BLE GATT 实时电量，开箱即用）
    list.push_back(std::make_unique<BluetoothProvider>());

    // 2. 数据驱动按需 2.4G HID 引擎：仅加载本机 devices.conf 中已匹配的设备协议
    //    （含 RAWM / 罗技 / 雷蛇 / ATK / 迈从 / ROG / 赛睿 / HyperX / 海盗船 / 手柄等，
    //      全部由 BatteryLite-Setup 检测后按需写入，实现零多余扫描与极低常驻内存）
    list.push_back(std::make_unique<ConfigHidProvider>(get_exe_dir() + L"\\devices.conf"));

    // 3. 路径 3：Windows 原生 XInput 无线手柄电量（xinput1_4.dll 动态按需加载，近零内存开销）
    list.push_back(std::make_unique<XInputProvider>());

    // 4. USB / HID UPS 不间断电源（仅 BATTERY_IS_SHORT_TERM，严格排除笔记本内置电池）
    list.push_back(std::make_unique<UpsProvider>());

#ifdef BL_ENABLE_BLE_SIDECHANNEL
    // 4. 路径 1（仅 BLE 增强版）：并发 BLE 侧信道（KRLY/QMacro + KeyLinker + 手柄 0x180F，按需启用）
    list.push_back(std::make_unique<BleSideChannelProvider>(get_exe_dir() + L"\\devices.conf"));
#endif

    return list;
}

} // namespace bl::providers
