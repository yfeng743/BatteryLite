#pragma once

#include "core/types.hpp"

#include <string_view>
#include <vector>

namespace bl {

// 所有外设电量协议模块的极简统一接口：
// 后续添加 ATK / 盖世小鸡 / 易速马 / 2.4G 耳机时，只需继承此接口并实现 poll()，
// 然后在 src/providers/registry.cpp 中注册一行即可。
class IDeviceProvider {
public:
    virtual ~IDeviceProvider() = default;

    // 模块名称（如 "Bluetooth" / "RAWM" / "ATK"）
    virtual std::string_view name() const = 0;

    // 轮询当前该模块负责的所有设备。
    // verbose = true 时允许向 stdout 输出诊断信息（用于 --probe 调试模式）。
    virtual std::vector<DeviceBattery> poll(bool verbose = false) = 0;
};

} // namespace bl
