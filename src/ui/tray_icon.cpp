#include "ui/tray_icon.hpp"

#include "core/i18n.hpp"
#include "ui/theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <gdiplus.h>
#include <shellapi.h>
#include <string>

namespace bl::ui {

namespace {

constexpr const wchar_t* kRunRegPath   = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kRunValueName = L"BatteryLite";
constexpr const wchar_t* kPrefRegPath  = L"Software\\BatteryLite";
constexpr size_t kMaxTrayIcons = 6;

std::wstring get_self_exe_path() {
    wchar_t buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::wstring(buf, len);
}

const wchar_t* conn_short(ConnectionType c) {
    const auto& s = i18n::tr();
    switch (c) {
        case ConnectionType::Wireless24G: return s.conn_24g_short;
        case ConnectionType::Bluetooth:   return s.conn_bt;
        case ConnectionType::UsbWired:    return s.conn_wired;
    }
    return L"";
}

Gdiplus::Color tray_argb(BYTE a, uint32_t rgb) {
    return Gdiplus::Color(
        a,
        static_cast<BYTE>((rgb >> 16) & 0xFF),
        static_cast<BYTE>((rgb >> 8) & 0xFF),
        static_cast<BYTE>(rgb & 0xFF));
}

void add_rr_path(Gdiplus::GraphicsPath& p, float x, float y, float w, float h, float r) {
    float d = std::min(r * 2.0f, std::min(w, h));
    p.AddArc(x, y, d, d, 180.0f, 90.0f);
    p.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    p.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    p.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    p.CloseFigure();
}

void fill_rr_tray(Gdiplus::Graphics& g, float x, float y, float w, float h, float r, Gdiplus::Color col) {
    Gdiplus::GraphicsPath p;
    add_rr_path(p, x, y, w, h, r);
    Gdiplus::SolidBrush br(col);
    g.FillPath(&br, &p);
}

void draw_rr_tray(Gdiplus::Graphics& g, float x, float y, float w, float h, float r, Gdiplus::Color col, float pw) {
    Gdiplus::GraphicsPath p;
    add_rr_path(p, x, y, w, h, r);
    Gdiplus::Pen pen(col, pw);
    g.DrawPath(&pen, &p);
}

void draw_bolt_tray(Gdiplus::Graphics& g, float cx, float cy, float u, Gdiplus::Color col) {
    Gdiplus::SolidBrush br(col);
    Gdiplus::PointF bolt[6] = {
        { cx + u * 0.16f, cy - u * 0.95f },
        { cx - u * 0.58f, cy + u * 0.08f },
        { cx - u * 0.02f, cy + u * 0.08f },
        { cx - u * 0.18f, cy + u * 0.95f },
        { cx + u * 0.58f, cy - u * 0.10f },
        { cx + u * 0.02f, cy - u * 0.10f },
    };
    g.FillPolygon(&br, bolt, 6);
}

int get_taskbar_icon_px() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
        using GetSysMetricsForDpiFn = int(WINAPI*)(int, UINT);
        auto get_dpi = reinterpret_cast<GetDpiForWindowFn>(
            reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForWindow")));
        auto get_sm = reinterpret_cast<GetSysMetricsForDpiFn>(
            reinterpret_cast<void*>(GetProcAddress(user32, "GetSystemMetricsForDpi")));
        HWND tray_wnd = FindWindowW(L"Shell_TrayWnd", nullptr);
        if (get_dpi && get_sm && tray_wnd) {
            UINT dpi = get_dpi(tray_wnd);
            if (dpi >= 96) {
                int px = get_sm(SM_CXSMICON, dpi);
                if (px >= 16) return px;
            }
        }
    }
    return std::max(16, GetSystemMetrics(SM_CXSMICON));
}

void draw_mini_glyph(Gdiplus::Graphics& g, DeviceKind kind, bool charging,
                     float cx, float cy, float r, Gdiplus::Color col) {
    float u = r * 0.56f;
    float pw = std::max(2.2f, r * 0.165f);
    Gdiplus::Pen pen(col, pw);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    Gdiplus::SolidBrush br(col);

    if (charging) {
        draw_bolt_tray(g, cx, cy, u * 1.05f, col);
        return;
    }

    switch (kind) {
        case DeviceKind::Mouse: {
            float mw = u * 1.18f;
            float mh = u * 1.68f;
            float x = cx - mw * 0.5f;
            float y = cy - mh * 0.5f;
            draw_rr_tray(g, x, y, mw, mh, mw * 0.48f, col, pw);
            g.DrawLine(&pen, cx, y + mh * 0.22f, cx, y + mh * 0.48f);
            break;
        }
        case DeviceKind::Headset: {
            float ar = u * 0.80f;
            g.DrawArc(&pen, cx - ar, cy - ar * 0.85f, ar * 2.0f, ar * 1.85f, 180.0f, 180.0f);
            float ew = std::max(2.6f, u * 0.44f);
            float eh = std::max(3.6f, u * 0.80f);
            fill_rr_tray(g, cx - ar - ew * 0.35f, cy + u * 0.02f, ew, eh, ew * 0.4f, col);
            fill_rr_tray(g, cx + ar - ew * 0.65f, cy + u * 0.02f, ew, eh, ew * 0.4f, col);
            break;
        }
        case DeviceKind::Gamepad: {
            float gw = u * 1.72f;
            float gh = u * 1.08f;
            float x = cx - gw * 0.5f;
            float y = cy - gh * 0.5f;
            draw_rr_tray(g, x, y, gw, gh, gh * 0.46f, col, pw);
            g.DrawLine(&pen, cx - u * 0.54f, cy, cx - u * 0.16f, cy);
            g.FillEllipse(&br, cx + u * 0.24f, cy - u * 0.22f, pw * 1.25f, pw * 1.25f);
            break;
        }
        case DeviceKind::Keyboard: {
            float kw = u * 1.68f;
            float kh = u * 1.08f;
            draw_rr_tray(g, cx - kw * 0.5f, cy - kh * 0.5f, kw, kh, kh * 0.20f, col, pw);
            g.DrawLine(&pen, cx - kw * 0.28f, cy + kh * 0.22f, cx + kw * 0.28f, cy + kh * 0.22f);
            break;
        }
        default: {
            float dot = std::max(3.2f, u * 0.55f);
            g.FillEllipse(&br, cx - dot * 0.5f, cy - dot * 0.5f, dot, dot);
            break;
        }
    }
}

} // namespace

TrayIcon::TrayIcon() {
    Gdiplus::GdiplusStartupInput input{};
    Gdiplus::GdiplusStartup(&gdiplus_token_, &input, nullptr);
    // 默认单图标（不占托盘空间），右键可随时切回多设备独立图标
    multi_icon_mode_ = read_bool_pref(L"MultiTrayIconsV2", false);
    int st_val = read_int_pref(L"TrayIconStyle", 0);
    if (st_val == 1) icon_style_ = TrayIconStyle::Number;
    else if (st_val == 2) icon_style_ = TrayIconStyle::Battery;
    else icon_style_ = TrayIconStyle::Ring;
    pinned_device_id_ = read_str_pref(L"PinnedDeviceId");
}

TrayIcon::~TrayIcon() {
    destroy();
    if (gdiplus_token_ != 0) {
        Gdiplus::GdiplusShutdown(gdiplus_token_);
        gdiplus_token_ = 0;
    }
}

bool TrayIcon::create(HWND owner_hwnd) {
    owner_ = owner_hwnd;
    update(last_snap_);
    return true;
}

void TrayIcon::clear_slots() {
    for (auto& slot : slots_) {
        if (owner_) {
            NOTIFYICONDATAW nid{};
            nid.cbSize = sizeof(nid);
            nid.hWnd = owner_;
            nid.uID = slot.uid;
            Shell_NotifyIconW(NIM_DELETE, &nid);
        }
        if (slot.hicon) {
            DestroyIcon(slot.hicon);
            slot.hicon = nullptr;
        }
    }
    slots_.clear();
}

void TrayIcon::destroy() {
    clear_slots();
}

void TrayIcon::set_multi_icon_mode(bool enabled) {
    if (multi_icon_mode_ == enabled) return;
    multi_icon_mode_ = enabled;
    write_bool_pref(L"MultiTrayIconsV2", enabled);
    update(last_snap_);
}

void TrayIcon::set_icon_style(TrayIconStyle style) {
    if (icon_style_ == style) return;
    icon_style_ = style;
    write_int_pref(L"TrayIconStyle", static_cast<int>(style));
    update(last_snap_);
}

void TrayIcon::set_suppress_tooltip(bool suppress) {
    if (suppress_tooltip_ == suppress) return;
    suppress_tooltip_ = suppress;
    update(last_snap_);
}

bool TrayIcon::get_icon_rect(UINT uid, RECT& out_rc) const {
    if (!owner_) return false;
    struct BlNotifyIconId {
        DWORD cbSize;
        HWND hWnd;
        UINT uID;
        GUID guidItem;
    };
    using GetRectFn = HRESULT(WINAPI*)(const BlNotifyIconId*, RECT*);
    HMODULE shell32 = GetModuleHandleW(L"shell32.dll");
    if (!shell32) return false;
    auto fn = reinterpret_cast<GetRectFn>(
        reinterpret_cast<void*>(GetProcAddress(shell32, "Shell_NotifyIconGetRect")));
    if (!fn) return false;

    BlNotifyIconId id{};
    id.cbSize = sizeof(id);
    id.hWnd = owner_;
    id.uID = (uid != 0) ? uid : 1;
    return SUCCEEDED(fn(&id, &out_rc));
}

void TrayIcon::set_pinned_device_id(const std::string& id) {
    if (pinned_device_id_ == id) return;
    pinned_device_id_ = id;
    write_str_pref(L"PinnedDeviceId", id);
    update(last_snap_);
}

void TrayIcon::set_hidden_device_ids(const std::vector<std::string>& ids) {
    if (hidden_device_ids_ == ids) return;
    hidden_device_ids_ = ids;
    update(last_snap_);
}

bool TrayIcon::is_device_hidden(const std::string& id) const {
    return std::find(hidden_device_ids_.begin(), hidden_device_ids_.end(), id) != hidden_device_ids_.end();
}

void TrayIcon::recreate() {
    if (!owner_) return;
    for (auto& slot : slots_) {
        if (slot.hicon) DestroyIcon(slot.hicon);
    }
    slots_.clear();
    update(last_snap_);
}

void TrayIcon::update(const MonitorSnapshot& snap) {
    last_snap_ = snap;
    if (!owner_) return;

    struct DesiredIcon {
        DeviceKind kind = DeviceKind::Generic;
        int percent = -1;
        bool online = false;
        bool charging = false;
        std::wstring tip;
    };

    std::vector<DesiredIcon> desired;

    std::vector<const DeviceBattery*> visible_devs;
    std::vector<const DeviceBattery*> online_devs;
    for (const auto& d : snap.devices) {
        if (is_device_hidden(d.id)) continue;
        visible_devs.push_back(&d);
        if (d.online) online_devs.push_back(&d);
    }

    if (multi_icon_mode_ && !online_devs.empty()) {
        const auto& s = i18n::tr();
        size_t count = std::min(online_devs.size(), kMaxTrayIcons);
        for (size_t i = 0; i < count; ++i) {
            const auto& d = *online_devs[i];
            DesiredIcon di;
            di.kind = d.kind;
            di.percent = d.percent.has_value() ? static_cast<int>(*d.percent) : -1;
            di.online = true;
            di.charging = d.charging;

            di.tip = d.name + L" (" + conn_short(d.connection) + L")\n";
            if (d.percent.has_value()) {
                di.tip += std::to_wstring(*d.percent) + L"%";
                if (d.charging) di.tip += s.tip_charging;
            } else {
                di.tip += s.tip_asleep;
            }
            desired.push_back(std::move(di));
        }
    } else {
        const auto& s = i18n::tr();
        // 清爽单图标模式：优先展示用户“固定到托盘”的在线设备；否则展示最低电量在线设备
        DesiredIcon di;
        const DeviceBattery* featured = nullptr;
        if (!pinned_device_id_.empty()) {
            for (const auto* d : online_devs) {
                if (d->id == pinned_device_id_) {
                    featured = d;
                    break;
                }
            }
        }
        if (!featured) {
            int lowest = 101;
            for (const auto* d : online_devs) {
                int p = d->percent.has_value() ? static_cast<int>(*d->percent) : 101;
                if (!featured || p < lowest) {
                    lowest = p;
                    featured = d;
                }
            }
        }

        if (featured) {
            di.online = true;
            di.kind = featured->kind;
            di.percent = featured->percent.has_value() ? static_cast<int>(*featured->percent) : -1;
            di.charging = featured->charging;
        }

        std::wstring tip = s.tip_click_detail;
        int shown = 0;
        for (const auto* dp : visible_devs) {
            const auto& d = *dp;
            if (!d.online && shown >= 3) continue;
            if (shown >= 4) break;
            tip += L"\n" + d.name + L": ";
            if (d.percent.has_value()) {
                tip += std::to_wstring(*d.percent) + L"%";
                if (d.charging) tip += L" ⚡";
                if (!d.online) tip += s.tip_offline_paren;
            } else {
                tip += d.online ? s.tip_asleep_short : s.tip_offline;
            }
            ++shown;
        }
        if (visible_devs.empty()) {
            tip = snap.devices.empty() ? s.tip_empty : s.tip_all_hidden;
        }
        di.tip = std::move(tip);
        desired.push_back(std::move(di));
    }

    while (slots_.size() > desired.size()) {
        auto& back = slots_.back();
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = owner_;
        nid.uID = back.uid;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        if (back.hicon) DestroyIcon(back.hicon);
        slots_.pop_back();
    }

    const bool dark_bar = is_taskbar_dark_mode();
    const int icon_px = get_taskbar_icon_px();

    for (size_t i = 0; i < desired.size(); ++i) {
        const auto& d = desired[i];
        const std::wstring eff_tip = suppress_tooltip_ ? std::wstring() : d.tip;

        if (i < slots_.size()) {
            auto& sl = slots_[i];
            const bool icon_changed =
                (sl.kind != d.kind) ||
                (sl.percent != d.percent) ||
                (sl.online != d.online) ||
                (sl.charging != d.charging) ||
                (sl.dark_bar != dark_bar) ||
                (sl.style != icon_style_) ||
                (sl.icon_px != icon_px) ||
                (sl.hicon == nullptr);
            const bool tip_changed = (sl.tip != eff_tip);

            if (!icon_changed && !tip_changed) {
                continue;
            }

            NOTIFYICONDATAW nid{};
            nid.cbSize = sizeof(nid);
            nid.hWnd = owner_;
            nid.uID = sl.uid;
            nid.uFlags = 0;

            HICON new_icon = nullptr;
            if (icon_changed) {
                new_icon = render_device_ring_icon(d.kind, d.percent, d.online, d.charging);
                nid.uFlags |= NIF_ICON;
                nid.hIcon = new_icon;
            }
            if (tip_changed) {
                nid.uFlags |= NIF_TIP;
                if (eff_tip.empty()) {
                    nid.szTip[0] = L'\0';
                } else {
                    wcsncpy_s(nid.szTip, eff_tip.c_str(), _TRUNCATE);
                }
            }

            Shell_NotifyIconW(NIM_MODIFY, &nid);
            if (icon_changed) {
                if (sl.hicon) DestroyIcon(sl.hicon);
                sl.hicon = new_icon;
                sl.kind = d.kind;
                sl.percent = d.percent;
                sl.online = d.online;
                sl.charging = d.charging;
                sl.dark_bar = dark_bar;
                sl.style = icon_style_;
                sl.icon_px = icon_px;
            }
            if (tip_changed) {
                sl.tip = eff_tip;
            }
        } else {
            HICON new_icon = render_device_ring_icon(d.kind, d.percent, d.online, d.charging);

            NOTIFYICONDATAW nid{};
            nid.cbSize = sizeof(nid);
            nid.hWnd = owner_;
            nid.uID = static_cast<UINT>(i + 1);
            nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
            nid.uCallbackMessage = WM_TRAY_CALLBACK;
            nid.hIcon = new_icon;
            if (eff_tip.empty()) {
                nid.szTip[0] = L'\0';
            } else {
                wcsncpy_s(nid.szTip, eff_tip.c_str(), _TRUNCATE);
            }

            Shell_NotifyIconW(NIM_ADD, &nid);
            slots_.push_back(IconSlot{
                nid.uID, new_icon, d.kind, d.percent, d.online, d.charging,
                dark_bar, icon_style_, icon_px, eff_tip});
        }
    }
}

HICON TrayIcon::render_device_ring_icon(DeviceKind kind, int percent, bool online, bool charging) {
    // 按任务栏真实 DPI 获取系统标准小图标尺寸，并以 4x 超采样满幅绘制，确保与网络/音量/蓝牙图标视觉尺寸和谐一致
    const int size = get_taskbar_icon_px();
    const int hi = size * 4;
    const float s = static_cast<float>(hi);
    const bool dark_bar = is_taskbar_dark_mode();

    Gdiplus::Bitmap hi_bmp(hi, hi, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(&hi_bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        Gdiplus::Color track_col = dark_bar
            ? tray_argb(128, 0x808591)
            : tray_argb(132, 0x8D95A3);

        Gdiplus::Color fg_col = dark_bar
            ? tray_argb(255, 0xF5F5F7)
            : tray_argb(255, 0x16181E);

        Gdiplus::Color accent = fg_col;
        if (!online || percent < 0) {
            accent = track_col;
        } else if (charging) {
            accent = dark_bar ? tray_argb(255, 0x22C55E) : tray_argb(255, 0x16A34A);
        } else if (percent >= 100) {
            accent = fg_col; // 100% 随任务栏深浅色显示白/黑
        } else if (percent <= 20) {
            accent = dark_bar ? tray_argb(255, 0xEF4444) : tray_argb(255, 0xDC2626);
        } else if (percent <= 30) {
            accent = dark_bar ? tray_argb(255, 0xF59E0B) : tray_argb(255, 0xD97706);
        } else {
            accent = dark_bar ? tray_argb(255, 0x22C55E) : tray_argb(255, 0x16A34A);
        }

        if (icon_style_ == TrayIconStyle::Number) {
            // 方案 1：满幅高清粗体百分比数字 + 底部状态微条 + 充电绿点闪电（视觉高度对齐任务栏“英/拼”与音量图标）
            std::wstring num = (!online || percent < 0) ? L"--" : std::to_wstring(std::clamp(percent, 0, 100));
            float fsz = (num.size() >= 3) ? (s * 0.56f) : (s * 0.72f);

            Gdiplus::Color txt_col = fg_col;
            if (!online || percent < 0) {
                txt_col = track_col;
            } else if (charging) {
                txt_col = dark_bar ? tray_argb(255, 0x4ADE80) : tray_argb(255, 0x15803D);
            } else if (percent <= 20) {
                txt_col = dark_bar ? tray_argb(255, 0xF87171) : tray_argb(255, 0xDC2626);
            } else if (percent <= 30) {
                txt_col = dark_bar ? tray_argb(255, 0xFBBF24) : tray_argb(255, 0xB45309);
            }

            Gdiplus::FontFamily ff(L"Segoe UI");
            Gdiplus::Font font(&ff, fsz, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::StringFormat sf(Gdiplus::StringFormat::GenericTypographic());
            sf.SetAlignment(Gdiplus::StringAlignmentCenter);
            sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap | Gdiplus::StringFormatFlagsNoClip);
            Gdiplus::SolidBrush tbr(txt_col);
            g.DrawString(num.c_str(), static_cast<INT>(num.size()), &font,
                         Gdiplus::RectF(0.0f, -s * 0.02f, s, s * 0.84f), &sf, &tbr);

            // 底部满幅细进度条
            float bar_h = s * 0.135f;
            float bar_x = s * 0.03f;
            float bar_w = s - bar_x * 2.0f;
            float bar_y = s - bar_h - s * 0.03f;
            fill_rr_tray(g, bar_x, bar_y, bar_w, bar_h, bar_h * 0.5f,
                         dark_bar ? tray_argb(95, 0xFFFFFF) : tray_argb(58, 0x000000));
            if (online && percent > 0) {
                float fill_w = std::max(bar_h, bar_w * static_cast<float>(std::clamp(percent, 1, 100)) / 100.0f);
                fill_rr_tray(g, bar_x, bar_y, fill_w, bar_h, bar_h * 0.5f, accent);
            }
            if (online && charging) {
                float d = s * 0.26f;
                fill_rr_tray(g, s - d - s * 0.01f, s * 0.01f, d, d, d * 0.5f, accent);
                draw_bolt_tray(g, s - d * 0.5f - s * 0.01f, s * 0.01f + d * 0.5f, d * 0.42f, tray_argb(255, 0xFFFFFF));
            }
        } else if (icon_style_ == TrayIconStyle::Battery) {
            // 方案 3：满幅像素对齐横向极简胶囊电池槽（宽高占比对齐任务栏网络/音量图标）
            float bw = s * 0.84f;
            float bh = s * 0.70f;
            float bx = s * 0.02f;
            float by = (s - bh) * 0.5f;
            float stroke = s * 0.095f;
            float rad = s * 0.16f;

            Gdiplus::Color border_col = online ? fg_col : track_col;
            draw_rr_tray(g, bx + stroke * 0.5f, by + stroke * 0.5f,
                         bw - stroke, bh - stroke, rad, border_col, stroke);

            // 右侧正极凸起
            float nub_w = s * 0.095f;
            float nub_h = bh * 0.44f;
            fill_rr_tray(g, bx + bw + s * 0.015f, (s - nub_h) * 0.5f,
                         nub_w, nub_h, nub_w * 0.45f, border_col);

            // 内部比例填充柱
            float inset = stroke * 1.45f;
            float ix = bx + inset;
            float iy = by + inset;
            float iw = bw - inset * 2.0f;
            float ih = bh - inset * 2.0f;
            if (online && percent > 0) {
                float fw = std::max(ih * 0.55f, iw * static_cast<float>(std::clamp(percent, 1, 100)) / 100.0f);
                fill_rr_tray(g, ix, iy, fw, ih, ih * 0.22f, accent);
            }
            if (online && charging) {
                Gdiplus::Color halo = dark_bar ? tray_argb(235, 0x16171B) : tray_argb(235, 0xFFFFFF);
                draw_bolt_tray(g, bx + bw * 0.5f, s * 0.5f, s * 0.32f, halo);
                draw_bolt_tray(g, bx + bw * 0.5f, s * 0.5f, s * 0.25f, tray_argb(255, 0xFFFFFF));
            }
        } else {
            // 默认方案（当前样式满幅升级）：贴边加粗圆环 + 加大清晰中心设备图标（消除偏小感）
            float stroke = s * 0.132f;
            float pad = stroke * 0.52f;
            float diam = s - pad * 2.0f;
            float cx = s * 0.5f;
            float cy = s * 0.5f;

            Gdiplus::Pen track_pen(track_col, stroke);
            g.DrawEllipse(&track_pen, pad, pad, diam, diam);

            if (online && percent >= 0) {
                Gdiplus::Pen arc_pen(accent, stroke);
                arc_pen.SetStartCap(Gdiplus::LineCapRound);
                arc_pen.SetEndCap(Gdiplus::LineCapRound);
                if (charging || percent >= 100) {
                    g.DrawEllipse(&arc_pen, pad, pad, diam, diam);
                } else if (percent > 0) {
                    float sweep = 360.0f * (static_cast<float>(std::clamp(percent, 1, 99)) / 100.0f);
                    g.DrawArc(&arc_pen, pad, pad, diam, diam, -90.0f, sweep);
                }
            }

            draw_mini_glyph(g, kind, online && charging, cx, cy, diam * 0.50f,
                            online ? fg_col : track_col);
        }
    }

    Gdiplus::Bitmap out_bmp(size, size, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(&out_bmp);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.DrawImage(&hi_bmp, 0, 0, size, size);
    }

    HICON hicon = nullptr;
    out_bmp.GetHICON(&hicon);
    return hicon;
}

bool TrayIcon::is_autostart_enabled() {
    wchar_t buf[MAX_PATH]{};
    DWORD size = sizeof(buf);
    LONG st = RegGetValueW(HKEY_CURRENT_USER, kRunRegPath, kRunValueName, RRF_RT_REG_SZ, nullptr, buf, &size);
    return st == ERROR_SUCCESS && buf[0] != L'\0';
}

bool TrayIcon::set_autostart_enabled(bool enable) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    bool ok = false;
    if (enable) {
        std::wstring cmd = L"\"" + get_self_exe_path() + L"\"";
        DWORD bytes = static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t));
        ok = RegSetValueExW(key, kRunValueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()), bytes) == ERROR_SUCCESS;
    } else {
        LONG st = RegDeleteValueW(key, kRunValueName);
        ok = (st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND);
    }
    RegCloseKey(key);
    return ok;
}

bool TrayIcon::read_bool_pref(const wchar_t* name, bool fallback) {
    DWORD val = fallback ? 1 : 0;
    DWORD size = sizeof(val);
    if (RegGetValueW(HKEY_CURRENT_USER, kPrefRegPath, name, RRF_RT_REG_DWORD, nullptr, &val, &size) == ERROR_SUCCESS) {
        return val != 0;
    }
    return fallback;
}

void TrayIcon::write_bool_pref(const wchar_t* name, bool value) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kPrefRegPath, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        DWORD v = value ? 1 : 0;
        RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof(v));
        RegCloseKey(key);
    }
}

int TrayIcon::read_int_pref(const wchar_t* name, int fallback) {
    DWORD val = static_cast<DWORD>(fallback);
    DWORD size = sizeof(val);
    if (RegGetValueW(HKEY_CURRENT_USER, kPrefRegPath, name, RRF_RT_REG_DWORD, nullptr, &val, &size) == ERROR_SUCCESS) {
        return static_cast<int>(val);
    }
    return fallback;
}

void TrayIcon::write_int_pref(const wchar_t* name, int value) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kPrefRegPath, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        DWORD v = static_cast<DWORD>(value);
        RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof(v));
        RegCloseKey(key);
    }
}

std::string TrayIcon::read_str_pref(const wchar_t* name) {
    wchar_t buf[256]{};
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, kPrefRegPath, name, RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS) {
        return wide_to_utf8(buf);
    }
    return {};
}

void TrayIcon::write_str_pref(const wchar_t* name, const std::string& value) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kPrefRegPath, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        std::wstring w = utf8_to_wide(value);
        DWORD bytes = static_cast<DWORD>((w.size() + 1) * sizeof(wchar_t));
        RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(w.c_str()), bytes);
        RegCloseKey(key);
    }
}

} // namespace bl::ui
