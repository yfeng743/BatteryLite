#pragma once

#include <cstdint>
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

namespace bl::ui {

struct ThemePalette {
    bool dark = true;

    Gdiplus::Color window_bg{};
    Gdiplus::Color window_border{};
    Gdiplus::Color tile_hover{};
    Gdiplus::Color pin_active_bg{};
    Gdiplus::Color pin_active_fg{};

    Gdiplus::Color ring_track{};
    Gdiplus::Color ring_full{};      // 100%：深色页为白色，浅色页为黑色
    Gdiplus::Color ring_green{};     // >30% 且 <100%（以及充电绿）
    Gdiplus::Color ring_green_hi{};  // 充电呼吸高亮绿
    Gdiplus::Color ring_amber{};     // 21-30% 琥珀色
    Gdiplus::Color ring_red{};       // <=20% 红色
    Gdiplus::Color ring_offline{};   // 离线柔和灰

    Gdiplus::Color icon_online{};
    Gdiplus::Color icon_offline{};

    Gdiplus::Color text_primary{};
    Gdiplus::Color text_secondary{};
    Gdiplus::Color text_offline{};
};

bool is_app_dark_mode();
bool is_taskbar_dark_mode();
float get_window_dpi_scale(HWND hwnd);

ThemePalette current_palette();

// 分档电量环语义配色：
// - 离线：柔和灰
// - 充电中：绿色
// - <= 20%：红色
// - 21% - 30%：琥珀色
// - 31% - 99%：绿色
// - 100%：深色主题显示白色，浅色主题显示黑色
Gdiplus::Color ring_accent_color(const ThemePalette& p, bool online, bool charging, int percent);

} // namespace bl::ui
