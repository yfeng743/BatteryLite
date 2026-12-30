#include "ui/context_menu.hpp"

#include "ui/tray_icon.hpp"

#include <algorithm>
#include <cmath>

namespace bl::ui {

namespace {

constexpr const wchar_t* kCtxMenuClassName = L"BatteryLiteCtxMenuWnd";
constexpr UINT kMsgMenuDeferredHide        = WM_APP + 51;
constexpr UINT_PTR kTimerMenuFocus         = 1;

constexpr float kShadowPad    = 10.0f;
constexpr float kMenuW        = 258.0f;
constexpr float kPadX         = 6.0f;
constexpr float kPadY         = 6.0f;
constexpr float kCornerR      = 14.0f;
constexpr float kItemR        = 8.0f;
constexpr float kRowH         = 32.0f;
constexpr float kLangRowH     = 34.0f;
constexpr float kDivH         = 9.0f;
constexpr float kToggleW      = 32.0f;
constexpr float kToggleH      = 18.0f;
constexpr float kLangCapsW    = 132.0f;
constexpr float kLangCapsH    = 24.0f;

Gdiplus::Color argb(uint8_t a, uint32_t rgb) {
    return Gdiplus::Color(
        a,
        static_cast<BYTE>((rgb >> 16) & 0xFF),
        static_cast<BYTE>((rgb >> 8) & 0xFF),
        static_cast<BYTE>(rgb & 0xFF));
}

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

int lang_to_seg(i18n::LangMode m) {
    if (m == i18n::LangMode::ZhCN) return 1;
    if (m == i18n::LangMode::EnUS) return 2;
    return 0;
}

UINT seg_to_lang_cmd(int seg) {
    if (seg == 1) return IDM_LANG_ZH;
    if (seg == 2) return IDM_LANG_EN;
    return IDM_LANG_AUTO;
}

int icon_style_to_seg(TrayIconStyle st) {
    if (st == TrayIconStyle::Number) return 1;
    if (st == TrayIconStyle::Battery) return 2;
    return 0;
}

UINT seg_to_icon_cmd(int seg) {
    if (seg == 1) return IDM_ICON_NUMBER;
    if (seg == 2) return IDM_ICON_BATTERY;
    return IDM_ICON_RING;
}

} // namespace

ContextMenu::ContextMenu(HINSTANCE hinst,
                         StateProvider get_state,
                         CommandCallback on_command,
                         CloseCallback on_close)
    : hinst_(hinst),
      get_state_(std::move(get_state)),
      on_command_(std::move(on_command)),
      on_close_(std::move(on_close)) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &ContextMenu::wnd_proc;
    wc.hInstance = hinst_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kCtxMenuClassName;
    RegisterClassExW(&wc);
}

ContextMenu::~ContextMenu() {
    if (hwnd_) {
        closing_ = true;
        HWND h = hwnd_;
        hwnd_ = nullptr;
        DestroyWindow(h);
    }
    cached_font_family_.reset();
    cached_font_name_ = nullptr;
}

void ContextMenu::rebuild_rows() {
    rows_.clear();
    const auto& s = i18n::tr();
    float y = kPadY;

    auto push = [&](RowKind kind, IconKind icon, UINT cmd, std::wstring label,
                    bool checked = false, const wchar_t* shortcut = nullptr, bool danger = false) {
        MenuRow r;
        r.kind = kind;
        r.icon = icon;
        r.cmd = cmd;
        r.label = std::move(label);
        r.shortcut = shortcut;
        r.checked = checked;
        r.danger = danger;
        r.y = y;
        r.h = (kind == RowKind::Divider)
                  ? kDivH
                  : ((kind == RowKind::Language || kind == RowKind::IconStyle) ? kLangRowH : kRowH);
        y += r.h;
        rows_.push_back(std::move(r));
    };

    push(RowKind::Action, IconKind::Refresh, IDM_REFRESH_NOW, s.menu_refresh_short, false, L"F5");
    push(RowKind::Action, IconKind::Setup, IDM_RUN_SETUP, s.menu_run_setup_short);

    push(RowKind::Divider, IconKind::None, 0, L"");

    push(RowKind::Toggle, IconKind::Pin, IDM_TOGGLE_DESKTOP_PIN, s.menu_desktop_pin_short, state_.desktop_pinned);
    push(RowKind::Toggle, IconKind::HoverPreview, IDM_TOGGLE_HOVER_PREVIEW, s.menu_hover_preview_short, state_.hover_preview);
    push(RowKind::Toggle, IconKind::MultiIcon, IDM_TOGGLE_MULTI_ICON, s.menu_multi_icon_short, state_.multi_icon);
    push(RowKind::Toggle, IconKind::Offline, IDM_TOGGLE_OFFLINE, s.menu_show_offline_short, state_.show_offline);
    if (state_.hidden_count > 0) {
        std::wstring restore_lbl = std::wstring(s.menu_restore_hidden_prefix) +
                                   L" (" + std::to_wstring(state_.hidden_count) + L")";
        push(RowKind::Action, IconKind::RestoreHidden, IDM_RESTORE_HIDDEN, std::move(restore_lbl));
    }
    push(RowKind::Toggle, IconKind::ChargeAnim, IDM_TOGGLE_CHARGE_ANIM, s.menu_charge_anim_short, state_.charge_anim);
    push(RowKind::Toggle, IconKind::Startup, IDM_TOGGLE_AUTOSTART, s.menu_autostart, state_.autostart);

    push(RowKind::Divider, IconKind::None, 0, L"");

    push(RowKind::Action, IconKind::Reset, IDM_RESET_CARD_LAYOUT, s.menu_reset_layout);
    push(RowKind::IconStyle, IconKind::TrayStyle, 0, s.menu_tray_style);
    push(RowKind::Language, IconKind::Globe, 0, s.menu_language_short);

    push(RowKind::Divider, IconKind::None, 0, L"");

    push(RowKind::Action, IconKind::Exit, IDM_EXIT_APP, s.menu_exit, false, nullptr, true);
}

float ContextMenu::compute_menu_height_dip() const {
    if (rows_.empty()) return 120.0f;
    const auto& last = rows_.back();
    return last.y + last.h + kPadY;
}

Gdiplus::RectF ContextMenu::segment_rect(const MenuRow& row, int seg_idx) const {
    const float caps_x = kMenuW - kPadX - 8.0f - kLangCapsW;
    const float caps_y = row.y + (row.h - kLangCapsH) * 0.5f;
    const float inset = 2.0f;
    const float seg_w = (kLangCapsW - inset * 2.0f) / 3.0f;
    return Gdiplus::RectF(
        caps_x + inset + static_cast<float>(seg_idx) * seg_w,
        caps_y + inset,
        seg_w,
        kLangCapsH - inset * 2.0f);
}

void ContextMenu::show(POINT anchor_screen) {
    if (hwnd_) {
        hide(MenuCloseReason::Programmatic);
    }

    anchor_screen_ = anchor_screen;
    state_ = get_state_ ? get_state_() : ContextMenuState{};
    hovered_row_ = -1;
    hovered_seg_ = -1;
    tracking_mouse_ = false;
    closing_ = false;
    current_cursor_ = LoadCursorW(nullptr, IDC_ARROW);
    rebuild_rows();

    hwnd_ = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        kCtxMenuClassName,
        L"BatteryLiteMenu",
        WS_POPUP,
        anchor_screen_.x, anchor_screen_.y, 10, 10,
        nullptr, nullptr, hinst_, this);
    if (!hwnd_) return;

    dpi_scale_ = get_window_dpi_scale(hwnd_);
    render_layered(true);

    last_show_tick_ = GetTickCount();
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
    SetTimer(hwnd_, kTimerMenuFocus, 60, nullptr);
}

void ContextMenu::hide(MenuCloseReason reason) {
    close_internal(reason, 0);
}

void ContextMenu::refresh_if_visible() {
    if (!hwnd_ || closing_) return;
    state_ = get_state_ ? get_state_() : state_;
    rebuild_rows();
    render_layered(false);
}

void ContextMenu::close_internal(MenuCloseReason reason, UINT executed_cmd) {
    if (!hwnd_ || closing_) return;
    closing_ = true;

    HWND h = hwnd_;
    hwnd_ = nullptr;
    hovered_row_ = -1;
    hovered_seg_ = -1;
    tracking_mouse_ = false;
    current_cursor_ = nullptr;

    KillTimer(h, kTimerMenuFocus);
    DestroyWindow(h);

    cached_font_family_.reset();
    cached_font_name_ = nullptr;
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));

    closing_ = false;

    if (executed_cmd != 0 && on_command_) {
        on_command_(executed_cmd);
    }
    if (on_close_) {
        on_close_(reason, executed_cmd);
    }
}

void ContextMenu::update_cursor(LPCWSTR cursor_id) {
    HCURSOR cur = LoadCursorW(nullptr, cursor_id);
    if (cur && cur != current_cursor_) {
        current_cursor_ = cur;
        SetCursor(cur);
    }
}

void ContextMenu::draw_text(Gdiplus::Graphics& g, const std::wstring& txt, float size_dip, int style,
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

void ContextMenu::draw_icon(Gdiplus::Graphics& g, IconKind kind, float cx, float cy, Gdiplus::Color col) {
    Gdiplus::Pen pen(col, 1.45f);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    Gdiplus::SolidBrush br(col);

    switch (kind) {
        case IconKind::Card: {
            draw_rounded(g, cx - 6.2f, cy - 4.8f, 12.4f, 9.6f, 2.4f, col, 1.4f);
            g.DrawEllipse(&pen, cx - 2.3f, cy - 2.3f, 4.6f, 4.6f);
            break;
        }
        case IconKind::Refresh: {
            g.DrawArc(&pen, cx - 5.2f, cy - 5.2f, 10.4f, 10.4f, -55.0f, 290.0f);
            Gdiplus::PointF arrow[3] = {
                { cx + 1.4f, cy - 5.7f },
                { cx + 4.9f, cy - 4.7f },
                { cx + 3.6f, cy - 1.3f },
            };
            g.DrawLines(&pen, arrow, 3);
            break;
        }
        case IconKind::Setup: {
            g.DrawEllipse(&pen, cx - 5.3f, cy - 5.3f, 8.2f, 8.2f);
            g.DrawLine(&pen, cx + 1.8f, cy + 1.8f, cx + 5.6f, cy + 5.6f);
            break;
        }
        case IconKind::Pin: {
            g.DrawLine(&pen, cx - 3.6f, cy - 4.6f, cx + 3.6f, cy - 4.6f);
            g.DrawLine(&pen, cx - 2.4f, cy - 4.4f, cx - 3.6f, cy + 0.6f);
            g.DrawLine(&pen, cx + 2.4f, cy - 4.4f, cx + 3.6f, cy + 0.6f);
            g.DrawLine(&pen, cx - 4.4f, cy + 0.6f, cx + 4.4f, cy + 0.6f);
            g.DrawLine(&pen, cx, cy + 0.8f, cx, cy + 5.6f);
            break;
        }
        case IconKind::HoverPreview: {
            Gdiplus::PointF cur[5] = {
                { cx - 4.4f, cy - 5.4f },
                { cx - 4.4f, cy + 4.4f },
                { cx - 1.4f, cy + 1.8f },
                { cx + 1.6f, cy + 5.2f },
                { cx + 3.4f, cy + 0.6f },
            };
            g.DrawLine(&pen, cur[0], cur[1]);
            g.DrawLine(&pen, cur[0], cur[4]);
            g.DrawLine(&pen, cur[1], cur[2]);
            g.DrawLine(&pen, cur[2], cur[4]);
            g.DrawArc(&pen, cx - 0.5f, cy - 5.8f, 6.2f, 6.2f, -65.0f, 120.0f);
            break;
        }
        case IconKind::MultiIcon: {
            draw_rounded(g, cx - 5.5f, cy - 5.5f, 4.6f, 4.6f, 1.3f, col, 1.35f);
            draw_rounded(g, cx + 0.9f, cy - 5.5f, 4.6f, 4.6f, 1.3f, col, 1.35f);
            draw_rounded(g, cx - 5.5f, cy + 0.9f, 4.6f, 4.6f, 1.3f, col, 1.35f);
            draw_rounded(g, cx + 0.9f, cy + 0.9f, 4.6f, 4.6f, 1.3f, col, 1.35f);
            break;
        }
        case IconKind::Offline: {
            g.DrawArc(&pen, cx - 5.4f, cy - 5.4f, 10.8f, 10.8f, 125.0f, 230.0f);
            g.DrawLine(&pen, cx - 4.8f, cy - 4.8f, cx + 4.8f, cy + 4.8f);
            break;
        }
        case IconKind::RestoreHidden: {
            g.DrawArc(&pen, cx - 6.0f, cy - 3.6f, 12.0f, 7.2f, 195.0f, 150.0f);
            g.DrawArc(&pen, cx - 6.0f, cy - 3.6f, 12.0f, 7.2f, 15.0f, 150.0f);
            g.FillEllipse(&br, cx - 2.0f, cy - 2.0f, 4.0f, 4.0f);
            break;
        }
        case IconKind::ChargeAnim: {
            Gdiplus::PointF bolt[6] = {
                { cx + 1.1f, cy - 6.0f },
                { cx - 4.0f, cy + 0.7f },
                { cx - 0.3f, cy + 0.7f },
                { cx - 1.2f, cy + 6.0f },
                { cx + 4.0f, cy - 0.7f },
                { cx + 0.3f, cy - 0.7f },
            };
            g.FillPolygon(&br, bolt, 6);
            break;
        }
        case IconKind::Startup: {
            g.DrawLine(&pen, cx, cy + 4.6f, cx, cy - 4.8f);
            g.DrawLine(&pen, cx - 3.6f, cy - 1.4f, cx, cy - 5.0f);
            g.DrawLine(&pen, cx + 3.6f, cy - 1.4f, cx, cy - 5.0f);
            g.DrawLine(&pen, cx - 4.6f, cy + 5.4f, cx + 4.6f, cy + 5.4f);
            break;
        }
        case IconKind::Reset: {
            g.DrawArc(&pen, cx - 5.2f, cy - 5.2f, 10.4f, 10.4f, 230.0f, -280.0f);
            Gdiplus::PointF arrow[3] = {
                { cx - 1.6f, cy - 5.7f },
                { cx - 5.0f, cy - 4.6f },
                { cx - 3.6f, cy - 1.3f },
            };
            g.DrawLines(&pen, arrow, 3);
            break;
        }
        case IconKind::TrayStyle: {
            draw_rounded(g, cx - 6.0f, cy - 3.8f, 10.6f, 7.6f, 1.8f, col, 1.4f);
            g.FillRectangle(&br, cx + 5.2f, cy - 1.7f, 1.5f, 3.4f);
            fill_rounded(g, cx - 3.9f, cy - 1.7f, 5.2f, 3.4f, 0.8f, col);
            break;
        }
        case IconKind::Globe: {
            g.DrawEllipse(&pen, cx - 5.5f, cy - 5.5f, 11.0f, 11.0f);
            g.DrawEllipse(&pen, cx - 2.6f, cy - 5.5f, 5.2f, 11.0f);
            g.DrawLine(&pen, cx - 5.3f, cy, cx + 5.3f, cy);
            break;
        }
        case IconKind::Exit: {
            g.DrawArc(&pen, cx - 5.2f, cy - 5.0f, 10.4f, 10.4f, -55.0f, 290.0f);
            g.DrawLine(&pen, cx, cy - 6.0f, cx, cy - 1.2f);
            break;
        }
        default:
            break;
    }
}

void ContextMenu::draw_toggle_pill(Gdiplus::Graphics& g, float x, float y, bool on, const ThemePalette& p) {
    Gdiplus::Color track = on
        ? p.ring_green
        : (p.dark ? argb(255, 0x45454C) : argb(255, 0xCBD0D9));
    fill_rounded(g, x, y, kToggleW, kToggleH, kToggleH * 0.5f, track);

    const float knob_d = 13.4f;
    const float inset = (kToggleH - knob_d) * 0.5f;
    const float kx = on ? (x + kToggleW - knob_d - inset) : (x + inset);
    const float ky = y + inset;

    if (!p.dark) {
        Gdiplus::SolidBrush sh(Gdiplus::Color(35, 0, 0, 0));
        g.FillEllipse(&sh, kx, ky + 0.8f, knob_d, knob_d);
    }
    Gdiplus::SolidBrush knob(Gdiplus::Color(255, 255, 255, 255));
    g.FillEllipse(&knob, kx, ky, knob_d, knob_d);
}

void ContextMenu::draw_segmented_row(Gdiplus::Graphics& g, const MenuRow& row, int row_idx,
                                     const wchar_t* const labels[3], int active_seg, const ThemePalette& p) {
    if (hovered_row_ == row_idx && hovered_seg_ < 0) {
        fill_rounded(g, kPadX, row.y + 1.0f, kMenuW - kPadX * 2.0f, row.h - 2.0f, kItemR, p.tile_hover);
    }

    const float cy = row.y + row.h * 0.5f;
    draw_icon(g, row.icon, kPadX + 18.0f, cy, p.text_secondary);

    const float caps_x = kMenuW - kPadX - 8.0f - kLangCapsW;
    const float caps_y = row.y + (row.h - kLangCapsH) * 0.5f;
    draw_text(g, row.label, 12.6f, Gdiplus::FontStyleRegular,
              Gdiplus::RectF(kPadX + 34.0f, row.y, caps_x - (kPadX + 38.0f), row.h),
              Gdiplus::StringAlignmentNear, p.text_primary);

    // 3 段式胶囊底槽
    Gdiplus::Color well_bg = p.dark ? argb(255, 0x2A2A2F) : argb(255, 0xE5E8EE);
    fill_rounded(g, caps_x, caps_y, kLangCapsW, kLangCapsH, 7.0f, well_bg);

    for (int i = 0; i < 3; ++i) {
        Gdiplus::RectF sr = segment_rect(row, i);
        const bool is_active = (i == active_seg);
        const bool is_hover  = (hovered_row_ == row_idx && hovered_seg_ == i);

        if (is_active) {
            Gdiplus::Color active_bg = p.dark ? argb(255, 0x46464F) : argb(255, 0xFFFFFF);
            fill_rounded(g, sr.X, sr.Y, sr.Width, sr.Height, 5.2f, active_bg);
            if (!p.dark) {
                draw_rounded(g, sr.X, sr.Y, sr.Width, sr.Height, 5.2f, argb(30, 0x000000), 0.8f);
            }
        } else if (is_hover) {
            fill_rounded(g, sr.X, sr.Y, sr.Width, sr.Height, 5.2f, p.tile_hover);
        }

        draw_text(g, labels[i], 11.2f,
                  is_active ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                  sr, Gdiplus::StringAlignmentCenter,
                  is_active ? p.text_primary : p.text_secondary);
    }
}

void ContextMenu::render_layered(bool reposition) {
    if (!hwnd_) return;

    dpi_scale_ = get_window_dpi_scale(hwnd_);
    const ThemePalette p = current_palette();
    const float mh = compute_menu_height_dip();
    const float sc = dpi_scale_;
    const float total_w_dip = kMenuW + kShadowPad * 2.0f;
    const float total_h_dip = mh + kShadowPad * 2.0f;
    const int bmp_w = std::max(1, static_cast<int>(std::ceil(total_w_dip * sc)));
    const int bmp_h = std::max(1, static_cast<int>(std::ceil(total_h_dip * sc)));

    HDC screen_dc = GetDC(nullptr);
    HDC mem_dc = CreateCompatibleDC(screen_dc);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = bmp_w;
    bmi.bmiHeader.biHeight = -bmp_h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = mem_dc ? CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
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

        // 4 层柔和阴影（与二级卡片一致）
        for (int i = 4; i >= 1; --i) {
            float expand = static_cast<float>(i) * 1.5f;
            BYTE alpha = static_cast<BYTE>((p.dark ? 19 : 11) * (5 - i) / 4);
            fill_rounded(g, -expand, -expand + 2.5f,
                         kMenuW + expand * 2.0f, mh + expand * 2.0f,
                         kCornerR + expand * 0.45f,
                         Gdiplus::Color(alpha, 0, 0, 0));
        }

        // 菜单主体圆角底板 + 细描边
        fill_rounded(g, 0.0f, 0.0f, kMenuW, mh, kCornerR, p.window_bg);
        draw_rounded(g, 0.5f, 0.5f, kMenuW - 1.0f, mh - 1.0f, kCornerR, p.window_border, 1.0f);

        Gdiplus::Color div_col = p.dark ? argb(255, 0x2F2F35) : argb(255, 0xE2E5EC);
        Gdiplus::Color danger_hover_bg = p.dark ? argb(42, 0xEF4444) : argb(28, 0xDC2626);

        for (size_t i = 0; i < rows_.size(); ++i) {
            const auto& row = rows_[i];
            if (row.kind == RowKind::Divider) {
                float dy = row.y + row.h * 0.5f;
                Gdiplus::Pen dp(div_col, 1.0f);
                g.DrawLine(&dp, kPadX + 10.0f, dy, kMenuW - kPadX - 10.0f, dy);
                continue;
            }

            if (row.kind == RowKind::IconStyle) {
                const auto& s = i18n::tr();
                const wchar_t* labels[3] = { s.menu_style_ring, s.menu_style_number, s.menu_style_battery };
                draw_segmented_row(g, row, static_cast<int>(i), labels, icon_style_to_seg(state_.icon_style), p);
                continue;
            }

            if (row.kind == RowKind::Language) {
                const auto& s = i18n::tr();
                const wchar_t* labels[3] = { s.menu_lang_auto_short, s.menu_lang_zh_short, s.menu_lang_en_short };
                draw_segmented_row(g, row, static_cast<int>(i), labels, lang_to_seg(state_.lang), p);
                continue;
            }

            const bool is_hover = (static_cast<int>(i) == hovered_row_);
            if (is_hover) {
                fill_rounded(g, kPadX, row.y + 1.0f, kMenuW - kPadX * 2.0f, row.h - 2.0f,
                             kItemR, row.danger ? danger_hover_bg : p.tile_hover);
            }

            const float cy = row.y + row.h * 0.5f;
            Gdiplus::Color icon_col = (row.danger && is_hover) ? p.ring_red
                                    : (row.danger ? p.text_secondary : p.text_secondary);
            Gdiplus::Color text_col = (row.danger && is_hover) ? p.ring_red : p.text_primary;
            if (row.kind == RowKind::Toggle && row.checked) {
                icon_col = p.ring_green;
            }

            draw_icon(g, row.icon, kPadX + 18.0f, cy, icon_col);

            float right_limit = kMenuW - kPadX - 10.0f;
            if (row.kind == RowKind::Toggle) {
                float tx = right_limit - kToggleW;
                float ty = row.y + (row.h - kToggleH) * 0.5f;
                draw_toggle_pill(g, tx, ty, row.checked, p);
                right_limit = tx - 8.0f;
            } else if (row.shortcut && row.shortcut[0]) {
                float sw = 30.0f;
                draw_text(g, row.shortcut, 11.0f, Gdiplus::FontStyleRegular,
                          Gdiplus::RectF(right_limit - sw, row.y, sw, row.h),
                          Gdiplus::StringAlignmentFar, p.text_secondary);
                right_limit -= (sw + 4.0f);
            }

            draw_text(g, row.label, 12.6f, Gdiplus::FontStyleRegular,
                      Gdiplus::RectF(kPadX + 34.0f, row.y, right_limit - (kPadX + 34.0f), row.h),
                      Gdiplus::StringAlignmentNear, text_col);
        }
    }

    POINT dst_pos{};
    if (!reposition) {
        RECT wr{};
        GetWindowRect(hwnd_, &wr);
        dst_pos.x = wr.left;
        dst_pos.y = wr.top;
    } else {
        HMONITOR mon = MonitorFromPoint(anchor_screen_, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(mon, &mi);
        const RECT& work = mi.rcWork;

        const int pad_px = static_cast<int>(std::lround(kShadowPad * sc));
        const int menu_w_px = bmp_w - pad_px * 2;
        const int menu_h_px = bmp_h - pad_px * 2;
        const int margin = static_cast<int>(std::lround(6.0f * sc));

        // 若光标靠近屏幕底部/右侧（如任务栏托盘区），自动向左上展开；否则向右下展开
        int card_x = anchor_screen_.x;
        if (card_x + menu_w_px > work.right - margin) {
            card_x = anchor_screen_.x - menu_w_px;
        }
        int card_y = anchor_screen_.y;
        if (card_y + menu_h_px > work.bottom - margin) {
            card_y = anchor_screen_.y - menu_h_px;
        }

        card_x = std::clamp(card_x, static_cast<int>(work.left + margin),
                            std::max(static_cast<int>(work.left + margin),
                                     static_cast<int>(work.right - menu_w_px - margin)));
        card_y = std::clamp(card_y, static_cast<int>(work.top + margin),
                            std::max(static_cast<int>(work.top + margin),
                                     static_cast<int>(work.bottom - menu_h_px - margin)));

        dst_pos.x = card_x - pad_px;
        dst_pos.y = card_y - pad_px;
    }

    POINT src_pos{0, 0};
    SIZE win_sz{bmp_w, bmp_h};
    BLENDFUNCTION bf{};
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;

    UpdateLayeredWindow(hwnd_, screen_dc, &dst_pos, &win_sz, mem_dc, &src_pos, 0, &bf, ULW_ALPHA);

    SelectObject(mem_dc, old_bmp);
    DeleteObject(dib);
    DeleteDC(mem_dc);
    ReleaseDC(nullptr, screen_dc);
}

void ContextMenu::hit_test(float x_dip, float y_dip, int& out_row, int& out_seg) const {
    out_row = -1;
    out_seg = -1;
    if (x_dip < kPadX || x_dip > kMenuW - kPadX) return;

    for (size_t i = 0; i < rows_.size(); ++i) {
        const auto& r = rows_[i];
        if (r.kind == RowKind::Divider) continue;
        if (y_dip >= r.y && y_dip <= r.y + r.h) {
            out_row = static_cast<int>(i);
            if (r.kind == RowKind::Language || r.kind == RowKind::IconStyle) {
                for (int s = 0; s < 3; ++s) {
                    if (pt_in(x_dip, y_dip, segment_rect(r, s))) {
                        out_seg = s;
                        break;
                    }
                }
            }
            return;
        }
    }
}

void ContextMenu::activate_row(int row_idx, int seg_idx) {
    if (row_idx < 0 || static_cast<size_t>(row_idx) >= rows_.size()) return;
    const auto row = rows_[static_cast<size_t>(row_idx)];

    if (row.kind == RowKind::IconStyle) {
        int target_seg = (seg_idx >= 0 && seg_idx < 3) ? seg_idx : ((icon_style_to_seg(state_.icon_style) + 1) % 3);
        UINT cmd = seg_to_icon_cmd(target_seg);
        if (on_command_) on_command_(cmd);
        state_ = get_state_ ? get_state_() : state_;
        rebuild_rows();
        render_layered(false);
        return;
    }

    if (row.kind == RowKind::Language) {
        int target_seg = (seg_idx >= 0 && seg_idx < 3) ? seg_idx : ((lang_to_seg(state_.lang) + 1) % 3);
        UINT cmd = seg_to_lang_cmd(target_seg);
        if (on_command_) on_command_(cmd);
        state_ = get_state_ ? get_state_() : state_;
        rebuild_rows();
        render_layered(false);
        return;
    }

    if (row.kind == RowKind::Toggle) {
        if (on_command_) on_command_(row.cmd);
        if (!hwnd_) return;
        state_ = get_state_ ? get_state_() : state_;
        rebuild_rows();
        render_layered(false);
        // 保持菜单置顶在卡片之上（例如开启“固定在桌面”自动显示卡片后）
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        return;
    }

    if (row.kind == RowKind::Action) {
        close_internal(MenuCloseReason::ActionCommand, row.cmd);
    }
}

void ContextMenu::move_keyboard_selection(int delta) {
    if (rows_.empty()) return;
    int n = static_cast<int>(rows_.size());
    int cur = hovered_row_;
    for (int step = 0; step < n; ++step) {
        if (cur < 0) cur = (delta > 0) ? 0 : (n - 1);
        else cur = (cur + delta + n) % n;
        if (rows_[static_cast<size_t>(cur)].kind != RowKind::Divider) {
            hovered_row_ = cur;
            const auto rk = rows_[static_cast<size_t>(cur)].kind;
            if (rk == RowKind::Language) hovered_seg_ = lang_to_seg(state_.lang);
            else if (rk == RowKind::IconStyle) hovered_seg_ = icon_style_to_seg(state_.icon_style);
            else hovered_seg_ = -1;
            render_layered(false);
            return;
        }
    }
}

LRESULT CALLBACK ContextMenu::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    ContextMenu* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<ContextMenu*>(cs->lpCreateParams);
        if (self) {
            self->hwnd_ = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    self = reinterpret_cast<ContextMenu*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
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

LRESULT ContextMenu::handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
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
            KillTimer(hwnd, kTimerMenuFocus);
            return 0;

        case WM_TIMER:
            if (wp == kTimerMenuFocus) {
                KillTimer(hwnd, kTimerMenuFocus);
                if (hwnd_ == hwnd && !closing_ && GetForegroundWindow() != hwnd) {
                    SetForegroundWindow(hwnd);
                }
                return 0;
            }
            break;

        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && !closing_) {
                if (GetTickCount() - last_show_tick_ >= 120) {
                    PostMessageW(hwnd, kMsgMenuDeferredHide, 0, 0);
                }
            }
            return 0;

        case kMsgMenuDeferredHide:
            if (hwnd_ == hwnd && !closing_ && GetForegroundWindow() != hwnd) {
                close_internal(MenuCloseReason::OutsideClick, 0);
            }
            return 0;

        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                close_internal(MenuCloseReason::Escape, 0);
                return 0;
            }
            if (wp == VK_DOWN) {
                move_keyboard_selection(1);
                return 0;
            }
            if (wp == VK_UP) {
                move_keyboard_selection(-1);
                return 0;
            }
            if (wp == VK_LEFT || wp == VK_RIGHT) {
                if (hovered_row_ >= 0 && static_cast<size_t>(hovered_row_) < rows_.size()) {
                    const auto rk = rows_[static_cast<size_t>(hovered_row_)].kind;
                    if (rk == RowKind::Language || rk == RowKind::IconStyle) {
                        int cur_seg = (rk == RowKind::Language)
                                          ? lang_to_seg(state_.lang)
                                          : icon_style_to_seg(state_.icon_style);
                        int next_seg = (cur_seg + (wp == VK_RIGHT ? 1 : 2)) % 3;
                        hovered_seg_ = next_seg;
                        activate_row(hovered_row_, next_seg);
                        return 0;
                    }
                }
            }
            if (wp == VK_RETURN || wp == VK_SPACE) {
                if (hovered_row_ >= 0) {
                    activate_row(hovered_row_, hovered_seg_);
                }
                return 0;
            }
            break;

        case WM_MOUSEMOVE: {
            if (!tracking_mouse_) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                tracking_mouse_ = true;
            }
            float x = static_cast<float>(static_cast<short>(LOWORD(lp))) / dpi_scale_ - kShadowPad;
            float y = static_cast<float>(static_cast<short>(HIWORD(lp))) / dpi_scale_ - kShadowPad;

            int nr = -1, ns = -1;
            hit_test(x, y, nr, ns);
            if (nr != hovered_row_ || ns != hovered_seg_) {
                hovered_row_ = nr;
                hovered_seg_ = ns;
                render_layered(false);
            }
            update_cursor(nr >= 0 ? IDC_HAND : IDC_ARROW);
            return 0;
        }

        case WM_LBUTTONUP: {
            float x = static_cast<float>(static_cast<short>(LOWORD(lp))) / dpi_scale_ - kShadowPad;
            float y = static_cast<float>(static_cast<short>(HIWORD(lp))) / dpi_scale_ - kShadowPad;
            int nr = -1, ns = -1;
            hit_test(x, y, nr, ns);
            if (nr >= 0) {
                activate_row(nr, ns);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            tracking_mouse_ = false;
            if (hovered_row_ != -1 || hovered_seg_ != -1) {
                hovered_row_ = -1;
                hovered_seg_ = -1;
                render_layered(false);
            }
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace bl::ui
