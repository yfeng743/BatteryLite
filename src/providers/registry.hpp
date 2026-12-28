#pragma once

#include "core/provider.hpp"

#include <memory>
#include <vector>

namespace bl::providers {

// 统一设备 Provider 注册表：
// 后续添加 ATK、盖世小鸡、易速马、2.4G 耳机时，在这里注册一行即可。
std::vector<std::unique_ptr<IDeviceProvider>> create_default_providers();

} // namespace bl::providers
