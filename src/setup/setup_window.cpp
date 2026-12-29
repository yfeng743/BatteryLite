#include "setup/setup_window.hpp"

#include "core/i18n.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace bl::setup {

namespace {

constexpr const wchar_t* kSetupWndClass = L"BatteryLiteSetupGuiWnd";
constexpr UINT kMsgScanDone             = WM_APP + 60;
constexpr UINT kMsgUpdateDone           = WM_APP + 61;
constexpr UINT_PTR kTimerSpinner        = 1;
constexpr UINT_PTR kTimerCopyFlash      = 2;
constexpr UINT_PTR kTimerUpdateNotice   = 3;

constexpr float kShadowPad = 12.0f;
constexpr float kHeaderH   = 68.0f;
constexpr float kFooterH   = 58.0f;
constexpr float kPadX      = 22.0f;
constexpr float kCornerR   = 16.0f;

Gdiplus::Color argb(BYTE a, uint32_t rgb) {
    return Gdiplus::Color(
        a,
        static_cast<BYTE>((rgb >> 16) & 0xFF),
        static_cast<BYTE>((rgb >> 8) & 0xFF),
        static_cast<BYTE>(rgb & 0xFF));
}

void add_rr(Gdiplus::GraphicsPath& p, float x, float y, float w, float h, float r) {
    float d = std::min(r * 2.0f, std::min(w, h));
    p.AddArc(x, y, d, d, 180.0f, 90.0f);
    p.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    p.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    p.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    p.CloseFigure();
}

void fill_rr(Gdiplus::Graphics& g, float x, float y, float w, float h, float r, Gdiplus::Color col) {
    Gdiplus::GraphicsPath p;
    add_rr(p, x, y, w, h, r);
    Gdiplus::SolidBrush br(col);
    g.FillPath(&br, &p);
}

void draw_rr(Gdiplus::Graphics& g, float x, float y, float w, float h, float r,
             Gdiplus::Color col, float pw) {
    Gdiplus::GraphicsPath p;
    add_rr(p, x, y, w, h, r);
    Gdiplus::Pen pen(col, pw);
    g.DrawPath(&pen, &p);
}

bool pt_in(float x, float y, Gdiplus::RectF r) {
    return x >= r.X && x <= (r.X + r.Width) && y >= r.Y && y <= (r.Y + r.Height);
}

std::vector<std::wstring> extract_display_feedback_lines(const std::string& report) {
    std::vector<std::wstring> lines;
    size_t pos = 0;
    while (pos < report.size()) {
        size_t nl = report.find('\n', pos);
        std::string ln = (nl == std::string::npos) ? report.substr(pos) : report.substr(pos, nl - pos);
        if (!ln.empty() && ln.back() == '\r') ln.pop_back();
        // 省略 BEGIN/END 围栏与隐私/底部注释模板行，让预览盒聚焦版本+硬件关键行（复制按钮仍复制完整报告）
        if (!ln.empty() &&
            ln.find("----- ") != 0 &&
            ln.find("ProbeMode:") != 0 &&
            ln.find("Privacy:") != 0 &&
            ln.find("OS:") != 0) {
            if (ln.find("# Ready-to-edit") == 0) break;
            lines.push_back(utf8_to_wide(ln));
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    if (lines.size() > 14) {
        lines.resize(14);
        lines.push_back(L"...");
    }
    return lines;
}

} // namespace

SetupWindow::SetupWindow(HINSTANCE hinst, bool initial_deep_probe, bool dump_feedback)
    : hinst_(hinst),
      zh_(i18n::is_chinese()),
      deep_probe_(initial_deep_probe),
      dump_feedback_(dump_feedback) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &SetupWindow::wnd_proc;
    wc.hInstance = hinst_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kSetupWndClass;
    RegisterClassExW(&wc);
}

SetupWindow::~SetupWindow() {
    closing_.store(true);
    stop_scan_thread();
    stop_update_thread();
    ui_font_.reset();
    mono_font_.reset();
}

void SetupWindow::stop_scan_thread() {
    if (scan_thread_) {
        WaitForSingleObject(scan_thread_, INFINITE);
        CloseHandle(scan_thread_);
        scan_thread_ = nullptr;
    }
}

void SetupWindow::stop_update_thread() {
    if (update_thread_) {
        WaitForSingleObject(update_thread_, INFINITE);
        CloseHandle(update_thread_);
        update_thread_ = nullptr;
    }
}

namespace {
struct ScanThreadArgs {
    SetupWindow* self = nullptr;
    bool deep = false;
    bool dump = false;
    bool zh = true;
    HWND target_hwnd = nullptr;
};
struct UpdateThreadArgs {
    SetupWindow* self = nullptr;
    bool zh = true;
    HWND target_hwnd = nullptr;
};
} // namespace

DWORD WINAPI SetupWindow::update_thread_entry(LPVOID param) {
    std::unique_ptr<UpdateThreadArgs> args(static_cast<UpdateThreadArgs*>(param));
    SetupWindow* self = args->self;
    auto result = std::make_unique<CatalogUpdateResult>(download_and_validate_catalog(args->zh));
    {
        WinLockGuard lk(self->scan_mtx_);
        self->completed_update_ = std::move(result);
    }
    self->updating_catalog_.store(false);
    if (!self->closing_.load() && args->target_hwnd && IsWindow(args->target_hwnd)) {
        PostMessageW(args->target_hwnd, kMsgUpdateDone, 0, 0);
    }
    return 0;
}

void SetupWindow::start_async_catalog_update() {
    if (scanning_.load() || updating_catalog_.load()) return;
    stop_update_thread();

    updating_catalog_.store(true);
    update_notice_until_ = 0;
    update_notice_text_.clear();
    spin_start_tick_ = GetTickCount();
    if (hwnd_) {
        SetTimer(hwnd_, kTimerSpinner, 33, nullptr);
        render_layered(false);
    }

    auto* args = new UpdateThreadArgs{this, zh_, hwnd_};
    update_thread_ = CreateThread(nullptr, 0, &SetupWindow::update_thread_entry, args, 0, nullptr);
    if (!update_thread_) {
        delete args;
        updating_catalog_.store(false);
    }
}

DWORD WINAPI SetupWindow::scan_thread_entry(LPVOID param) {
    std::unique_ptr<ScanThreadArgs> args(static_cast<ScanThreadArgs*>(param));
    SetupWindow* self = args->self;
    auto result = std::make_unique<SetupScanResult>(
        run_setup_scan(args->deep, args->dump, /*auto_accept_probed=*/false, args->zh));
    {
        WinLockGuard lk(self->scan_mtx_);
        self->completed_result_ = std::move(result);
    }
    self->scanning_.store(false);
    if (!self->closing_.load() && args->target_hwnd && IsWindow(args->target_hwnd)) {
        PostMessageW(args->target_hwnd, kMsgScanDone, 0, 0);
    }
    return 0;
}

void SetupWindow::start_async_scan() {
    if (scanning_.load()) return;
    stop_scan_thread();

    scanning_.store(true);
    spin_start_tick_ = GetTickCount();
    if (hwnd_) {
        SetTimer(hwnd_, kTimerSpinner, 33, nullptr);
        render_layered(false);
    }

    auto* args = new ScanThreadArgs{this, deep_probe_, dump_feedback_, zh_, hwnd_};
    scan_thread_ = CreateThread(nullptr, 0, &SetupWindow::scan_thread_entry, args, 0, nullptr);
    if (!scan_thread_) {
        delete args;
        scanning_.store(false);
    }
}

void SetupWindow::compute_window_metrics() {
    if (!hwnd_) return;
    dpi_scale_ = ui::get_window_dpi_scale(hwnd_);

    POINT cur{};
    GetCursorPos(&cur);
    HMONITOR mon = MonitorFromPoint(cur, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    float work_h_dip = static_cast<float>(mi.rcWork.bottom - mi.rcWork.top) / dpi_scale_;

    win_w_dip_ = 648.0f;
    float desired_h = kHeaderH + measure_content_height_dip() + kFooterH + 14.0f;
    float max_h = std::min(680.0f, std::max(380.0f, work_h_dip - 48.0f));
    win_h_dip_ = std::clamp(desired_h, 390.0f, max_h);
    clamp_scroll();
}

float SetupWindow::measure_content_height_dip() const {
    if (scanning_.load() && res_.catalog_rule_count == 0) {
        return 220.0f;
    }

    float h = 10.0f;
    // 1. 已支持设备区
    h += 24.0f;
    if (res_.supported_items.empty()) {
        h += 76.0f;
    } else {
        h += static_cast<float>(res_.supported_items.size()) * 60.0f;
    }

    // 2. 待用户确认的自动探测命中区
    if (!res_.pending_items.empty()) {
        h += 8.0f + 24.0f + static_cast<float>(res_.pending_items.size()) * 72.0f;
    }

    // 3. 未收录 / 纯 XInput 开发者反馈区
    if (!res_.feedback_report.empty()) {
        float box_h = std::max(72.0f, static_cast<float>(feedback_lines_.size()) * 17.5f + 38.0f);
        h += 10.0f + 28.0f + box_h + 6.0f;
    }

    return h + 8.0f;
}

void SetupWindow::clamp_scroll() {
    float view_h = std::max(100.0f, win_h_dip_ - kHeaderH - kFooterH);
    float content_h = measure_content_height_dip();
    max_scroll_ = std::max(0.0f, content_h - view_h);
    scroll_y_ = std::clamp(scroll_y_, 0.0f, max_scroll_);
}

void SetupWindow::update_cursor(LPCWSTR cursor_id) {
    HCURSOR c = LoadCursorW(nullptr, cursor_id);
    if (c && c != current_cursor_) {
        current_cursor_ = c;
        SetCursor(c);
    }
}

void SetupWindow::draw_text(Gdiplus::Graphics& g, const std::wstring& txt, bool mono,
                            float size_dip, int style, Gdiplus::RectF rc,
                            Gdiplus::StringAlignment align, Gdiplus::Color col) {
    if (!ui_font_) ui_font_ = std::make_unique<Gdiplus::FontFamily>(i18n::tr().font_family);
    if (!mono_font_) mono_font_ = std::make_unique<Gdiplus::FontFamily>(L"Consolas");
    Gdiplus::Font font(mono ? mono_font_.get() : ui_font_.get(), size_dip, style, Gdiplus::UnitPixel);
    Gdiplus::StringFormat sf;
    sf.SetAlignment(align);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    Gdiplus::SolidBrush br(col);
    g.DrawString(txt.c_str(), static_cast<INT>(txt.size()), &font, rc, &sf, &br);
}

void SetupWindow::draw_device_card(Gdiplus::Graphics& g, const SetupDeviceItem& item,
                                   float x, float y, float w, bool dark, const ui::ThemePalette& p) {
    Gdiplus::Color card_bg  = dark ? argb(255, 0x22242B) : argb(255, 0xFFFFFF);
    Gdiplus::Color card_bd  = dark ? argb(255, 0x323540) : argb(255, 0xE2E6EE);
    Gdiplus::Color green    = p.ring_green;
    Gdiplus::Color green_bg = dark ? argb(42, 0x22C55E) : argb(28, 0x16A34A);
    Gdiplus::Color cyan     = dark ? argb(255, 0x38BDF8) : argb(255, 0x0284C7);
    Gdiplus::Color cyan_bg  = dark ? argb(42, 0x38BDF8) : argb(26, 0x0284C7);

    fill_rr(g, x, y, w, 52.0f, 11.0f, card_bg);
    draw_rr(g, x + 0.5f, y + 0.5f, w - 1.0f, 51.0f, 11.0f, card_bd, 1.0f);

    // 左侧迷你进度环
    const float rx = x + 14.0f, ry = y + 12.0f, rd = 28.0f;
    Gdiplus::Pen tp(p.ring_track, 3.4f);
    g.DrawEllipse(&tp, rx, ry, rd, rd);

    const int pct = item.percent.has_value() ? static_cast<int>(*item.percent) : -1;
    if (pct > 0) {
        Gdiplus::Color rc = ui::ring_accent_color(p, item.online, item.charging, pct);
        Gdiplus::Pen ap(rc, 3.4f);
        ap.SetStartCap(Gdiplus::LineCapRound);
        ap.SetEndCap(Gdiplus::LineCapRound);
        if (item.charging || pct >= 100) g.DrawEllipse(&ap, rx, ry, rd, rd);
        else g.DrawArc(&ap, rx, ry, rd, rd, -90.0f, 360.0f * static_cast<float>(pct) / 100.0f);
    }

    // 设备名 + 协议/连接副标题
    draw_text(g, item.name, false, 13.0f, Gdiplus::FontStyleBold,
              Gdiplus::RectF(x + 54.0f, y + 8.0f, w - 208.0f, 19.0f),
              Gdiplus::StringAlignmentNear, p.text_primary);
    draw_text(g, item.subtitle, false, 11.0f, Gdiplus::FontStyleRegular,
              Gdiplus::RectF(x + 54.0f, y + 28.0f, w - 208.0f, 16.0f),
              Gdiplus::StringAlignmentNear, p.text_secondary);

    // 状态徽章
    const wchar_t* tag = zh_ ? L"已内置" : L"Built-in";
    Gdiplus::Color tag_bg = green_bg;
    Gdiplus::Color tag_fg = green;
    if (item.state == SetupItemState::ActiveRule) {
        tag = zh_ ? L"已启用" : L"Active";
    } else if (item.state == SetupItemState::CatalogAdded || item.state == SetupItemState::ConfirmedAdded) {
        tag = zh_ ? L"已新增" : L"Added";
        tag_bg = cyan_bg;
        tag_fg = cyan;
    }

    float badge_w = zh_ ? 54.0f : 62.0f;
    float badge_x = x + w - 76.0f - badge_w;
    fill_rr(g, badge_x, y + 15.0f, badge_w, 22.0f, 11.0f, tag_bg);
    draw_text(g, tag, false, 11.0f, Gdiplus::FontStyleBold,
              Gdiplus::RectF(badge_x, y + 15.0f, badge_w, 22.0f),
              Gdiplus::StringAlignmentCenter, tag_fg);

    // 右侧电量数字或状态
    std::wstring pct_txt;
    Gdiplus::Color pct_col = item.online ? p.text_primary : p.text_offline;
    if (pct >= 0) {
        pct_txt = std::to_wstring(pct) + L"%";
        if (item.online && item.charging) pct_col = green;
        else if (item.online && pct <= 20) pct_col = p.ring_red;
        else if (item.online && pct <= 30) pct_col = p.ring_amber;
    } else {
        pct_txt = item.online ? L"--" : (zh_ ? L"离线" : L"Off");
    }
    draw_text(g, pct_txt, false, 14.5f, Gdiplus::FontStyleBold,
              Gdiplus::RectF(x + w - 70.0f, y + 12.0f, 56.0f, 28.0f),
              Gdiplus::StringAlignmentFar, pct_col);
}

void SetupWindow::draw_pending_card(Gdiplus::Graphics& g, const SetupDeviceItem& item, size_t idx,
                                    float x, float y, float w, bool dark, const ui::ThemePalette& p) {
    Gdiplus::Color card_bg = dark ? argb(255, 0x22242B) : argb(255, 0xFFFFFF);
    Gdiplus::Color blue_fg = dark ? argb(255, 0x38BDF8) : argb(255, 0x0284C7);
    Gdiplus::Color border  = item.strong_verified ? blue_fg : p.ring_amber;

    fill_rr(g, x, y, w, 64.0f, 11.0f, card_bg);
    draw_rr(g, x + 0.5f, y + 0.5f, w - 1.0f, 63.0f, 11.0f, border, 1.25f);

    draw_text(g, item.name, false, 13.2f, Gdiplus::FontStyleBold,
              Gdiplus::RectF(x + 14.0f, y + 10.0f, w - 188.0f, 20.0f),
              Gdiplus::StringAlignmentNear, p.text_primary);
    draw_text(g, item.subtitle, false, 11.0f, Gdiplus::FontStyleRegular,
              Gdiplus::RectF(x + 14.0f, y + 34.0f, w - 188.0f, 18.0f),
              Gdiplus::StringAlignmentNear, item.strong_verified ? p.text_secondary : p.ring_amber);

    // 确认写入按钮
    Gdiplus::RectF rc_ok(x + w - 160.0f, y + 18.0f, 82.0f, 28.0f);
    bool hov_ok = (hovered_kind_ == TargetKind::ConfirmPending && hovered_idx_ == idx);
    fill_rr(g, rc_ok.X, rc_ok.Y, rc_ok.Width, rc_ok.Height, 8.0f,
            hov_ok ? p.ring_green_hi : p.ring_green);
    draw_text(g, zh_ ? L"确认写入" : L"Confirm", false, 11.5f, Gdiplus::FontStyleBold,
              rc_ok, Gdiplus::StringAlignmentCenter, argb(255, 0xFFFFFF));

    // 跳过按钮
    Gdiplus::RectF rc_sk(x + w - 70.0f, y + 18.0f, 56.0f, 28.0f);
    bool hov_sk = (hovered_kind_ == TargetKind::SkipPending && hovered_idx_ == idx);
    Gdiplus::Color sk_bg = dark
        ? (hov_sk ? argb(255, 0x3B3F4B) : argb(255, 0x2D303A))
        : (hov_sk ? argb(255, 0xDCE1EB) : argb(255, 0xE8ECF3));
    fill_rr(g, rc_sk.X, rc_sk.Y, rc_sk.Width, rc_sk.Height, 8.0f, sk_bg);
    draw_text(g, zh_ ? L"跳过" : L"Skip", false, 11.5f, Gdiplus::FontStyleRegular,
              rc_sk, Gdiplus::StringAlignmentCenter, p.text_secondary);

    if (rc_ok.Y + rc_ok.Height > kHeaderH && rc_ok.Y < win_h_dip_ - kFooterH) {
        targets_.push_back(HitTarget{TargetKind::ConfirmPending, idx, rc_ok});
        targets_.push_back(HitTarget{TargetKind::SkipPending, idx, rc_sk});
    }
}

void SetupWindow::draw_feedback_section(Gdiplus::Graphics& g, float x, float& y, float w,
                                        bool dark, const ui::ThemePalette& p) {
    Gdiplus::Color amber    = p.ring_amber;
    Gdiplus::Color amber_bg = dark ? argb(38, 0xF59E0B) : argb(28, 0xD97706);
    Gdiplus::Color card_bd  = dark ? argb(255, 0x323540) : argb(255, 0xDCE1EB);
    Gdiplus::Color blue_fg  = dark ? argb(255, 0x38BDF8) : argb(255, 0x0284C7);

    size_t fb_cnt = res_.unknown_hid.size() + res_.unresolved_xinput.size();
    std::wstring title = zh_
        ? (fb_cnt > 0 ? (L"暂未收录 / 未识别设备反馈区 (" + std::to_wstring(fb_cnt) + L")")
                      : L"厂商 HID 通道反馈数据 (--dump-feedback)")
        : (fb_cnt > 0 ? (L"Unrecognized Device Feedback (" + std::to_wstring(fb_cnt) + L")")
                      : L"Vendor HID Diagnostic Report (--dump-feedback)");
    draw_text(g, title, false, 12.0f, Gdiplus::FontStyleBold,
              Gdiplus::RectF(x, y, w - 164.0f, 20.0f), Gdiplus::StringAlignmentNear, amber);

    // 一键复制反馈报告按钮
    bool copied = (copied_flash_until_ != 0 && GetTickCount() < copied_flash_until_);
    bool hov_cp = (hovered_kind_ == TargetKind::CopyFeedback);
    float btn_w = zh_ ? 148.0f : 144.0f;
    Gdiplus::RectF rc_cp(x + w - btn_w, y - 3.0f, btn_w, 24.0f);
    Gdiplus::Color cp_bg = copied
        ? (dark ? argb(56, 0x22C55E) : argb(38, 0x16A34A))
        : (hov_cp ? (dark ? argb(62, 0xF59E0B) : argb(46, 0xD97706)) : amber_bg);
    Gdiplus::Color cp_fg = copied ? p.ring_green : amber;
    fill_rr(g, rc_cp.X, rc_cp.Y, rc_cp.Width, rc_cp.Height, 7.0f, cp_bg);

    if (!copied) {
        // 矢量复制图标
        draw_rr(g, rc_cp.X + 10.0f, rc_cp.Y + 6.0f, 8.0f, 10.0f, 1.4f, cp_fg, 1.25f);
        draw_rr(g, rc_cp.X + 13.5f, rc_cp.Y + 9.0f, 8.0f, 10.0f, 1.4f, cp_fg, 1.25f);
        draw_text(g, zh_ ? L"一键复制反馈报告" : L"Copy Report", false, 11.2f, Gdiplus::FontStyleBold,
                  Gdiplus::RectF(rc_cp.X + 24.0f, rc_cp.Y, rc_cp.Width - 28.0f, rc_cp.Height),
                  Gdiplus::StringAlignmentCenter, cp_fg);
    } else {
        draw_text(g, zh_ ? L"✓ 已复制到剪贴板" : L"✓ Copied!", false, 11.2f, Gdiplus::FontStyleBold,
                  rc_cp, Gdiplus::StringAlignmentCenter, cp_fg);
    }
    if (rc_cp.Y + rc_cp.Height > kHeaderH && rc_cp.Y < win_h_dip_ - kFooterH) {
        targets_.push_back(HitTarget{TargetKind::CopyFeedback, 0, rc_cp});
    }

    y += 26.0f;

    float box_h = std::max(72.0f, static_cast<float>(feedback_lines_.size()) * 17.5f + 34.0f);
    fill_rr(g, x, y, w, box_h, 10.0f, dark ? argb(255, 0x13151A) : argb(255, 0xEDF1F7));
    draw_rr(g, x + 0.5f, y + 0.5f, w - 1.0f, box_h - 1.0f, 10.0f, card_bd, 1.0f);

    float ly = y + 10.0f;
    for (const auto& ln : feedback_lines_) {
        Gdiplus::Color col = p.text_secondary;
        if (ln.find(L"[HID]") == 0 || ln.find(L"[XInput]") == 0) col = p.text_primary;
        else if (ln.find(L"InIDs=") != std::wstring::npos) col = blue_fg;
        draw_text(g, ln, true, 11.0f, Gdiplus::FontStyleRegular,
                  Gdiplus::RectF(x + 12.0f, ly, w - 24.0f, 17.5f),
                  Gdiplus::StringAlignmentNear, col);
        ly += 17.5f;
    }

    std::wstring hint = zh_
        ? L"# 点击右上角按钮将复制完整报告与预填 [device] 模板（同步保存至 unknown_devices_report.txt）"
        : L"# Copy includes full VID/PID/ReportIDs + [device] template (also saved to unknown_devices_report.txt)";
    draw_text(g, hint, false, 10.6f, Gdiplus::FontStyleRegular,
              Gdiplus::RectF(x + 12.0f, y + box_h - 22.0f, w - 24.0f, 16.0f),
              Gdiplus::StringAlignmentNear, p.text_offline);

    y += box_h + 6.0f;
}

void SetupWindow::render_layered(bool reposition) {
    if (!hwnd_) return;

    dpi_scale_ = ui::get_window_dpi_scale(hwnd_);
    const ui::ThemePalette p = ui::current_palette();
    const bool dark = p.dark;

    const float sc = dpi_scale_;
    const float total_w_dip = win_w_dip_ + kShadowPad * 2.0f;
    const float total_h_dip = win_h_dip_ + kShadowPad * 2.0f;
    const int bmp_w = std::max(1, static_cast<int>(std::ceil(total_w_dip * sc)));
    const int bmp_h = std::max(1, static_cast<int>(std::ceil(total_h_dip * sc)));

    targets_.clear();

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

        // 4 层柔和阴影
        for (int s = 4; s >= 1; --s) {
            float spread = static_cast<float>(s) * 2.0f;
            float dy = static_cast<float>(s) * 1.0f;
            BYTE alpha = static_cast<BYTE>(dark ? (20 - s * 3) : (14 - s * 2));
            fill_rr(g, -spread, -spread + dy, win_w_dip_ + spread * 2.0f, win_h_dip_ + spread * 2.0f,
                    kCornerR + spread * 0.5f, Gdiplus::Color(alpha, 0, 0, 0));
        }

        // 主窗口底板
        Gdiplus::Color win_bg  = dark ? argb(252, 0x18191D) : argb(252, 0xF5F7FA);
        Gdiplus::Color card_bg = dark ? argb(255, 0x22242B) : argb(255, 0xFFFFFF);
        Gdiplus::Color card_bd = dark ? argb(255, 0x323540) : argb(255, 0xDCE1EB);
        Gdiplus::Color blue_fg = dark ? argb(255, 0x38BDF8) : argb(255, 0x0284C7);
        Gdiplus::Color blue_bg = dark ? argb(42,  0x38BDF8) : argb(28,  0x0284C7);

        fill_rr(g, 0.0f, 0.0f, win_w_dip_, win_h_dip_, kCornerR, win_bg);
        draw_rr(g, 0.5f, 0.5f, win_w_dip_ - 1.0f, win_h_dip_ - 1.0f, kCornerR, p.window_border, 1.0f);

        // ================= 顶部标题栏 =================
        // 左上角电量环 Logo（扫描中时旋转绿弧）
        const float lx = kPadX, ly = 21.0f, ld = 24.0f;
        Gdiplus::Pen ltrack(p.ring_track, 3.2f);
        g.DrawEllipse(&ltrack, lx, ly, ld, ld);
        Gdiplus::Pen larc(p.ring_green, 3.2f);
        larc.SetStartCap(Gdiplus::LineCapRound);
        larc.SetEndCap(Gdiplus::LineCapRound);
        const bool busy = scanning_.load() || updating_catalog_.load();
        if (busy) {
            float sec = static_cast<float>(GetTickCount() - spin_start_tick_) / 1000.0f;
            g.DrawArc(&larc, lx, ly, ld, ld, std::fmod(sec * 300.0f, 360.0f) - 90.0f, 125.0f);
        } else {
            g.DrawEllipse(&larc, lx, ly, ld, ld);
        }

#ifdef BL_ENABLE_BLE_SIDECHANNEL
        std::wstring title = zh_ ? L"BatteryLite-BLE 设备检测与协议定制" : L"BatteryLite-BLE Device Setup";
#else
        std::wstring title = zh_ ? L"BatteryLite 设备检测与协议定制" : L"BatteryLite Device Setup";
#endif
        draw_text(g, title, false, 15.2f, Gdiplus::FontStyleBold,
                  Gdiplus::RectF(kPadX + 34.0f, 15.0f, 294.0f, 22.0f),
                  Gdiplus::StringAlignmentNear, p.text_primary);

        std::wstring sub;
        Gdiplus::Color sub_col = deep_probe_ ? p.ring_amber : p.text_secondary;
        if (updating_catalog_.load()) {
            sub = zh_ ? L"正在从云端同步并校验最新社区协议库..." : L"Downloading and validating latest catalog...";
            sub_col = blue_fg;
        } else if (scanning_.load()) {
            sub = zh_ ? L"正在扫描本机蓝牙、2.4G HID 与手柄通道..." : L"Scanning Bluetooth, 2.4G HID & gamepads...";
        } else if (update_notice_until_ != 0 && GetTickCount() < update_notice_until_ && !update_notice_text_.empty()) {
            sub = update_notice_text_;
            sub_col = update_notice_ok_ ? p.ring_green : p.ring_amber;
        } else {
            sub = zh_
                ? (L"已加载 " + std::to_wstring(res_.catalog_rule_count) + L" 条社区规则 · " +
                   (deep_probe_ ? L"深度跨 VID 试探模式" : L"默认安全强校验模式"))
                : (std::to_wstring(res_.catalog_rule_count) + L" catalog rules · " +
                   (deep_probe_ ? L"Deep probe mode" : L"Strict safe whitelist"));
        }
        draw_text(g, sub, false, 11.2f, Gdiplus::FontStyleRegular,
                  Gdiplus::RectF(kPadX + 34.0f, 38.0f, 298.0f, 16.0f),
                  Gdiplus::StringAlignmentNear, sub_col);

        // 右上角：深度试探胶囊开关
        float deep_w = zh_ ? 92.0f : 90.0f;
        float upd_w  = zh_ ? 76.0f : 72.0f;
        float rsc_w  = zh_ ? 64.0f : 64.0f;
        float x_close  = win_w_dip_ - 36.0f;
        float x_rescan = x_close - 6.0f - rsc_w;
        float x_update = x_rescan - 6.0f - upd_w;
        float x_deep   = x_update - 8.0f - deep_w;

        Gdiplus::RectF rc_deep(x_deep, 20.0f, deep_w, 26.0f);
        bool hov_deep = (hovered_kind_ == TargetKind::DeepToggle);
        fill_rr(g, rc_deep.X, rc_deep.Y, rc_deep.Width, rc_deep.Height, 13.0f,
                hov_deep ? (dark ? argb(255, 0x2B2E38) : argb(255, 0xECEFF5)) : card_bg);
        draw_rr(g, rc_deep.X, rc_deep.Y, rc_deep.Width, rc_deep.Height, 13.0f,
                deep_probe_ ? p.ring_amber : card_bd, 1.0f);
        draw_text(g, zh_ ? L"深度试探" : L"Deep", false, 11.0f, Gdiplus::FontStyleRegular,
                  Gdiplus::RectF(rc_deep.X + 8.0f, rc_deep.Y, rc_deep.Width - 34.0f, rc_deep.Height),
                  Gdiplus::StringAlignmentNear, deep_probe_ ? p.ring_amber : p.text_secondary);
        // 迷你开关
        float sw_x = rc_deep.X + rc_deep.Width - 28.0f;
        float sw_y = rc_deep.Y + 6.0f;
        fill_rr(g, sw_x, sw_y, 22.0f, 14.0f, 7.0f,
                deep_probe_ ? p.ring_amber : (dark ? argb(255, 0x454852) : argb(255, 0xCBD2DC)));
        Gdiplus::SolidBrush kn(argb(255, 0xFFFFFF));
        g.FillEllipse(&kn, deep_probe_ ? (sw_x + 10.0f) : (sw_x + 2.0f), sw_y + 2.0f, 10.0f, 10.0f);
        targets_.push_back(HitTarget{TargetKind::DeepToggle, 0, rc_deep});

        // 右上角：手动在线更新规则库按钮
        Gdiplus::RectF rc_upd(x_update, 20.0f, upd_w, 26.0f);
        bool hov_upd = (hovered_kind_ == TargetKind::UpdateCatalogBtn);
        fill_rr(g, rc_upd.X, rc_upd.Y, rc_upd.Width, rc_upd.Height, 8.0f,
                hov_upd ? (dark ? argb(255, 0x2B2E38) : argb(255, 0xE8ECF4)) : card_bg);
        draw_rr(g, rc_upd.X, rc_upd.Y, rc_upd.Width, rc_upd.Height, 8.0f,
                hov_upd ? blue_fg : card_bd, 1.0f);
        draw_text(g, zh_ ? L"↓ 规则库" : L"↓ Rules", false, 11.2f, Gdiplus::FontStyleBold,
                  rc_upd, Gdiplus::StringAlignmentCenter, busy ? p.text_offline : p.text_primary);
        targets_.push_back(HitTarget{TargetKind::UpdateCatalogBtn, 0, rc_upd});

        // 右上角：重扫按钮
        Gdiplus::RectF rc_rescan(x_rescan, 20.0f, rsc_w, 26.0f);
        bool hov_rs = (hovered_kind_ == TargetKind::RescanBtn);
        fill_rr(g, rc_rescan.X, rc_rescan.Y, rc_rescan.Width, rc_rescan.Height, 8.0f,
                hov_rs ? (dark ? argb(65, 0x38BDF8) : argb(44, 0x0284C7)) : blue_bg);
        draw_text(g, zh_ ? L"↻ 重扫" : L"↻ Scan", false, 11.2f, Gdiplus::FontStyleBold,
                  rc_rescan, Gdiplus::StringAlignmentCenter, busy ? p.text_offline : blue_fg);
        targets_.push_back(HitTarget{TargetKind::RescanBtn, 0, rc_rescan});

        // 右上角：关闭按钮
        Gdiplus::RectF rc_close(x_close, 19.0f, 26.0f, 26.0f);
        bool hov_cl = (hovered_kind_ == TargetKind::CloseBtn);
        if (hov_cl) {
            fill_rr(g, rc_close.X, rc_close.Y, rc_close.Width, rc_close.Height, 7.0f,
                    dark ? argb(52, 0xEF4444) : argb(34, 0xDC2626));
        }
        draw_text(g, L"✕", false, 12.5f, Gdiplus::FontStyleRegular, rc_close,
                  Gdiplus::StringAlignmentCenter, hov_cl ? p.ring_red : p.text_secondary);
        targets_.push_back(HitTarget{TargetKind::CloseBtn, 0, rc_close});

        // ================= 中间可滚动视口 =================
        const float view_y = kHeaderH;
        const float view_h = std::max(80.0f, win_h_dip_ - kHeaderH - kFooterH);
        const float content_w = win_w_dip_ - kPadX * 2.0f - (max_scroll_ > 0.5f ? 8.0f : 0.0f);

        Gdiplus::GraphicsState saved_clip = g.Save();
        g.SetClip(Gdiplus::RectF(0.0f, view_y, win_w_dip_, view_h));

        float y = view_y + 8.0f - scroll_y_;

        if (scanning_.load() && res_.catalog_rule_count == 0) {
            fill_rr(g, kPadX, view_y + 32.0f, content_w, 120.0f, 12.0f, card_bg);
            draw_rr(g, kPadX + 0.5f, view_y + 32.5f, content_w - 1.0f, 119.0f, 12.0f, card_bd, 1.0f);
            draw_text(g, zh_ ? L"正在全视野扫描本机无线外设..." : L"Scanning wireless peripherals...",
                      false, 14.5f, Gdiplus::FontStyleBold,
                      Gdiplus::RectF(kPadX, view_y + 62.0f, content_w, 24.0f),
                      Gdiplus::StringAlignmentCenter, p.text_primary);
            draw_text(g, zh_ ? L"蓝牙 HFP/BLE · 原生 XInput · 2.4G HID 协议库比对与安全探测"
                             : L"Bluetooth HFP/BLE · Native XInput · 2.4G HID catalog & safe probe",
                      false, 11.5f, Gdiplus::FontStyleRegular,
                      Gdiplus::RectF(kPadX, view_y + 92.0f, content_w, 20.0f),
                      Gdiplus::StringAlignmentCenter, p.text_secondary);
        } else {
            // Section 1: 已支持与已接入设备
            std::wstring s1 = zh_
                ? (L"已支持与已接入设备 (" + std::to_wstring(res_.supported_items.size()) + L")")
                : (L"Supported & Detected Devices (" + std::to_wstring(res_.supported_items.size()) + L")");
            draw_text(g, s1, false, 12.0f, Gdiplus::FontStyleBold,
                      Gdiplus::RectF(kPadX, y, content_w, 18.0f), Gdiplus::StringAlignmentNear, p.text_secondary);
            y += 24.0f;

            if (res_.supported_items.empty()) {
                fill_rr(g, kPadX, y, content_w, 64.0f, 11.0f, card_bg);
                draw_rr(g, kPadX + 0.5f, y + 0.5f, content_w - 1.0f, 63.0f, 11.0f, card_bd, 1.0f);
                draw_text(g, zh_ ? L"暂未检测到已支持的无线外设" : L"No supported wireless devices found yet",
                          false, 13.0f, Gdiplus::FontStyleBold,
                          Gdiplus::RectF(kPadX, y + 12.0f, content_w, 20.0f),
                          Gdiplus::StringAlignmentCenter, p.text_primary);
                draw_text(g, zh_ ? L"请确认鼠标/手柄/耳机已开机或唤醒后，点击右上角「重扫」"
                                 : L"Wake your mouse/gamepad/headset and click Rescan above",
                          false, 11.2f, Gdiplus::FontStyleRegular,
                          Gdiplus::RectF(kPadX, y + 34.0f, content_w, 18.0f),
                          Gdiplus::StringAlignmentCenter, p.text_secondary);
                y += 72.0f;
            } else {
                for (const auto& item : res_.supported_items) {
                    draw_device_card(g, item, kPadX, y, content_w, dark, p);
                    y += 60.0f;
                }
            }

            // Section 2: 自动探测命中待确认
            if (!res_.pending_items.empty()) {
                y += 6.0f;
                std::wstring s2 = zh_
                    ? (L"自动探测命中 · 请核对电量后确认添加 (" + std::to_wstring(res_.pending_items.size()) + L")")
                    : (L"Auto-Probe Matches · Verify Reading to Save (" + std::to_wstring(res_.pending_items.size()) + L")");
                draw_text(g, s2, false, 12.0f, Gdiplus::FontStyleBold,
                          Gdiplus::RectF(kPadX, y, content_w, 18.0f), Gdiplus::StringAlignmentNear, blue_fg);
                y += 24.0f;
                for (size_t i = 0; i < res_.pending_items.size(); ++i) {
                    draw_pending_card(g, res_.pending_items[i], i, kPadX, y, content_w, dark, p);
                    y += 72.0f;
                }
            }

            // Section 3: 未收录 / 未识别设备开发者反馈区
            if (!res_.feedback_report.empty()) {
                y += 8.0f;
                draw_feedback_section(g, kPadX, y, content_w, dark, p);
            }
        }

        // 细滚动条指示器（仅当内容超出视口高度时显示）
        if (max_scroll_ > 0.5f) {
            float content_h = measure_content_height_dip();
            float thumb_h = std::max(28.0f, view_h * (view_h / std::max(view_h, content_h)));
            float thumb_y = view_y + (view_h - thumb_h) * (scroll_y_ / max_scroll_);
            fill_rr(g, win_w_dip_ - 10.0f, thumb_y, 4.5f, thumb_h, 2.25f,
                    dark ? argb(120, 0x9CA3AF) : argb(120, 0x6B7280));
        }

        g.Restore(saved_clip);

        // ================= 底部操作栏 =================
        const float fy = win_h_dip_ - kFooterH;
        Gdiplus::Pen fsep(card_bd, 1.0f);
        g.DrawLine(&fsep, kPadX, fy, win_w_dip_ - kPadX, fy);

        std::wstring status_txt;
        if (scanning_.load()) {
            status_txt = zh_ ? L"正在检测外设与协议匹配..." : L"Scanning devices and matching protocols...";
        } else {
            status_txt = zh_
                ? (L"本机精简配置: " + std::to_wstring(res_.active_rules.size()) + L" 条按需规则" +
                   (res_.added_count > 0 ? (L"（本次新增 " + std::to_wstring(res_.added_count) + L" 条）") : L"") +
                   (res_.notified_running_app ? L" · 已热重载主程序" : L" · 零常驻内存"))
                : (L"Config: " + std::to_wstring(res_.active_rules.size()) + L" active rules" +
                   (res_.added_count > 0 ? (L" (+" + std::to_wstring(res_.added_count) + L" added)") : L"") +
                   (res_.notified_running_app ? L" · Hot-reloaded" : L" · Ready"));
        }
        draw_text(g, status_txt, false, 11.4f, Gdiplus::FontStyleRegular,
                  Gdiplus::RectF(kPadX, fy + 14.0f, win_w_dip_ - 208.0f, 30.0f),
                  Gdiplus::StringAlignmentNear, p.text_secondary);

        float cta_w = zh_ ? 148.0f : 158.0f;
        Gdiplus::RectF rc_cta(win_w_dip_ - kPadX - cta_w, fy + 13.0f, cta_w, 32.0f);
        bool hov_cta = (hovered_kind_ == TargetKind::LaunchBtn);
        fill_rr(g, rc_cta.X, rc_cta.Y, rc_cta.Width, rc_cta.Height, 9.0f,
                hov_cta ? p.ring_green_hi : p.ring_green);
#ifdef BL_ENABLE_BLE_SIDECHANNEL
        std::wstring cta_lbl = zh_ ? L"启动 BatteryLite-BLE →" : L"Launch BatteryLite-BLE";
#else
        std::wstring cta_lbl = zh_ ? L"启动 BatteryLite →" : L"Launch BatteryLite →";
#endif
        draw_text(g, cta_lbl, false, 12.2f, Gdiplus::FontStyleBold,
                  rc_cta, Gdiplus::StringAlignmentCenter, argb(255, 0xFFFFFF));
        targets_.push_back(HitTarget{TargetKind::LaunchBtn, 0, rc_cta});
    }

    POINT dst_pos{};
    if (!reposition) {
        RECT wr{};
        GetWindowRect(hwnd_, &wr);
        dst_pos.x = wr.left;
        dst_pos.y = wr.top;
    } else {
        POINT cur{};
        GetCursorPos(&cur);
        HMONITOR mon = MonitorFromPoint(cur, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(mon, &mi);
        const RECT& wa = mi.rcWork;
        dst_pos.x = wa.left + ((wa.right - wa.left) - bmp_w) / 2;
        dst_pos.y = wa.top + ((wa.bottom - wa.top) - bmp_h) / 2;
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

const SetupWindow::HitTarget* SetupWindow::hit_test(float x_dip, float y_dip) const {
    for (auto it = targets_.rbegin(); it != targets_.rend(); ++it) {
        if (pt_in(x_dip, y_dip, it->rc)) return &(*it);
    }
    return nullptr;
}

void SetupWindow::handle_click(const HitTarget& t) {
    switch (t.kind) {
        case TargetKind::CloseBtn:
            DestroyWindow(hwnd_);
            break;

        case TargetKind::DeepToggle:
            if (!scanning_.load() && !updating_catalog_.load()) {
                deep_probe_ = !deep_probe_;
                start_async_scan();
            }
            break;

        case TargetKind::UpdateCatalogBtn:
            if (!scanning_.load() && !updating_catalog_.load()) {
                start_async_catalog_update();
            }
            break;

        case TargetKind::RescanBtn:
            if (!scanning_.load() && !updating_catalog_.load()) {
                start_async_scan();
            }
            break;

        case TargetKind::ConfirmPending:
            if (confirm_pending_item(res_, t.index, true, zh_)) {
                compute_window_metrics();
                render_layered(false);
            }
            break;

        case TargetKind::SkipPending:
            if (confirm_pending_item(res_, t.index, false, zh_)) {
                compute_window_metrics();
                render_layered(false);
            }
            break;

        case TargetKind::CopyFeedback:
            if (!res_.feedback_report.empty() && copy_utf8_to_clipboard(res_.feedback_report)) {
                copied_flash_until_ = GetTickCount() + 2600;
                SetTimer(hwnd_, kTimerCopyFlash, 2650, nullptr);
                render_layered(false);
            }
            break;

        case TargetKind::LaunchBtn:
            launch_main_app();
            DestroyWindow(hwnd_);
            break;

        default:
            break;
    }
}

int SetupWindow::run() {
    POINT cur{};
    GetCursorPos(&cur);
    hwnd_ = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_APPWINDOW,
        kSetupWndClass,
        L"BatteryLite Setup",
        WS_POPUP,
        cur.x, cur.y, 10, 10,
        nullptr, nullptr, hinst_, this);
    if (!hwnd_) return 1;

    current_cursor_ = LoadCursorW(nullptr, IDC_ARROW);
    compute_window_metrics();
    render_layered(true);
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);

    start_async_scan();

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    closing_.store(true);
    stop_scan_thread();
    stop_update_thread();
    return 0;
}

LRESULT CALLBACK SetupWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    SetupWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<SetupWindow*>(cs->lpCreateParams);
        if (self) {
            self->hwnd_ = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    self = reinterpret_cast<SetupWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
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

LRESULT SetupWindow::handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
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

        case WM_SETTINGCHANGE:
            if (lp && wcscmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0) {
                render_layered(false);
            }
            return 0;

        case WM_TIMER:
            if (wp == kTimerSpinner) {
                if (scanning_.load() || updating_catalog_.load()) {
                    render_layered(false);
                } else {
                    KillTimer(hwnd, kTimerSpinner);
                }
                return 0;
            }
            if (wp == kTimerCopyFlash) {
                KillTimer(hwnd, kTimerCopyFlash);
                copied_flash_until_ = 0;
                render_layered(false);
                return 0;
            }
            if (wp == kTimerUpdateNotice) {
                KillTimer(hwnd, kTimerUpdateNotice);
                update_notice_until_ = 0;
                update_notice_text_.clear();
                render_layered(false);
                return 0;
            }
            break;

        case kMsgUpdateDone: {
            KillTimer(hwnd, kTimerSpinner);
            stop_update_thread();
            std::unique_ptr<CatalogUpdateResult> upd;
            {
                WinLockGuard lk(scan_mtx_);
                upd = std::move(completed_update_);
            }
            if (upd) {
                update_notice_ok_ = upd->ok;
                if (upd->ok) {
                    update_notice_text_ = zh_
                        ? (L"规则库已更新 (" + std::to_wstring(upd->rule_count) + L" 条 · " +
                           utf8_to_wide(upd->source_name) + L")")
                        : (L"Catalog updated (" + std::to_wstring(upd->rule_count) + L" rules via " +
                           utf8_to_wide(upd->source_name) + L")");
                    update_notice_until_ = GetTickCount() + 6500;
                    SetTimer(hwnd, kTimerUpdateNotice, 6600, nullptr);
                    start_async_scan();
                    return 0;
                } else {
                    update_notice_text_ = upd->error_msg;
                    update_notice_until_ = GetTickCount() + 6500;
                    SetTimer(hwnd, kTimerUpdateNotice, 6600, nullptr);
                }
            }
            render_layered(false);
            return 0;
        }

        case kMsgScanDone: {
            KillTimer(hwnd, kTimerSpinner);
            stop_scan_thread();
            {
                WinLockGuard lk(scan_mtx_);
                if (completed_result_) {
                    res_ = std::move(*completed_result_);
                    completed_result_.reset();
                }
            }
            feedback_lines_ = extract_display_feedback_lines(res_.feedback_report);
            scroll_y_ = 0.0f;
            float prev_h = win_h_dip_;
            compute_window_metrics();
            render_layered(std::fabs(win_h_dip_ - prev_h) > 1.0f);
            return 0;
        }

        case WM_MOUSEWHEEL: {
            if (max_scroll_ > 0.5f) {
                short delta = GET_WHEEL_DELTA_WPARAM(wp);
                scroll_y_ = std::clamp(scroll_y_ - static_cast<float>(delta) * 0.35f, 0.0f, max_scroll_);
                render_layered(false);
            }
            return 0;
        }

        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                DestroyWindow(hwnd);
                return 0;
            }
            if (wp == VK_F5 && !scanning_.load()) {
                start_async_scan();
                return 0;
            }
            break;

        case WM_LBUTTONDOWN: {
            float x = static_cast<float>(static_cast<short>(LOWORD(lp))) / dpi_scale_ - kShadowPad;
            float y = static_cast<float>(static_cast<short>(HIWORD(lp))) / dpi_scale_ - kShadowPad;
            if (hit_test(x, y) == nullptr && y >= 0.0f && y <= kHeaderH) {
                dragging_ = true;
                GetCursorPos(&drag_down_screen_);
                RECT wr{};
                GetWindowRect(hwnd, &wr);
                drag_start_win_.x = wr.left;
                drag_start_win_.y = wr.top;
                SetCapture(hwnd);
                update_cursor(IDC_SIZEALL);
            }
            return 0;
        }

        case WM_CAPTURECHANGED:
            dragging_ = false;
            return 0;

        case WM_MOUSEMOVE: {
            if (!tracking_mouse_) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                tracking_mouse_ = true;
            }
            if (dragging_) {
                POINT cur{};
                GetCursorPos(&cur);
                SetWindowPos(hwnd, nullptr,
                             drag_start_win_.x + (cur.x - drag_down_screen_.x),
                             drag_start_win_.y + (cur.y - drag_down_screen_.y),
                             0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                return 0;
            }

            float x = static_cast<float>(static_cast<short>(LOWORD(lp))) / dpi_scale_ - kShadowPad;
            float y = static_cast<float>(static_cast<short>(HIWORD(lp))) / dpi_scale_ - kShadowPad;
            const HitTarget* t = hit_test(x, y);
            TargetKind nk = t ? t->kind : TargetKind::None;
            size_t ni = t ? t->index : 0;
            if (nk != hovered_kind_ || ni != hovered_idx_) {
                hovered_kind_ = nk;
                hovered_idx_ = ni;
                render_layered(false);
            }
            update_cursor(nk != TargetKind::None ? IDC_HAND : IDC_ARROW);
            return 0;
        }

        case WM_LBUTTONUP: {
            if (dragging_) {
                dragging_ = false;
                if (GetCapture() == hwnd) ReleaseCapture();
                update_cursor(IDC_ARROW);
                return 0;
            }
            float x = static_cast<float>(static_cast<short>(LOWORD(lp))) / dpi_scale_ - kShadowPad;
            float y = static_cast<float>(static_cast<short>(HIWORD(lp))) / dpi_scale_ - kShadowPad;
            if (const HitTarget* t = hit_test(x, y)) {
                HitTarget copy = *t;
                handle_click(copy);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            tracking_mouse_ = false;
            if (hovered_kind_ != TargetKind::None) {
                hovered_kind_ = TargetKind::None;
                hovered_idx_ = 0;
                render_layered(false);
            }
            return 0;

        case WM_DESTROY:
            closing_.store(true);
            KillTimer(hwnd, kTimerSpinner);
            KillTimer(hwnd, kTimerCopyFlash);
            KillTimer(hwnd, kTimerUpdateNotice);
            ShowWindow(hwnd, SW_HIDE);
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace bl::setup
