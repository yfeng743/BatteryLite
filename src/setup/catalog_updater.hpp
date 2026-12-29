#pragma once

#include <cstddef>
#include <string>

namespace bl::setup {

struct CatalogUpdateResult {
    bool ok = false;
    size_t rule_count = 0;
    std::string source_name; // "jsDelivr" / "GitHub Raw"
    std::wstring error_msg;
    std::wstring saved_path;
};

// 仅由用户在 BatteryLite-Setup 显式点击触发的手动在线更新：
// - 动态按需 LoadLibraryW(L"winhttp.dll")，未点击绝不加载、绝不静默联网
// - 仅 HTTPS；优先 jsDelivr 公共镜像，失败自动回退 GitHub Raw
// - 强制大小上限 (256 KB)、纯文本检查、规则数校验 (>= 50 条) 与原子替换落盘
CatalogUpdateResult download_and_validate_catalog(bool zh);

} // namespace bl::setup
