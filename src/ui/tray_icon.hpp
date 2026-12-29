#pragma once

#include "core/monitor.hpp"

#include <string>
#include <vector>
#include <windows.h>

namespace bl::ui {

constexpr UINT WM_TRAY_CALLBACK        = WM_APP + 1;
constexpr UINT WM_DEVICES_UPDATED      = WM_APP + 2;
constexpr UINT WM_SHOW_EXISTING_FLYOUT = WM_APP + 10;
constexpr UINT WM_RELOAD_CONFIG        = WM_APP + 11;

constexpr UINT IDM_REFRESH_NOW         = 1002;
constexpr UINT IDM_RUN_SETUP           = 1003;
constexpr UINT IDM_TOGGLE_MULTI_ICON   = 1004;
constexpr UINT IDM_TOGGLE_OFFLINE      = 1005;
constexpr UINT IDM_TOGGLE_CHARGE_ANIM  = 1006;
constexpr UINT IDM_TOGGLE_DESKTOP_PIN  = 1007;
constexpr UINT IDM_RESET_CARD_LAYOUT   = 1008;
constexpr UINT IDM_LANG_AUTO           = 1009;
constexpr UINT IDM_LANG_ZH             = 1010;
constexpr UINT IDM_LANG_EN             = 1011;
constexpr UINT IDM_TOGGLE_AUTOSTART    = 1012;
constexpr UINT IDM_EXIT_APP            = 1013;
constexpr UINT IDM_ICON_RING           = 1014;
constexpr UINT IDM_ICON_NUMBER         = 1015;
constexpr UINT IDM_ICON_BATTERY        = 1016;
constexpr UINT IDM_TOGGLE_HOVER_PREVIEW = 1017;
constexpr UINT IDM_RESTORE_HIDDEN      = 1018;

enum class TrayIconStyle : int {
    Ring    = 0, // 圆环 + 设备轮廓（4x 满幅锐化）
    Number  = 1, // 高清粗体百分比数字 + 底部状态条（方案1）
    Battery = 2, // 像素对齐极简横向电池槽（方案3）
};

// 托盘图标管理器：
// - 默认采用清爽单图标模式（不占托盘位置；自动显示固定设备或最低电量在线设备的圆环+设备图标）
// - 可在二级单设备详情页中固定任意设备到托盘，或右键切换为每台设备独立图标
class TrayIcon {
public:
    TrayIcon();
    ~TrayIcon();

    bool create(HWND owner_hwnd);
    void destroy();

    void set_multi_icon_mode(bool enabled);
    bool multi_icon_mode() const { return multi_icon_mode_; }

    void set_icon_style(TrayIconStyle style);
    TrayIconStyle icon_style() const { return icon_style_; }

    void set_suppress_tooltip(bool suppress);
    bool get_icon_rect(UINT uid, RECT& out_rc) const;

    void set_pinned_device_id(const std::string& id);
    const std::string& pinned_device_id() const { return pinned_device_id_; }

    void set_hidden_device_ids(const std::vector<std::string>& ids);
    bool is_device_hidden(const std::string& id) const;

    void update(const MonitorSnapshot& snap);
    void recreate();

    static bool is_autostart_enabled();
    static bool set_autostart_enabled(bool enable);

    static bool read_bool_pref(const wchar_t* name, bool fallback);
    static void write_bool_pref(const wchar_t* name, bool value);
    static int read_int_pref(const wchar_t* name, int fallback);
    static void write_int_pref(const wchar_t* name, int value);
    static std::string read_str_pref(const wchar_t* name);
    static void write_str_pref(const wchar_t* name, const std::string& value);

private:
    struct IconSlot {
        UINT uid = 0;
        HICON hicon = nullptr;
        DeviceKind kind = DeviceKind::Generic;
        int percent = -2;
        bool online = false;
        bool charging = false;
        bool dark_bar = false;
        TrayIconStyle style = TrayIconStyle::Ring;
        int icon_px = 0;
        std::wstring tip;
    };

    HICON render_device_ring_icon(DeviceKind kind, int percent, bool online, bool charging);
    void clear_slots();

    HWND owner_ = nullptr;
    bool multi_icon_mode_ = false;
    bool suppress_tooltip_ = false;
    TrayIconStyle icon_style_ = TrayIconStyle::Ring;
    std::string pinned_device_id_;
    std::vector<std::string> hidden_device_ids_;
    ULONG_PTR gdiplus_token_ = 0;
    std::vector<IconSlot> slots_;
    MonitorSnapshot last_snap_;
};

} // namespace bl::ui
