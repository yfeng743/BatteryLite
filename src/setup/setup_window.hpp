#pragma once

#include "core/win_sync.hpp"
#include "setup/catalog_updater.hpp"
#include "setup/setup_scanner.hpp"
#include "ui/theme.hpp"

#include <atomic>
#include <memory>
#include <string>
#include <vector>
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

namespace bl::setup {

// 路线 B：与主程序电量卡片同款的纯 GDI+ 现代图形向导窗口（零黑框、零第三方 DLL）
// - 自动跟随 Windows 10/11 深/浅色主题，16px 抗锯齿圆角 + 柔和投影，标题区可拖动
// - 后台异步扫描不卡界面；支持“深度试探”开关、自动探测命中项“确认写入 / 跳过”、
//   未收录设备“一键复制反馈报告”以及底部一键“启动 BatteryLite”
class SetupWindow {
public:
    SetupWindow(HINSTANCE hinst, bool initial_deep_probe, bool dump_feedback);
    ~SetupWindow();

    int run();

private:
    enum class TargetKind {
        None,
        CloseBtn,
        DeepToggle,
        UpdateCatalogBtn,
        RescanBtn,
        RenameDevice,
        ConfirmPending,
        SkipPending,
        CopyFeedback,
        LaunchBtn,
    };

    struct HitTarget {
        TargetKind kind = TargetKind::None;
        size_t index = 0;
        Gdiplus::RectF rc{};
    };

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static DWORD WINAPI scan_thread_entry(LPVOID param);
    static DWORD WINAPI update_thread_entry(LPVOID param);
    LRESULT handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    void start_async_scan();
    void stop_scan_thread();
    void start_async_catalog_update();
    void stop_update_thread();

    void compute_window_metrics();
    float measure_content_height_dip() const;
    void clamp_scroll();
    void render_layered(bool reposition);

    void draw_text(Gdiplus::Graphics& g, const std::wstring& txt, bool mono, float size_dip, int style,
                   Gdiplus::RectF rc, Gdiplus::StringAlignment align, Gdiplus::Color col);
    void draw_device_card(Gdiplus::Graphics& g, const SetupDeviceItem& item, size_t idx,
                          float x, float y, float w, bool dark, const ui::ThemePalette& p);
    void open_rename_dialog(size_t item_idx);
    void draw_pending_card(Gdiplus::Graphics& g, const SetupDeviceItem& item, size_t idx,
                           float x, float y, float w, bool dark, const ui::ThemePalette& p);
    void draw_feedback_section(Gdiplus::Graphics& g, float x, float& y, float w,
                               bool dark, const ui::ThemePalette& p);

    const HitTarget* hit_test(float x_dip, float y_dip) const;
    void handle_click(const HitTarget& t);
    void update_cursor(LPCWSTR cursor_id);

    HINSTANCE hinst_ = nullptr;
    HWND hwnd_ = nullptr;
    bool zh_ = true;
    bool deep_probe_ = false;
    bool dump_feedback_ = false;

    float dpi_scale_ = 1.0f;
    float win_w_dip_ = 648.0f;
    float win_h_dip_ = 588.0f;
    float scroll_y_ = 0.0f;
    float max_scroll_ = 0.0f;

    bool dragging_ = false;
    POINT drag_down_screen_{};
    POINT drag_start_win_{};
    bool tracking_mouse_ = false;
    TargetKind hovered_kind_ = TargetKind::None;
    size_t hovered_idx_ = 0;
    HCURSOR current_cursor_ = nullptr;

    std::atomic<bool> scanning_{false};
    std::atomic<bool> updating_catalog_{false};
    std::atomic<bool> closing_{false};
    DWORD spin_start_tick_ = 0;
    DWORD copied_flash_until_ = 0;
    DWORD update_notice_until_ = 0;
    bool update_notice_ok_ = true;
    std::wstring update_notice_text_;

    HANDLE scan_thread_ = nullptr;
    HANDLE update_thread_ = nullptr;
    WinMutex scan_mtx_;
    std::unique_ptr<SetupScanResult> completed_result_;
    std::unique_ptr<CatalogUpdateResult> completed_update_;
    SetupScanResult res_{};

    std::vector<HitTarget> targets_;
    std::vector<std::wstring> feedback_lines_;

    std::unique_ptr<Gdiplus::FontFamily> ui_font_;
    std::unique_ptr<Gdiplus::FontFamily> mono_font_;
};

} // namespace bl::setup
