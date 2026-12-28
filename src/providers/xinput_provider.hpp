#pragma once

#include "core/provider.hpp"

#include <string_view>
#include <vector>

namespace bl::providers {

// 路径 3：Windows 原生 XInput 无线手柄电量提供器（xinput1_4.dll 动态按需加载，零 WinRT / 近零内存开销）
// - 支持原装 Xbox 无线适配器、完整实现 Xbox GIP 电量上报的 2.4G 接收器、以及经典蓝牙 Xbox 手柄
// - 自动过滤 BATTERY_TYPE_WIRED (有线 / 伪装 045E:028E)，绝不虚报假 100%
class XInputProvider final : public IDeviceProvider {
public:
    std::string_view name() const override { return "XInput"; }
    std::vector<DeviceBattery> poll(bool verbose = false) override;

    // 极速检查当前是否有任意 XInput 手柄在线（<0.1ms），供 BLE 侧信道做门控
    static bool is_any_connected();
};

} // namespace bl::providers
