#include "ui/flyout_window.hpp"

#include "core/i18n.hpp"
#include "ui/tray_icon.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <shellapi.h>
#include <string>

namespace bl::ui {

namespace {

constexpr const wchar_t* kFlyoutClassName = L"BatteryLiteRingCardWnd";
constexpr UINT kMsgDeferredHide           = WM_APP + 50;
constexpr UINT_PTR kTimerReassertFocus    = 1;
constexpr UINT_PTR kTimerChargingAnim     = 2;
constexpr UINT_PTR kTimerSaveLayout       = 3;
constexpr UINT_PTR kTimerResizeThrottle   = 4;
constexpr UINT_PTR kTimerCardHoverPeek    = 5;
constexpr UINT_PTR kTimerCardLeaveSink    = 6;
constexpr DWORD kCardHoverPeekDelayMs     = 120;
constexpr DWORD kCardLeaveSinkGraceMs     = 140;

constexpr size_t kMaxCols      = 4;
constexpr float kShadowPad     = 10.0f; // 柔和投影外边距（DIP）
constexpr float kPadX          = 18.0f;
constexpr float kPadTop        = 18.0f;
constexpr float kPadBottom     = 16.0f;
constexpr float kTileW         = 92.0f;
constexpr float kTileH         = 118.0f;
constexpr float kGapX          = 8.0f;
constexpr float kGapY          = 12.0f;
constexpr float kCornerRadius  = 18.0f;
constexpr float kRingRadius    = 28.0f;
constexpr float kRingStroke    = 5.6f;

constexpr float kDetailW       = 332.0f;
constexpr float kDetailH       = 158.0f;

void add_rounded_rect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float d = std::min(r * 2.0f, std::min(w, h));
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void fill_rounded(Gdiplus::Graphics& g, float x, float y, float w, float h, float r, Gdiplus::Color col) {
    Gdiplus::GraphicsPath path;
    add_rounded_rect(path, x, y, w, h, r);
    Gdiplus::SolidBrush br(col);
    g.FillPath(&br, &path);
}

void draw_rounded(Gdiplus::Graphics& g, float x, float y, float w, float h, float r,
                  Gdiplus::Color col, float pen_w) {
    Gdiplus::GraphicsPath path;
    add_rounded_rect(path, x, y, w, h, r);
    Gdiplus::Pen pen(col, pen_w);
    g.DrawPath(&pen, &path);
}

bool pt_in(float x, float y, Gdiplus::RectF r) {
    return x >= r.X && x <= (r.X + r.Width) && y >= r.Y && y <= (r.Y + r.Height);
}

const wchar_t* kind_label(DeviceKind k) {
    const auto& s = i18n::tr();
    switch (k) {
        case DeviceKind::Mouse:    return s.kind_mouse;
        case DeviceKind::Gamepad:  return s.kind_gamepad;
        case DeviceKind::Headset:  return s.kind_headset;
        case DeviceKind::Keyboard: return s.kind_keyboard;
        default:                   return s.kind_generic;
    }
}

const wchar_t* conn_label(ConnectionType c) {
    const auto& s = i18n::tr();
    switch (c) {
        case ConnectionType::Wireless24G: return s.conn_24g;
        case ConnectionType::Bluetooth:   return s.conn_bt;
        case ConnectionType::UsbWired:    return s.conn_wired;
    }
    return s.conn_unknown;
}

std::wstring format_hms(int64_t unix_sec) {
    if (unix_sec <= 0) return L"--:--:--";
    std::time_t t = static_cast<std::time_t>(unix_sec);
    std::tm tm_val{};
    localtime_s(&tm_val, &t);
    wchar_t buf[16]{};
    swprintf_s(buf, L"%02d:%02d:%02d", tm_val.tm_hour, tm_val.tm_min, tm_val.tm_sec);
    return buf;
}

void draw_ring_arc(Gdiplus::Graphics& g, float cx, float cy, float r, float stroke,
                   float percent, Gdiplus::Color col) {
    float clamped = std::clamp(percent, 0.0f, 100.0f);
    Gdiplus::Pen pen(col, stroke);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    if (clamped >= 99.5f) {
        g.DrawEllipse(&pen, cx - r, cy - r, r * 2.0f, r * 2.0f);
    } else if (clamped > 0.0f) {
        g.DrawArc(&pen, cx - r, cy - r, r * 2.0f, r * 2.0f, -90.0f, 360.0f * clamped / 100.0f);
    }
}

} // namespace

void FlyoutWindow::draw_text(Gdiplus::Graphics& g, const std::wstring& txt, float size_dip, int style,
                             Gdiplus::RectF rc, Gdiplus::StringAlignment align, Gdiplus::Color col) {
    const wchar_t* want_name = i18n::tr().font_family;
    if (!cached_font_family_ || cached_font_name_ != want_name) {
        cached_font_family_ = std::make_unique<Gdiplus::FontFamily>(want_name);
        cached_font_name_ = want_name;
    }
    Gdiplus::Font font(cached_font_family_.get(), size_dip, style, Gdiplus::UnitPixel);
    Gdiplus::StringFormat fmt;
    fmt.SetAlignment(align);
    fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    Gdiplus::SolidBrush br(col);
    g.DrawString(txt.c_str(), static_cast<INT>(txt.size()), &font, rc, &fmt, &br);
}

FlyoutWindow::FlyoutWindow(HINSTANCE hinst, ActionCallback on_refresh,
                           MenuCallback on_menu, PinCallback on_pin)
    : hinst_(hinst),
      on_refresh_(std::move(on_refresh)),
      on_menu_(std::move(on_menu)),
      on_pin_(std::move(on_pin)) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &FlyoutWindow::wnd_proc;
    wc.hInstance = hinst_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kFlyoutClassName;
    RegisterClassExW(&wc);
}

FlyoutWindow::~FlyoutWindow() {
    hide();
    cached_font_family_.reset();
    cached_font_name_ = nullptr;
}

void FlyoutWindow::set_show_offline(bool show) {
    show_offline_ = show;
    if (hwnd_) {
        sync_anim_timer();
        render_layered(true);
    }
}

void FlyoutWindow::set_charging_animation(bool enabled) {
    charging_anim_ = enabled;
    if (hwnd_) {
        sync_anim_timer();
        render_layered(true);
    }
}

void FlyoutWindow::set_desktop_pinned(bool pinned) {
    desktop_pinned_ = pinned;
    temp_topmost_ = false;
    card_hover_peek_ = false;
    card_peek_pending_ = false;
    TrayIcon::write_bool_pref(L"DesktopPin", pinned);
    if (hwnd_ && IsWindow(hwnd_)) {
        KillTimer(hwnd_, kTimerCardHoverPeek);
        KillTimer(hwnd_, kTimerCardLeaveSink);
        apply_z_order();
    }
}

void FlyoutWindow::set_temp_topmost(bool on, bool activate) {
    if (!hwnd_ || !IsWindow(hwnd_)) return;
    KillTimer(hwnd_, kTimerCardHoverPeek);
    KillTimer(hwnd_, kTimerCardLeaveSink);
    card_peek_pending_ = false;
    temp_topmost_ = on;
    if (on) {
        hover_preview_ = !activate;
        if (activate) card_hover_peek_ = false;
        last_show_tick_ = GetTickCount();
        if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
        apply_z_order();
        if (activate) {
            ShowWindow(hwnd_, SW_SHOW);
            SetForegroundWindow(hwnd_);
            SetTimer(hwnd_, kTimerReassertFocus, 60, nullptr);
        } else {
            ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        }
    } else {
        hover_preview_ = false;
        card_hover_peek_ = false;
        KillTimer(hwnd_, kTimerReassertFocus);
        apply_z_order();
    }
}

void FlyoutWindow::apply_z_order() {
    if (!hwnd_ || !IsWindow(hwnd_)) return;
    if (wants_bottom_layer()) {
        if (GetWindowLongPtrW(hwnd_, GWL_EXSTYLE) & WS_EX_TOPMOST) {
            SetWindowPos(hwnd_, HWND_NOTOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        SetWindowPos(hwnd_, HWND_BOTTOM, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    } else {
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

void FlyoutWindow::set_hidden_device_ids(const std::vector<std::string>& ids) {
    hidden_device_ids_ = ids;
    if (!selected_device_id_.empty() && is_device_hidden(selected_device_id_)) {
        selected_device_id_.clear();
        hovered_detail_btn_ = 0;
    }
    if (hwnd_) {
        sync_anim_timer();
        render_layered(true);
    }
}

void FlyoutWindow::set_hide_callbacks(PinCallback on_hide, ActionCallback on_restore_hidden) {
    on_hide_ = std::move(on_hide);
    on_restore_hidden_ = std::move(on_restore_hidden);
}

bool FlyoutWindow::is_device_hidden(const std::string& id) const {
    return std::find(hidden_device_ids_.begin(), hidden_device_ids_.end(), id) != hidden_device_ids_.end();
}

void FlyoutWindow::load_saved_layout() {
    desktop_pinned_ = TrayIcon::read_bool_pref(L"DesktopPin", false);
    int pct = TrayIcon::read_int_pref(L"CardScalePct", 100);
    ui_scale_ = std::clamp(static_cast<float>(pct) / 100.0f, 0.75f, 2.00f);
    has_custom_pos_ = TrayIcon::read_bool_pref(L"CardHasCustomPos", false);
    if (has_custom_pos_) {
        custom_card_x_ = TrayIcon::read_int_pref(L"CardX", 0);
        custom_card_y_ = TrayIcon::read_int_pref(L"CardY", 0);
    }
}

void FlyoutWindow::save_layout() const {
    TrayIcon::write_int_pref(L"CardScalePct", static_cast<int>(std::lround(ui_scale_ * 100.0f)));
    TrayIcon::write_bool_pref(L"CardHasCustomPos", has_custom_pos_);
    if (has_custom_pos_) {
        TrayIcon::write_int_pref(L"CardX", custom_card_x_);
        TrayIcon::write_int_pref(L"CardY", custom_card_y_);
    }
}

void FlyoutWindow::flush_layout_if_dirty() {
    if (!layout_dirty_) return;
    layout_dirty_ = false;
    save_layout();
}

void FlyoutWindow::update_cursor(LPCWSTR cursor_id) {
    HCURSOR next = LoadCursorW(nullptr, cursor_id);
    if (next && next != current_cursor_) {
        current_cursor_ = next;
        SetCursor(next);
    }
}

void FlyoutWindow::schedule_throttled_render() {
    if (!hwnd_) return;
    DWORD now = GetTickCount();
    if (now - last_resize_render_tick_ >= 16) {
        resize_pending_ = false;
        last_resize_render_tick_ = now;
        render_layered(true);
    } else if (!resize_pending_) {
        resize_pending_ = true;
        SetTimer(hwnd_, kTimerResizeThrottle, 16, nullptr);
    }
}

void FlyoutWindow::reset_layout() {
    has_custom_pos_ = false;
    ui_scale_ = 1.0f;
    layout_dirty_ = false;
    save_layout();
    if (hwnd_) {
        render_layered(false);
    }
}

Gdiplus::RectF FlyoutWindow::resize_grip_rect(float cw, float ch) const {
    return Gdiplus::RectF(cw - 18.0f, ch - 18.0f, 18.0f, 18.0f);
}

bool FlyoutWindow::has_visible_charging_device() const {
    if (const DeviceBattery* sel = find_selected_device()) {
        return sel->online && sel->charging;
    }
    auto devs = visible_devices();
    for (const auto& d : devs) {
        if (d.online && d.charging) return true;
    }
    return false;
}

void FlyoutWindow::sync_anim_timer() {
    if (!hwnd_) {
        anim_timer_active_ = false;
        return;
    }
    bool need = charging_anim_ && has_visible_charging_device();
    if (need && !anim_timer_active_) {
        anim_start_tick_ = GetTickCount();
        SetTimer(hwnd_, kTimerChargingAnim, 33, nullptr); // ~30 FPS，仅在卡片可见且有设备充电时运行
        anim_timer_active_ = true;
    } else if (!need && anim_timer_active_) {
        KillTimer(hwnd_, kTimerChargingAnim);
        anim_timer_active_ = false;
    }
}

void FlyoutWindow::draw_battery_ring(Gdiplus::Graphics& g, float cx, float cy, float radius,
                                     float stroke, const DeviceBattery& dev, const ThemePalette& p) {
    const int pct = dev.percent.has_value() ? static_cast<int>(*dev.percent) : -1;

    // 1. 环形底轨
    Gdiplus::Pen track_pen(p.ring_track, stroke);
    g.DrawEllipse(&track_pen, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);

    // 2. 充电状态渲染
    if (dev.online && dev.charging) {
        if (charging_anim_) {
            float sec = static_cast<float>(GetTickCount() - anim_start_tick_) / 1000.0f;
            if (pct >= 0) {
                // 有电量百分比：绿色圆环呈平滑呼吸效果（核心亮暗呼吸 + 柔和外光晕呼吸）
                float breath = 0.5f + 0.5f * std::sin(sec * 2.85f); // ~2.2s 周期
                auto lerp_u8 = [&](BYTE a, BYTE b) {
                    return static_cast<BYTE>(a + (b - a) * breath);
                };
                BYTE halo_a = static_cast<BYTE>(20.0f + 62.0f * breath);
                Gdiplus::Color halo_col(halo_a, p.ring_green_hi.GetR(), p.ring_green_hi.GetG(), p.ring_green_hi.GetB());
                draw_ring_arc(g, cx, cy, radius, stroke + 4.2f, static_cast<float>(pct), halo_col);

                BYTE core_a = static_cast<BYTE>(175.0f + 80.0f * breath);
                Gdiplus::Color core_col(
                    core_a,
                    lerp_u8(p.ring_green.GetR(), p.ring_green_hi.GetR()),
                    lerp_u8(p.ring_green.GetG(), p.ring_green_hi.GetG()),
                    lerp_u8(p.ring_green.GetB(), p.ring_green_hi.GetB()));
                draw_ring_arc(g, cx, cy, radius, stroke, static_cast<float>(pct), core_col);
            } else {
                // 仅报告正在充电（无百分比）：显示平滑顺时针旋转的绿色圆弧
                float start_deg = std::fmod(sec * 260.0f, 360.0f) - 90.0f;
                constexpr float sweep_deg = 115.0f;
                Gdiplus::Pen halo_pen(Gdiplus::Color(48, p.ring_green_hi.GetR(), p.ring_green_hi.GetG(), p.ring_green_hi.GetB()), stroke + 3.6f);
                halo_pen.SetStartCap(Gdiplus::LineCapRound);
                halo_pen.SetEndCap(Gdiplus::LineCapRound);
                g.DrawArc(&halo_pen, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f, start_deg, sweep_deg);

                Gdiplus::Pen spin_pen(p.ring_green, stroke);
                spin_pen.SetStartCap(Gdiplus::LineCapRound);
                spin_pen.SetEndCap(Gdiplus::LineCapRound);
                g.DrawArc(&spin_pen, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f, start_deg, sweep_deg);
            }
        } else {
            // 未开启充电动画：静态绿色环
            float draw_pct = (pct >= 0) ? static_cast<float>(pct) : 100.0f;
            draw_ring_arc(g, cx, cy, radius, stroke, draw_pct, p.ring_green);
        }
        return;
    }

    // 3. 非充电状态：按分档颜色绘制（<=20红 / 21-30琥珀 / 31-99绿 / 100随主题白或黑 / 离线灰）
    if (pct > 0) {
        Gdiplus::Color ring_col = ring_accent_color(p, dev.online, false, pct);
        draw_ring_arc(g, cx, cy, radius, stroke, static_cast<float>(pct), ring_col);
    }
}

void FlyoutWindow::set_pinned_device_id(const std::string& id) {
    pinned_device_id_ = id;
    if (hwnd_) render_layered(true);
}

std::vector<DeviceBattery> FlyoutWindow::visible_devices() const {
    std::vector<DeviceBattery> out;
    for (const auto& d : snap_.devices) {
        if (is_device_hidden(d.id)) continue;
        if (!d.online && !show_offline_) continue;
        out.push_back(d);
    }
    return out;
}

const DeviceBattery* FlyoutWindow::find_selected_device() const {
    if (selected_device_id_.empty()) return nullptr;
    if (is_device_hidden(selected_device_id_)) return nullptr;
    for (const auto& d : snap_.devices) {
        if (d.id == selected_device_id_) return &d;
    }
    return nullptr;
}

void FlyoutWindow::compute_card_size_dip(float& out_w, float& out_h, size_t& out_cols) const {
    if (find_selected_device() != nullptr) {
        out_cols = 1;
        out_w = kDetailW;
        out_h = kDetailH;
        return;
    }

    auto devs = visible_devices();
    if (devs.empty()) {
        out_cols = 1;
        out_w = 264.0f;
        out_h = 112.0f;
        return;
    }
    out_cols = std::min<size_t>(devs.size(), kMaxCols);
    size_t rows = (devs.size() + out_cols - 1) / out_cols;
    rows = std::min<size_t>(rows, 3);

    float grid_w = static_cast<float>(out_cols) * kTileW + static_cast<float>(out_cols - 1) * kGapX;
    float grid_h = static_cast<float>(rows) * kTileH + static_cast<float>(rows - 1) * kGapY;

    out_w = std::max(168.0f, grid_w + kPadX * 2.0f);
    out_h = grid_h + kPadTop + kPadBottom;
}

Gdiplus::RectF FlyoutWindow::detail_back_rect() const {
    return Gdiplus::RectF(14.0f, 12.0f, 68.0f, 24.0f);
}

Gdiplus::RectF FlyoutWindow::detail_hide_rect() const {
    return Gdiplus::RectF(kDetailW - 184.0f, 12.0f, 56.0f, 24.0f);
}

Gdiplus::RectF FlyoutWindow::detail_pin_rect() const {
    return Gdiplus::RectF(kDetailW - 122.0f, 12.0f, 80.0f, 24.0f);
}

Gdiplus::RectF FlyoutWindow::detail_refresh_rect() const {
    return Gdiplus::RectF(kDetailW - 38.0f, 12.0f, 24.0f, 24.0f);
}

Gdiplus::RectF FlyoutWindow::empty_restore_rect(float cw) const {
    const float bw = 136.0f;
    return Gdiplus::RectF((cw - bw) * 0.5f, 58.0f, bw, 28.0f);
}

void FlyoutWindow::focus_if_visible() {
    if (hwnd_ && IsWindow(hwnd_)) {
        if (!wants_bottom_layer()) {
            SetForegroundWindow(hwnd_);
        }
    }
}

void FlyoutWindow::promote_from_hover_preview() {
    hover_preview_ = false;
    card_hover_peek_ = false;
    card_peek_pending_ = false;
    if (hwnd_ && IsWindow(hwnd_)) {
        KillTimer(hwnd_, kTimerCardHoverPeek);
        KillTimer(hwnd_, kTimerCardLeaveSink);
        last_show_tick_ = GetTickCount();
        apply_z_order();
        SetForegroundWindow(hwnd_);
    }
}

bool FlyoutWindow::get_screen_rect(RECT& out_rc) const {
    if (!hwnd_ || !IsWindow(hwnd_)) return false;
    return GetWindowRect(hwnd_, &out_rc) != FALSE;
}

void FlyoutWindow::show(const MonitorSnapshot& snap, bool activate) {
    snap_ = snap;
    selected_device_id_.clear();
    hovered_tile_ = -1;
    hovered_detail_btn_ = 0;
    hovered_empty_restore_ = false;
    temp_topmost_ = desktop_pinned_ ? activate : false;
    hover_preview_ = !activate && !desktop_pinned_;
    GetCursorPos(&anchor_cursor_);

    if (!hwnd_) {
        DWORD ex_style = WS_EX_LAYERED | WS_EX_TOOLWINDOW | (wants_bottom_layer() ? 0 : WS_EX_TOPMOST);
        hwnd_ = CreateWindowExW(
            ex_style,
            kFlyoutClassName,
            L"BatteryLite",
            WS_POPUP | WS_CLIPSIBLINGS,
            0, 0, 100, 100,
            nullptr, nullptr, hinst_, this);
        if (!hwnd_) return;
    }

    last_show_tick_ = GetTickCount();
    current_cursor_ = LoadCursorW(nullptr, IDC_ARROW);
    sync_anim_timer();
    render_layered(false);

    // 安全的非阻塞前台激活（严禁使用 AttachThreadInput 绑定其他进程输入队列，避免跨线程死锁）
    if (wants_bottom_layer()) {
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        apply_z_order();
    } else if (activate) {
        ShowWindow(hwnd_, SW_SHOW);
        apply_z_order();
        SetForegroundWindow(hwnd_);
        SetTimer(hwnd_, kTimerReassertFocus, 60, nullptr);
    } else {
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        apply_z_order();
    }
}

void FlyoutWindow::hide() {
    if (!hwnd_) return;
    flush_layout_if_dirty();
    if (GetCapture() == hwnd_) ReleaseCapture();
    HWND target = hwnd_;
    hwnd_ = nullptr;
    KillTimer(target, kTimerReassertFocus);
    KillTimer(target, kTimerChargingAnim);
    KillTimer(target, kTimerSaveLayout);
    KillTimer(target, kTimerResizeThrottle);
    KillTimer(target, kTimerCardHoverPeek);
    KillTimer(target, kTimerCardLeaveSink);
    hovered_tile_ = -1;
    hovered_detail_btn_ = 0;
    hovered_empty_restore_ = false;
    hovered_grip_ = false;
    lbtn_down_ = false;
    dragging_ = false;
    resizing_ = false;
    resize_pending_ = false;
    selected_device_id_.clear();
    tracking_mouse_ = false;
    hover_preview_ = false;
    temp_topmost_ = false;
    card_hover_peek_ = false;
    card_peek_pending_ = false;
    anim_timer_active_ = false;
    current_cursor_ = nullptr;
    last_hide_tick_ = GetTickCount();

    DestroyWindow(target);
    snap_.devices.clear();
    snap_.devices.shrink_to_fit();
    snap_.updated_unix = 0;
    cached_font_family_.reset();
    cached_font_name_ = nullptr;
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
}

void FlyoutWindow::update(const MonitorSnapshot& snap) {
    if (!hwnd_) return;
    snap_ = snap;
    if (!selected_device_id_.empty() && find_selected_device() == nullptr) {
        selected_device_id_.clear();
    }
    sync_anim_timer();
    render_layered(true);
}

void FlyoutWindow::render_layered(bool keep_anchor) {
    if (!hwnd_) return;
    dpi_scale_ = get_window_dpi_scale(hwnd_);
    const float sc = effective_scale();

    float cw = 0.0f, ch = 0.0f;
    size_t cols = 1;
    compute_card_size_dip(cw, ch, cols);

    const float total_w_dip = cw + kShadowPad * 2.0f;
    const float total_h_dip = ch + kShadowPad * 2.0f;
    const int px_w      = std::max(1, static_cast<int>(std::lround(total_w_dip * sc)));
    const int px_h      = std::max(1, static_cast<int>(std::lround(total_h_dip * sc)));
    const int card_px_w = static_cast<int>(std::lround(cw * sc));
    const int card_px_h = static_cast<int>(std::lround(ch * sc));
    const int pad_px    = static_cast<int>(std::lround(kShadowPad * sc));
    const int margin    = static_cast<int>(std::lround(10.0f * dpi_scale_));

    int card_x = 0;
    int card_y = 0;

    if (has_custom_pos_) {
        POINT ref_pt{custom_card_x_ + card_px_w / 2, custom_card_y_ + card_px_h / 2};
        HMONITOR mon = MonitorFromPoint(ref_pt, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(mon, &mi);
        RECT wa = mi.rcWork;

        int min_x = static_cast<int>(wa.left);
        int max_x = std::max(min_x, static_cast<int>(wa.right - card_px_w));
        int min_y = static_cast<int>(wa.top);
        int max_y = std::max(min_y, static_cast<int>(wa.bottom - card_px_h));
        card_x = std::clamp(custom_card_x_, min_x, max_x);
        card_y = std::clamp(custom_card_y_, min_y, max_y);
        custom_card_x_ = card_x;
        custom_card_y_ = card_y;
    } else {
        POINT ref_pt = anchor_cursor_;
        if (!keep_anchor) {
            GetCursorPos(&ref_pt);
            anchor_cursor_ = ref_pt;
            // 仅在卡片弹出/重置时向 explorer.exe 查询一次任务栏方向并缓存，避免悬停/动画期间反复跨进程同步 IPC
            APPBARDATA abd{};
            abd.cbSize = sizeof(abd);
            taskbar_edge_ = SHAppBarMessage(ABM_GETTASKBARPOS, &abd) ? abd.uEdge : ABE_BOTTOM;
        }

        HMONITOR mon = MonitorFromPoint(ref_pt, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(mon, &mi);

        RECT wa = mi.rcWork;
        UINT edge = taskbar_edge_;

        card_x = ref_pt.x - card_px_w / 2;
        card_y = wa.bottom - card_px_h - margin;
        if (edge == ABE_TOP) card_y = wa.top + margin;
        else if (edge == ABE_LEFT) card_x = wa.left + margin;
        else if (edge == ABE_RIGHT) card_x = wa.right - card_px_w - margin;

        int min_x = static_cast<int>(wa.left + margin);
        int max_x = std::max(min_x, static_cast<int>(wa.right - card_px_w - margin));
        int min_y = static_cast<int>(wa.top + margin);
        int max_y = std::max(min_y, static_cast<int>(wa.bottom - card_px_h - margin));

        card_x = std::clamp(card_x, min_x, max_x);
        card_y = std::clamp(card_y, min_y, max_y);
    }

    int win_x = card_x - pad_px;
    int win_y = card_y - pad_px;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = px_w;
    bmi.bmiHeader.biHeight = -px_h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC screen_dc = GetDC(nullptr);
    HDC mem_dc = CreateCompatibleDC(screen_dc);
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(screen_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !mem_dc) {
        if (dib) DeleteObject(dib);
        if (mem_dc) DeleteDC(mem_dc);
        if (screen_dc) ReleaseDC(nullptr, screen_dc);
        return;
    }

    HGDIOBJ old_bmp = SelectObject(mem_dc, dib);
    {
        Gdiplus::Graphics g(mem_dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        g.ScaleTransform(sc, sc);
        g.TranslateTransform(kShadowPad, kShadowPad);

        const ThemePalette p = current_palette();

        for (int s = 4; s >= 1; --s) {
            float spread = static_cast<float>(s) * 1.8f;
            float dy = static_cast<float>(s) * 0.9f;
            BYTE alpha = static_cast<BYTE>(p.dark ? (18 - s * 3) : (14 - s * 2));
            fill_rounded(g, -spread, -spread + dy, cw + spread * 2.0f, ch + spread * 2.0f,
                         kCornerRadius + spread * 0.6f, Gdiplus::Color(alpha, 0, 0, 0));
        }

        fill_rounded(g, 0.0f, 0.0f, cw, ch, kCornerRadius, p.window_bg);
        draw_rounded(g, 0.5f, 0.5f, cw - 1.0f, ch - 1.0f, kCornerRadius, p.window_border, 1.0f);

        if (const DeviceBattery* sel = find_selected_device()) {
            paint_detail(g, p, *sel, cw, ch);
        } else {
            auto devs = visible_devices();
            paint_overview(g, p, devs, cw, ch, cols);
        }

        // 右下角极简缩放指示微弧（平时淡隐，悬停/缩放时亮起）
        BYTE ga = (hovered_grip_ || resizing_) ? 160 : 48;
        Gdiplus::Pen grip_pen(Gdiplus::Color(ga, p.text_secondary.GetR(),
                                             p.text_secondary.GetG(), p.text_secondary.GetB()), 1.4f);
        grip_pen.SetStartCap(Gdiplus::LineCapRound);
        grip_pen.SetEndCap(Gdiplus::LineCapRound);
        g.DrawLine(&grip_pen, cw - 11.5f, ch - 5.5f, cw - 5.5f, ch - 11.5f);
        g.DrawLine(&grip_pen, cw - 7.5f,  ch - 5.5f, cw - 5.5f, ch - 7.5f);
    }

    POINT pt_dst{win_x, win_y};
    SIZE sz_wnd{px_w, px_h};
    POINT pt_src{0, 0};
    BLENDFUNCTION bf{};
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;

    UpdateLayeredWindow(hwnd_, screen_dc, &pt_dst, &sz_wnd, mem_dc, &pt_src, 0, &bf, ULW_ALPHA);

    SelectObject(mem_dc, old_bmp);
    DeleteObject(dib);
    DeleteDC(mem_dc);
    ReleaseDC(nullptr, screen_dc);
}

void FlyoutWindow::paint_overview(Gdiplus::Graphics& g, const ThemePalette& p,
                                  const std::vector<DeviceBattery>& devs,
                                  float cw, float ch, size_t cols) {
    (void)ch;
    const auto& s = i18n::tr();
    if (devs.empty()) {
        if (!hidden_device_ids_.empty()) {
            std::wstring title = std::wstring(s.card_hidden_only_title) +
                                 L" (" + std::to_wstring(hidden_device_ids_.size()) + L")";
            draw_text(g, title, 13.0f, Gdiplus::FontStyleRegular,
                      Gdiplus::RectF(16.0f, 22.0f, cw - 32.0f, 26.0f),
                      Gdiplus::StringAlignmentCenter, p.text_primary);

            Gdiplus::RectF r = empty_restore_rect(cw);
            fill_rounded(g, r.X, r.Y, r.Width, r.Height, 9.0f,
                         hovered_empty_restore_ ? p.pin_active_bg : p.tile_hover);
            draw_text(g, s.card_hidden_only_btn, 11.5f, Gdiplus::FontStyleBold,
                      r, Gdiplus::StringAlignmentCenter,
                      hovered_empty_restore_ ? p.pin_active_fg : p.text_primary);
        } else {
            draw_text(g, s.card_empty_title, 13.0f, Gdiplus::FontStyleRegular,
                      Gdiplus::RectF(16.0f, 26.0f, cw - 32.0f, 28.0f), Gdiplus::StringAlignmentCenter, p.text_primary);
            draw_text(g, s.card_empty_hint, 11.0f, Gdiplus::FontStyleRegular,
                      Gdiplus::RectF(16.0f, 56.0f, cw - 32.0f, 24.0f), Gdiplus::StringAlignmentCenter, p.text_secondary);
        }
        return;
    }

    float grid_w = static_cast<float>(cols) * kTileW + static_cast<float>(cols - 1) * kGapX;
    float start_x = (cw - grid_w) * 0.5f;

    for (size_t i = 0; i < devs.size() && i < 12; ++i) {
        size_t col = i % cols;
        size_t row = i / cols;
        float tx = start_x + static_cast<float>(col) * (kTileW + kGapX);
        float ty = kPadTop + static_cast<float>(row) * (kTileH + kGapY);
        draw_ring_tile(g, devs[i], Gdiplus::RectF(tx, ty, kTileW, kTileH),
                       static_cast<int>(i) == hovered_tile_, p);
    }
}

void FlyoutWindow::paint_detail(Gdiplus::Graphics& g, const ThemePalette& p,
                                const DeviceBattery& dev, float cw, float ch) {
    (void)ch;

    auto draw_pill_btn = [&](Gdiplus::RectF r, const wchar_t* label, bool hovered, bool active) {
        if (hovered || active) {
            fill_rounded(g, r.X, r.Y, r.Width, r.Height, 8.0f,
                         active ? p.pin_active_bg : p.tile_hover);
        }
        Gdiplus::Color col = active ? p.pin_active_fg : (hovered ? p.text_primary : p.text_secondary);
        draw_text(g, label, 11.0f, Gdiplus::FontStyleBold, r, Gdiplus::StringAlignmentCenter, col);
    };

    const auto& s = i18n::tr();
    bool is_pinned = (!pinned_device_id_.empty() && pinned_device_id_ == dev.id);
    draw_pill_btn(detail_back_rect(),    s.btn_back_all, hovered_detail_btn_ == 1, false);
    draw_pill_btn(detail_hide_rect(),    s.btn_hide_device, hovered_detail_btn_ == 4, false);
    draw_pill_btn(detail_pin_rect(),     is_pinned ? s.btn_pinned_tray : s.btn_pin_tray, hovered_detail_btn_ == 2, is_pinned);
    draw_pill_btn(detail_refresh_rect(), L"↻", hovered_detail_btn_ == 3, false);

    // 左侧大号圆环（使用统一分档配色 + 充电呼吸/旋转动效）
    const int pct = dev.percent.has_value() ? static_cast<int>(*dev.percent) : -1;
    const float cx = 56.0f;
    const float cy = 96.0f;
    const float rr = 34.0f;
    const float sw = 6.4f;

    draw_battery_ring(g, cx, cy, rr, sw, dev, p);
    draw_center_icon(g, dev.kind, dev.online && dev.charging, cx, cy, 1.22f,
                     dev.online ? p.icon_online : p.icon_offline);

    // 右侧单设备专属详情信息
    const float rx = 108.0f;
    const float rw = cw - rx - 16.0f;

    draw_text(g, dev.name, 14.5f, Gdiplus::FontStyleBold,
              Gdiplus::RectF(rx, 50.0f, rw, 22.0f), Gdiplus::StringAlignmentNear, p.text_primary);

    std::wstring big_line;
    Gdiplus::Color big_col = p.text_primary;
    if (dev.online && dev.charging) {
        big_line = (pct >= 0) ? (std::wstring(s.status_charging) + std::to_wstring(pct) + L"% ⚡")
                              : s.status_charging_bolt;
        big_col = p.ring_green;
    } else if (pct >= 0) {
        big_line = std::to_wstring(pct) + L"%  " + (dev.online ? s.status_online : s.status_offline);
        if (!dev.online) big_col = p.text_offline;
        else if (pct <= 20) big_col = p.ring_red;
        else if (pct <= 30) big_col = p.ring_amber;
        else big_col = p.text_primary;
    } else {
        big_line = dev.online ? s.status_connected_asleep : s.status_offline;
        big_col = p.text_offline;
    }
    draw_text(g, big_line, 18.0f, Gdiplus::FontStyleBold,
              Gdiplus::RectF(rx, 74.0f, rw, 26.0f), Gdiplus::StringAlignmentNear, big_col);

    std::wstring meta1 = std::wstring(kind_label(dev.kind)) + L" · " + conn_label(dev.connection) +
                         L" · " + s.label_protocol + utf8_to_wide(dev.provider_name.empty() ? "Auto" : dev.provider_name);
    draw_text(g, meta1, 11.2f, Gdiplus::FontStyleRegular,
              Gdiplus::RectF(rx, 105.0f, rw, 19.0f), Gdiplus::StringAlignmentNear, p.text_secondary);

    std::wstring meta2 = std::wstring(s.label_updated) + format_hms(dev.last_seen_unix > 0 ? dev.last_seen_unix : snap_.updated_unix) +
                         L" · " + utf8_to_wide(dev.id);
    draw_text(g, meta2, 10.8f, Gdiplus::FontStyleRegular,
              Gdiplus::RectF(rx, 125.0f, rw, 18.0f), Gdiplus::StringAlignmentNear, p.text_offline);
}

void FlyoutWindow::draw_ring_tile(Gdiplus::Graphics& g, const DeviceBattery& dev,
                                  Gdiplus::RectF rc, bool hovered, const ThemePalette& p) {
    if (hovered) {
        fill_rounded(g, rc.X, rc.Y, rc.Width, rc.Height, 12.0f, p.tile_hover);
    }

    const int pct = dev.percent.has_value() ? static_cast<int>(*dev.percent) : -1;
    const float cx = rc.X + rc.Width * 0.5f;
    const float cy = rc.Y + kRingRadius + 6.0f;

    draw_battery_ring(g, cx, cy, kRingRadius, kRingStroke, dev, p);
    draw_center_icon(g, dev.kind, dev.online && dev.charging, cx, cy, 1.0f,
                     dev.online ? p.icon_online : p.icon_offline);

    const auto& s = i18n::tr();
    std::wstring status_txt;
    Gdiplus::Color pct_col = p.text_primary;
    if (dev.online && dev.charging) {
        status_txt = (pct >= 0) ? (std::to_wstring(pct) + L"% ⚡") : s.status_charging_bolt;
        pct_col = p.ring_green;
    } else if (pct >= 0) {
        status_txt = std::to_wstring(pct) + L"%";
        if (!dev.online) pct_col = p.text_offline;
        else if (pct <= 20) pct_col = p.ring_red;
        else if (pct <= 30) pct_col = p.ring_amber;
        else pct_col = p.text_primary;
    } else {
        status_txt = dev.online ? L"--" : s.tip_offline;
        pct_col = p.text_offline;
    }

    float status_sz = (status_txt.size() >= 8) ? 13.0f : 15.5f;
    draw_text(g, status_txt, status_sz, Gdiplus::FontStyleBold,
              Gdiplus::RectF(rc.X + 2.0f, cy + kRingRadius + 10.0f, rc.Width - 4.0f, 22.0f),
              Gdiplus::StringAlignmentCenter, pct_col);

    draw_text(g, dev.name, 11.5f, Gdiplus::FontStyleRegular,
              Gdiplus::RectF(rc.X + 2.0f, cy + kRingRadius + 33.0f, rc.Width - 4.0f, 19.0f),
              Gdiplus::StringAlignmentCenter, p.text_secondary);
}

void FlyoutWindow::draw_center_icon(Gdiplus::Graphics& g, DeviceKind kind, bool charging,
                                    float cx, float cy, float sc, Gdiplus::Color col) {
    Gdiplus::SolidBrush br(col);
    Gdiplus::Pen pen(col, 1.9f * sc);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);

    if (charging) {
        Gdiplus::PointF pts[6] = {
            { cx + 2.0f * sc,  cy - 12.0f * sc },
            { cx - 7.5f * sc,  cy + 1.2f * sc  },
            { cx - 0.5f * sc,  cy + 1.2f * sc  },
            { cx - 2.2f * sc,  cy + 12.0f * sc },
            { cx + 7.5f * sc,  cy - 1.2f * sc  },
            { cx + 0.5f * sc,  cy - 1.2f * sc  },
        };
        g.FillPolygon(&br, pts, 6);
        return;
    }

    switch (kind) {
        case DeviceKind::Headset: {
            g.DrawArc(&pen, cx - 8.5f * sc, cy - 7.8f * sc, 17.0f * sc, 18.2f * sc, 180.0f, 180.0f);
            fill_rounded(g, cx - 10.2f * sc, cy - 0.5f * sc, 4.6f * sc, 8.7f * sc, 2.2f * sc, col);
            fill_rounded(g, cx + 5.6f * sc,  cy - 0.5f * sc, 4.6f * sc, 8.7f * sc, 2.2f * sc, col);
            break;
        }
        case DeviceKind::Gamepad: {
            draw_rounded(g, cx - 10.5f * sc, cy - 6.2f * sc, 21.0f * sc, 12.4f * sc, 5.5f * sc, col, 1.8f * sc);
            g.DrawLine(&pen, cx - 7.0f * sc, cy, cx - 2.4f * sc, cy);
            g.DrawLine(&pen, cx - 4.7f * sc, cy - 2.3f * sc, cx - 4.7f * sc, cy + 2.3f * sc);
            g.FillEllipse(&br, cx + 2.1f * sc, cy + 0.3f * sc, 2.7f * sc, 2.7f * sc);
            g.FillEllipse(&br, cx + 5.1f * sc, cy - 2.8f * sc, 2.7f * sc, 2.7f * sc);
            break;
        }
        case DeviceKind::Mouse: {
            draw_rounded(g, cx - 6.6f * sc, cy - 10.0f * sc, 13.2f * sc, 20.0f * sc, 6.4f * sc, col, 1.9f * sc);
            g.DrawLine(&pen, cx, cy - 6.2f * sc, cx, cy - 1.8f * sc);
            break;
        }
        case DeviceKind::Keyboard: {
            draw_rounded(g, cx - 11.0f * sc, cy - 6.8f * sc, 22.0f * sc, 13.6f * sc, 2.8f * sc, col, 1.8f * sc);
            for (int r = 0; r < 2; ++r) {
                float ky = cy + (-3.3f + static_cast<float>(r) * 3.0f) * sc;
                for (int c = -3; c <= 3; ++c) {
                    float kx = cx + static_cast<float>(c) * 2.6f * sc;
                    g.FillRectangle(&br, kx - 0.8f * sc, ky - 0.8f * sc, 1.6f * sc, 1.6f * sc);
                }
            }
            g.DrawLine(&pen, cx - 5.2f * sc, cy + 3.4f * sc, cx + 5.2f * sc, cy + 3.4f * sc);
            break;
        }
        default: {
            draw_rounded(g, cx - 9.0f * sc, cy - 5.2f * sc, 16.0f * sc, 10.4f * sc, 2.2f * sc, col, 1.8f * sc);
            g.FillRectangle(&br, cx + 7.8f * sc, cy - 2.3f * sc, 2.0f * sc, 4.6f * sc);
            break;
        }
    }
}

LRESULT CALLBACK FlyoutWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    FlyoutWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<FlyoutWindow*>(cs->lpCreateParams);
        if (self) {
            self->hwnd_ = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    self = reinterpret_cast<FlyoutWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCDESTROY) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        if (self && self->hwnd_ == hwnd) {
            self->hwnd_ = nullptr;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (self) return self->handle_message(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT FlyoutWindow::handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
            ValidateRect(hwnd, nullptr);
            return 0;

        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                SetCursor(current_cursor_ ? current_cursor_ : LoadCursorW(nullptr, IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_DESTROY:
            KillTimer(hwnd, kTimerReassertFocus);
            KillTimer(hwnd, kTimerChargingAnim);
            KillTimer(hwnd, kTimerSaveLayout);
            KillTimer(hwnd, kTimerResizeThrottle);
            KillTimer(hwnd, kTimerCardHoverPeek);
            KillTimer(hwnd, kTimerCardLeaveSink);
            lbtn_down_ = false;
            dragging_ = false;
            resizing_ = false;
            resize_pending_ = false;
            card_hover_peek_ = false;
            card_peek_pending_ = false;
            anim_timer_active_ = false;
            return 0;

        case WM_TIMER:
            if (wp == kTimerReassertFocus) {
                KillTimer(hwnd, kTimerReassertFocus);
                if (hwnd_ == hwnd && !menu_open_ && GetForegroundWindow() != hwnd) {
                    SetForegroundWindow(hwnd);
                }
                return 0;
            }
            if (wp == kTimerCardHoverPeek) {
                KillTimer(hwnd, kTimerCardHoverPeek);
                card_peek_pending_ = false;
                if (hwnd_ == hwnd && desktop_pinned_ && !temp_topmost_ && !menu_open_ &&
                    GetTickCount() >= suppress_card_peek_until_) {
                    RECT wr{};
                    POINT cur{};
                    if (GetWindowRect(hwnd, &wr) && GetCursorPos(&cur)) {
                        int pad_px = static_cast<int>(std::lround(kShadowPad * effective_scale()));
                        RECT vis{wr.left + pad_px, wr.top + pad_px, wr.right - pad_px, wr.bottom - pad_px};
                        if (PtInRect(&vis, cur)) {
                            set_temp_topmost(true, /*activate=*/false);
                            card_hover_peek_ = true;
                        }
                    }
                }
                return 0;
            }
            if (wp == kTimerCardLeaveSink) {
                KillTimer(hwnd, kTimerCardLeaveSink);
                if (hwnd_ == hwnd && desktop_pinned_ && temp_topmost_ && card_hover_peek_ &&
                    !menu_open_ && !lbtn_down_ && !dragging_ && !resizing_) {
                    RECT wr{};
                    POINT cur{};
                    if (GetWindowRect(hwnd, &wr) && GetCursorPos(&cur)) {
                        int pad_px = static_cast<int>(std::lround(kShadowPad * effective_scale()));
                        RECT vis{wr.left + pad_px, wr.top + pad_px, wr.right - pad_px, wr.bottom - pad_px};
                        if (!PtInRect(&vis, cur)) {
                            set_temp_topmost(false, false);
                        }
                    } else {
                        set_temp_topmost(false, false);
                    }
                }
                return 0;
            }
            if (wp == kTimerChargingAnim) {
                if (hwnd_ == hwnd && charging_anim_ && has_visible_charging_device()) {
                    render_layered(true);
                } else {
                    sync_anim_timer();
                }
                return 0;
            }
            if (wp == kTimerSaveLayout) {
                KillTimer(hwnd, kTimerSaveLayout);
                flush_layout_if_dirty();
                return 0;
            }
            if (wp == kTimerResizeThrottle) {
                KillTimer(hwnd, kTimerResizeThrottle);
                if (resize_pending_ && hwnd_ == hwnd) {
                    resize_pending_ = false;
                    last_resize_render_tick_ = GetTickCount();
                    render_layered(true);
                }
                return 0;
            }
            break;

        case WM_WINDOWPOSCHANGING: {
            // 固定桌面底层模式：通过正统 Win32 HWND_BOTTOM 压底，不碰 WorkerW 黑魔法，永不遮挡正常窗口
            // 放行 HWND_NOTOPMOST，确保从临时置顶预览切回底层时能正确清除 WS_EX_TOPMOST
            if (wants_bottom_layer() && !menu_open_) {
                auto* wp_pos = reinterpret_cast<WINDOWPOS*>(lp);
                if (wp_pos && !(wp_pos->flags & SWP_NOZORDER) &&
                    wp_pos->hwndInsertAfter != HWND_NOTOPMOST) {
                    wp_pos->hwndInsertAfter = HWND_BOTTOM;
                }
            }
            return 0;
        }

        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && !menu_open_) {
                if (GetTickCount() - last_show_tick_ >= 250) {
                    if (!desktop_pinned_ || temp_topmost_) {
                        // 异步投递关闭或压回底层，严禁在 WM_ACTIVATE 回调栈内同步 DestroyWindow
                        PostMessageW(hwnd, kMsgDeferredHide, 0, 0);
                    }
                }
            }
            return 0;

        case kMsgDeferredHide:
            if (hwnd_ == hwnd && !menu_open_ && GetForegroundWindow() != hwnd) {
                if (!desktop_pinned_) {
                    hide();
                } else if (temp_topmost_) {
                    set_temp_topmost(false, false);
                }
            }
            return 0;

        case WM_MOUSEWHEEL: {
            short delta = GET_WHEEL_DELTA_WPARAM(wp);
            float step = (delta > 0) ? 0.05f : -0.05f;
            float next = std::clamp(ui_scale_ + step, 0.75f, 2.00f);
            if (std::fabs(next - ui_scale_) > 0.001f) {
                ui_scale_ = next;
                layout_dirty_ = true;
                SetTimer(hwnd, kTimerSaveLayout, 350, nullptr);
                schedule_throttled_render();
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            if (desktop_pinned_ && !temp_topmost_) {
                set_temp_topmost(true, /*activate=*/true);
            } else if (hover_preview_) {
                promote_from_hover_preview();
            }
            const float sc = effective_scale();
            float x = static_cast<float>(static_cast<short>(LOWORD(lp))) / sc - kShadowPad;
            float y = static_cast<float>(static_cast<short>(HIWORD(lp))) / sc - kShadowPad;

            float cw = 0.0f, ch = 0.0f;
            size_t cols = 1;
            compute_card_size_dip(cw, ch, cols);

            RECT wr{};
            GetWindowRect(hwnd, &wr);
            int pad_px = static_cast<int>(std::lround(kShadowPad * sc));
            drag_start_card_.x = wr.left + pad_px;
            drag_start_card_.y = wr.top + pad_px;
            GetCursorPos(&drag_down_screen_);

            lbtn_down_ = true;
            dragging_ = false;
            resizing_ = pt_in(x, y, resize_grip_rect(cw, ch));
            if (resizing_) {
                resize_start_scale_ = ui_scale_;
                resize_base_cw_ = cw;
                has_custom_pos_ = true;
                custom_card_x_ = drag_start_card_.x;
                custom_card_y_ = drag_start_card_.y;
            }
            SetCapture(hwnd);
            return 0;
        }

        case WM_CAPTURECHANGED:
            lbtn_down_ = false;
            dragging_ = false;
            resizing_ = false;
            return 0;

        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                if (!selected_device_id_.empty()) {
                    selected_device_id_.clear();
                    hovered_detail_btn_ = 0;
                    render_layered(true);
                } else if (desktop_pinned_ && temp_topmost_) {
                    suppress_card_peek_until_ = GetTickCount() + 800;
                    set_temp_topmost(false, false);
                } else if (!desktop_pinned_) {
                    hide();
                }
                return 0;
            }
            if (wp == VK_BACK && !selected_device_id_.empty()) {
                selected_device_id_.clear();
                hovered_detail_btn_ = 0;
                render_layered(true);
                return 0;
            }
            if (wp == VK_F5 || wp == 'R') {
                if (on_refresh_) on_refresh_();
                return 0;
            }
            break;

        case WM_RBUTTONUP: {
            if (menu_open_) return 0;
            hover_preview_ = false;
            if (lbtn_down_) {
                lbtn_down_ = false;
                dragging_ = false;
                resizing_ = false;
                if (GetCapture() == hwnd) ReleaseCapture();
            }
            if (on_menu_) {
                POINT pt{};
                GetCursorPos(&pt);
                menu_open_ = true;
                on_menu_(pt);
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!tracking_mouse_) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                tracking_mouse_ = true;
            }

            if (lbtn_down_) {
                POINT cur{};
                GetCursorPos(&cur);
                int dx = cur.x - drag_down_screen_.x;
                int dy = cur.y - drag_down_screen_.y;

                if (resizing_) {
                    float base_px = std::max(120.0f, resize_base_cw_ * dpi_scale_);
                    float delta_scale = static_cast<float>(dx + dy) / (base_px * 1.35f);
                    float next = std::clamp(resize_start_scale_ + delta_scale, 0.75f, 2.00f);
                    if (std::fabs(next - ui_scale_) >= 0.01f) {
                        ui_scale_ = next;
                        layout_dirty_ = true;
                        schedule_throttled_render();
                    }
                    update_cursor(IDC_SIZENWSE);
                    return 0;
                }

                if (!dragging_ && (std::abs(dx) >= 5 || std::abs(dy) >= 5)) {
                    dragging_ = true;
                }
                if (dragging_) {
                    int nx = drag_start_card_.x + dx;
                    int ny = drag_start_card_.y + dy;
                    if (!has_custom_pos_ || nx != custom_card_x_ || ny != custom_card_y_) {
                        has_custom_pos_ = true;
                        custom_card_x_ = nx;
                        custom_card_y_ = ny;
                        layout_dirty_ = true;
                        int pad_px = static_cast<int>(std::lround(kShadowPad * effective_scale()));
                        SetWindowPos(hwnd, nullptr,
                                     custom_card_x_ - pad_px, custom_card_y_ - pad_px,
                                     0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                    }
                    update_cursor(IDC_SIZEALL);
                    return 0;
                }
                return 0;
            }

            const float sc = effective_scale();
            float x = static_cast<float>(static_cast<short>(LOWORD(lp))) / sc - kShadowPad;
            float y = static_cast<float>(static_cast<short>(HIWORD(lp))) / sc - kShadowPad;

            float cw = 0.0f, ch = 0.0f;
            size_t cols = 1;
            compute_card_size_dip(cw, ch, cols);

            // 固定桌面底层模式：鼠标直接移入二级卡片可见区域时，延迟 120ms 临时浮到顶层预览（不抢焦点）
            const bool in_card_body = (x >= 0.0f && x <= cw && y >= 0.0f && y <= ch);
            if (desktop_pinned_ && !menu_open_) {
                if (card_hover_peek_) {
                    if (in_card_body) {
                        KillTimer(hwnd, kTimerCardLeaveSink);
                    } else {
                        SetTimer(hwnd, kTimerCardLeaveSink, kCardLeaveSinkGraceMs, nullptr);
                    }
                } else if (!temp_topmost_) {
                    if (in_card_body) {
                        if (!card_peek_pending_ && GetTickCount() >= suppress_card_peek_until_) {
                            card_peek_pending_ = true;
                            SetTimer(hwnd, kTimerCardHoverPeek, kCardHoverPeekDelayMs, nullptr);
                        }
                    } else if (card_peek_pending_) {
                        KillTimer(hwnd, kTimerCardHoverPeek);
                        card_peek_pending_ = false;
                    }
                }
            }

            bool ng = pt_in(x, y, resize_grip_rect(cw, ch));
            if (ng != hovered_grip_) {
                hovered_grip_ = ng;
                render_layered(true);
            }
            if (ng) {
                update_cursor(IDC_SIZENWSE);
                return 0;
            }

            if (find_selected_device() != nullptr) {
                int nb = 0;
                if (pt_in(x, y, detail_back_rect())) nb = 1;
                else if (pt_in(x, y, detail_pin_rect())) nb = 2;
                else if (pt_in(x, y, detail_refresh_rect())) nb = 3;
                else if (pt_in(x, y, detail_hide_rect())) nb = 4;
                if (nb != hovered_detail_btn_) {
                    hovered_detail_btn_ = nb;
                    render_layered(true);
                }
                update_cursor(nb != 0 ? IDC_HAND : IDC_ARROW);
                return 0;
            }

            auto devs = visible_devices();
            if (devs.empty()) {
                bool hr = !hidden_device_ids_.empty() && pt_in(x, y, empty_restore_rect(cw));
                if (hr != hovered_empty_restore_) {
                    hovered_empty_restore_ = hr;
                    render_layered(true);
                }
                update_cursor(hr ? IDC_HAND : IDC_ARROW);
                return 0;
            }
            if (hovered_empty_restore_) {
                hovered_empty_restore_ = false;
                render_layered(true);
            }
            float grid_w = static_cast<float>(cols) * kTileW + static_cast<float>(cols - 1) * kGapX;
            float start_x = (cw - grid_w) * 0.5f;

            int new_hover = -1;
            for (size_t i = 0; i < devs.size() && i < 12; ++i) {
                size_t col = i % cols;
                size_t row = i / cols;
                float tx = start_x + static_cast<float>(col) * (kTileW + kGapX);
                float ty = kPadTop + static_cast<float>(row) * (kTileH + kGapY);
                if (x >= tx && x <= tx + kTileW && y >= ty && y <= ty + kTileH) {
                    new_hover = static_cast<int>(i);
                    break;
                }
            }
            if (new_hover != hovered_tile_) {
                hovered_tile_ = new_hover;
                render_layered(true);
            }
            update_cursor(new_hover >= 0 ? IDC_HAND : IDC_ARROW);
            return 0;
        }

        case WM_LBUTTONUP: {
            bool was_drag = dragging_;
            bool was_resize = resizing_;
            lbtn_down_ = false;
            dragging_ = false;
            resizing_ = false;
            if (GetCapture() == hwnd) ReleaseCapture();

            if (was_drag || was_resize) {
                KillTimer(hwnd, kTimerResizeThrottle);
                resize_pending_ = false;
                layout_dirty_ = true;
                flush_layout_if_dirty();
                render_layered(true);
                return 0;
            }

            const float sc = effective_scale();
            float x = static_cast<float>(static_cast<short>(LOWORD(lp))) / sc - kShadowPad;
            float y = static_cast<float>(static_cast<short>(HIWORD(lp))) / sc - kShadowPad;

            if (const DeviceBattery* sel = find_selected_device()) {
                if (pt_in(x, y, detail_back_rect())) {
                    selected_device_id_.clear();
                    hovered_detail_btn_ = 0;
                    hovered_tile_ = -1;
                    sync_anim_timer();
                    render_layered(true);
                } else if (pt_in(x, y, detail_hide_rect())) {
                    std::string hide_id = sel->id;
                    selected_device_id_.clear();
                    hovered_detail_btn_ = 0;
                    hovered_tile_ = -1;
                    if (on_hide_) on_hide_(hide_id);
                    sync_anim_timer();
                    render_layered(true);
                } else if (pt_in(x, y, detail_pin_rect())) {
                    std::string next_pin = (pinned_device_id_ == sel->id) ? std::string{} : sel->id;
                    pinned_device_id_ = next_pin;
                    if (on_pin_) on_pin_(next_pin);
                    render_layered(true);
                } else if (pt_in(x, y, detail_refresh_rect())) {
                    if (on_refresh_) on_refresh_();
                }
                return 0;
            }

            auto devs = visible_devices();
            float cw = 0.0f, ch = 0.0f;
            size_t cols = 1;
            compute_card_size_dip(cw, ch, cols);

            if (devs.empty()) {
                if (!hidden_device_ids_.empty() && pt_in(x, y, empty_restore_rect(cw))) {
                    hovered_empty_restore_ = false;
                    if (on_restore_hidden_) on_restore_hidden_();
                }
                return 0;
            }

            float grid_w = static_cast<float>(cols) * kTileW + static_cast<float>(cols - 1) * kGapX;
            float start_x = (cw - grid_w) * 0.5f;

            for (size_t i = 0; i < devs.size() && i < 12; ++i) {
                size_t col = i % cols;
                size_t row = i / cols;
                float tx = start_x + static_cast<float>(col) * (kTileW + kGapX);
                float ty = kPadTop + static_cast<float>(row) * (kTileH + kGapY);
                if (x >= tx && x <= tx + kTileW && y >= ty && y <= ty + kTileH) {
                    selected_device_id_ = devs[i].id;
                    hovered_tile_ = -1;
                    hovered_detail_btn_ = 0;
                    sync_anim_timer();
                    render_layered(true);
                    break;
                }
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            tracking_mouse_ = false;
            if (card_peek_pending_) {
                KillTimer(hwnd, kTimerCardHoverPeek);
                card_peek_pending_ = false;
            }
            if (desktop_pinned_ && temp_topmost_ && card_hover_peek_ &&
                !menu_open_ && !lbtn_down_ && !dragging_ && !resizing_) {
                SetTimer(hwnd, kTimerCardLeaveSink, kCardLeaveSinkGraceMs, nullptr);
            }
            if (hovered_tile_ != -1 || hovered_detail_btn_ != 0 || hovered_grip_ || hovered_empty_restore_) {
                hovered_tile_ = -1;
                hovered_detail_btn_ = 0;
                hovered_grip_ = false;
                hovered_empty_restore_ = false;
                render_layered(true);
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace bl::ui
