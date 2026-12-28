#include "ui/theme.hpp"

namespace bl::ui {

namespace {

Gdiplus::Color argb(uint8_t a, uint32_t rgb) {
    return Gdiplus::Color(
        a,
        static_cast<BYTE>((rgb >> 16) & 0xFF),
        static_cast<BYTE>((rgb >> 8) & 0xFF),
        static_cast<BYTE>(rgb & 0xFF));
}

bool read_personalize_dword(const wchar_t* value_name, DWORD fallback) {
    DWORD val = fallback;
    DWORD size = sizeof(val);
    RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        value_name,
        RRF_RT_REG_DWORD,
        nullptr,
        &val,
        &size);
    return val == 0;
}

} // namespace

bool is_app_dark_mode() {
    return read_personalize_dword(L"AppsUseLightTheme", 0);
}

bool is_taskbar_dark_mode() {
    return read_personalize_dword(L"SystemUsesLightTheme", 0);
}

float get_window_dpi_scale(HWND hwnd) {
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 && hwnd) {
        auto fn = reinterpret_cast<GetDpiForWindowFn>(
            reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForWindow")));
        if (fn) {
            UINT dpi = fn(hwnd);
            if (dpi >= 96) return static_cast<float>(dpi) / 96.0f;
        }
    }
    HDC dc = GetDC(hwnd);
    int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(hwnd, dc);
    return static_cast<float>(dpi > 0 ? dpi : 96) / 96.0f;
}

ThemePalette current_palette() {
    ThemePalette p{};
    p.dark = is_app_dark_mode();

    if (p.dark) {
        p.window_bg      = argb(248, 0x1C1C1E);
        p.window_border  = argb(255, 0x343439);
        p.tile_hover     = argb(18,  0xFFFFFF);
        p.pin_active_bg  = argb(56,  0x22C55E);
        p.pin_active_fg  = argb(255, 0x4ADE80);

        p.ring_track     = argb(255, 0x3B3B3F);
        p.ring_full      = argb(255, 0xF5F5F7); // 深色页 100% -> 白色
        p.ring_green     = argb(255, 0x22C55E); // >30% -> 绿色
        p.ring_green_hi  = argb(255, 0x4ADE80); // 充电呼吸高亮绿
        p.ring_amber     = argb(255, 0xF59E0B); // 21-30% -> 琥珀色
        p.ring_red       = argb(255, 0xEF4444); // <=20% -> 红色
        p.ring_offline   = argb(255, 0x636368);

        p.icon_online    = argb(255, 0xF5F5F7);
        p.icon_offline   = argb(255, 0x8E8E93);

        p.text_primary   = argb(255, 0xF5F5F7);
        p.text_secondary = argb(255, 0x98989F);
        p.text_offline   = argb(255, 0x8E8E93);
    } else {
        p.window_bg      = argb(250, 0xF5F6F8);
        p.window_border  = argb(255, 0xD4D8E0);
        p.tile_hover     = argb(14,  0x000000);
        p.pin_active_bg  = argb(40,  0x16A34A);
        p.pin_active_fg  = argb(255, 0x15803D);

        p.ring_track     = argb(255, 0xDFE3EA);
        p.ring_full      = argb(255, 0x141518); // 浅色页 100% -> 黑色
        p.ring_green     = argb(255, 0x16A34A); // >30% -> 绿色
        p.ring_green_hi  = argb(255, 0x22C55E);
        p.ring_amber     = argb(255, 0xD97706); // 21-30% -> 琥珀色
        p.ring_red       = argb(255, 0xDC2626); // <=20% -> 红色
        p.ring_offline   = argb(255, 0xB4BAC4);

        p.icon_online    = argb(255, 0x18191D);
        p.icon_offline   = argb(255, 0x8E939E);

        p.text_primary   = argb(255, 0x111827);
        p.text_secondary = argb(255, 0x6B7280);
        p.text_offline   = argb(255, 0x8E939E);
    }
    return p;
}

Gdiplus::Color ring_accent_color(const ThemePalette& p, bool online, bool charging, int percent) {
    if (!online) return p.ring_offline;
    if (charging) return p.ring_green;
    if (percent < 0) return p.ring_offline;
    if (percent >= 100) return p.ring_full;
    if (percent <= 20) return p.ring_red;
    if (percent <= 30) return p.ring_amber;
    return p.ring_green;
}

} // namespace bl::ui
