#pragma once

#include <cstdint>
#include <windows.h>

namespace bl::i18n {

enum class LangMode : int {
    Auto = 0, // 跟随 Windows 系统语言
    ZhCN = 1, // 强制简体中文
    EnUS = 2, // 强制 English
};

struct UiStrings {
    const wchar_t* font_family;

    // 自绘右键菜单标签与内联胶囊
    const wchar_t* menu_reset_layout;
    const wchar_t* menu_autostart;
    const wchar_t* menu_exit;
    const wchar_t* menu_refresh_short;
    const wchar_t* menu_run_setup_short;
    const wchar_t* menu_desktop_pin_short;
    const wchar_t* menu_hover_preview_short;
    const wchar_t* menu_multi_icon_short;
    const wchar_t* menu_show_offline_short;
    const wchar_t* menu_restore_hidden_prefix;
    const wchar_t* menu_charge_anim_short;
    const wchar_t* menu_language_short;
    const wchar_t* menu_lang_auto_short;
    const wchar_t* menu_lang_zh_short;
    const wchar_t* menu_lang_en_short;
    const wchar_t* menu_tray_style;
    const wchar_t* menu_style_ring;
    const wchar_t* menu_style_number;
    const wchar_t* menu_style_battery;

    const wchar_t* tip_click_detail;
    const wchar_t* tip_empty;
    const wchar_t* tip_all_hidden;
    const wchar_t* tip_charging;
    const wchar_t* tip_asleep;
    const wchar_t* tip_asleep_short;
    const wchar_t* tip_offline;
    const wchar_t* tip_offline_paren;

    // 卡片与二级详情页
    const wchar_t* card_empty_title;
    const wchar_t* card_empty_hint;
    const wchar_t* card_hidden_only_title;
    const wchar_t* card_hidden_only_btn;
    const wchar_t* btn_back_all;
    const wchar_t* btn_hide_device;
    const wchar_t* btn_pin_tray;
    const wchar_t* btn_pinned_tray;
    const wchar_t* status_online;
    const wchar_t* status_offline;
    const wchar_t* status_charging;
    const wchar_t* status_charging_bolt;
    const wchar_t* status_connected_asleep;
    const wchar_t* label_protocol;
    const wchar_t* label_updated;

    const wchar_t* kind_mouse;
    const wchar_t* kind_gamepad;
    const wchar_t* kind_headset;
    const wchar_t* kind_keyboard;
    const wchar_t* kind_generic;

    const wchar_t* conn_24g;
    const wchar_t* conn_24g_short;
    const wchar_t* conn_bt;
    const wchar_t* conn_wired;
    const wchar_t* conn_unknown;
};

inline constexpr UiStrings kZhStrings = {
    L"Microsoft YaHei UI",

    L"重置卡片位置与大小",
    L"开机自动启动",
    L"退出 BatteryLite",
    L"立即刷新",
    L"检测设备协议 (Setup)",
    L"固定在桌面",
    L"悬停托盘预览",
    L"每台设备独立图标",
    L"显示离线设备",
    L"恢复已隐藏设备",
    L"充电呼吸动画",
    L"语言",
    L"自动",
    L"中文",
    L"EN",
    L"托盘图标",
    L"圆环",
    L"数字",
    L"电池",

    L"BatteryLite（点击展开详情）",
    L"BatteryLite\n未检测到无线外设（点击查看 / 右键设置）",
    L"BatteryLite\n所有设备已隐藏（点击或右键可恢复显示）",
    L" · 充电中",
    L"已连接（待唤醒）",
    L"待唤醒",
    L"离线",
    L" (离线)",

    L"未检测到已接入的无线外设",
    L"按 F5 刷新 · 右键运行 Setup 检测协议",
    L"暂无可见设备",
    L"恢复已隐藏设备",
    L"← 全部",
    L"隐藏",
    L"固定到托盘",
    L"已固定托盘",
    L"在线",
    L"已离线",
    L"充电中 ",
    L"充电中 ⚡",
    L"已连接 · 待唤醒",
    L"协议 ",
    L"更新 ",

    L"无线鼠标",
    L"游戏手柄",
    L"无线耳机",
    L"无线键盘",
    L"无线设备",

    L"2.4G 无线",
    L"2.4G",
    L"蓝牙",
    L"有线",
    L"未知",
};

inline constexpr UiStrings kEnStrings = {
    L"Segoe UI",

    L"Reset Card Position & Size",
    L"Launch at Startup",
    L"Exit BatteryLite",
    L"Refresh Now",
    L"Detect Protocols (Setup)",
    L"Pin to Desktop",
    L"Hover Tray Preview",
    L"Separate Tray Icons",
    L"Show Offline Devices",
    L"Restore Hidden",
    L"Charging Animation",
    L"Language",
    L"Auto",
    L"中文",
    L"EN",
    L"Tray Icon",
    L"Ring",
    L"Num",
    L"Batt",

    L"BatteryLite (Click for details)",
    L"BatteryLite\nNo wireless devices found (Click / Right-click)",
    L"BatteryLite\nAll devices hidden (Click / Right-click to restore)",
    L" · Charging",
    L"Connected (Asleep)",
    L"Asleep",
    L"Offline",
    L" (Offline)",

    L"No wireless devices detected",
    L"Press F5 to refresh · Right-click for Setup",
    L"No visible devices",
    L"Restore Hidden",
    L"← All",
    L"Hide",
    L"Pin to Tray",
    L"Pinned ✓",
    L"Online",
    L"Offline",
    L"Charging ",
    L"Charging ⚡",
    L"Connected · Asleep",
    L"Protocol ",
    L"Updated ",

    L"Wireless Mouse",
    L"Gamepad",
    L"Headset",
    L"Keyboard",
    L"Wireless Device",

    L"2.4G Wireless",
    L"2.4G",
    L"Bluetooth",
    L"Wired",
    L"Unknown",
};

inline LangMode& current_mode_storage() {
    static LangMode mode = LangMode::Auto;
    return mode;
}

inline bool system_is_chinese() {
    LANGID lid = GetUserDefaultUILanguage();
    return PRIMARYLANGID(lid) == LANG_CHINESE;
}

inline LangMode get_lang_mode() {
    return current_mode_storage();
}

inline void set_lang_mode(LangMode m) {
    current_mode_storage() = m;
}

inline bool is_chinese() {
    switch (current_mode_storage()) {
        case LangMode::ZhCN: return true;
        case LangMode::EnUS: return false;
        case LangMode::Auto:
        default:             return system_is_chinese();
    }
}

inline const UiStrings& tr() {
    return is_chinese() ? kZhStrings : kEnStrings;
}

inline void load_lang_from_registry() {
    DWORD val = 0;
    DWORD sz = sizeof(val);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BatteryLite", L"Language",
                     RRF_RT_REG_DWORD, nullptr, &val, &sz) == ERROR_SUCCESS) {
        if (val == 1) current_mode_storage() = LangMode::ZhCN;
        else if (val == 2) current_mode_storage() = LangMode::EnUS;
        else current_mode_storage() = LangMode::Auto;
    }
}

inline void save_lang_to_registry(LangMode m) {
    current_mode_storage() = m;
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\BatteryLite", 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        DWORD v = static_cast<DWORD>(m);
        RegSetValueExW(key, L"Language", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof(v));
        RegCloseKey(key);
    }
}

} // namespace bl::i18n
