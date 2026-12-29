#pragma once

#include "core/monitor.hpp"
#include "ui/theme.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

namespace bl::ui {

// 纯 GDI+ + UpdateLayeredWindow 分层圆角弹出卡片（零 Direct2D / 零 D3D11 / 零显卡驱动常驻堆）：
// - 一级视图：图二同款极简横向圆环网格总览（点击任意圆环进入二级单设备详情页）
// - 二级视图：单设备大圆环、精确连接/协议/ID，支持“固定到托盘显示”与“刷新”
// - 毫秒级弹出，Win10 / Win11 均具备真抗锯齿圆角与柔和阴影，关闭即释放位图维持 ~2-4 MB 内存
class FlyoutWindow {
public:
    using ActionCallback = std::function<void()>;
    using MenuCallback   = std::function<void(POINT)>;
    using PinCallback    = std::function<void(const std::string&)>;

    FlyoutWindow(HINSTANCE hinst, ActionCallback on_refresh, MenuCallback on_menu, PinCallback on_pin);
    ~FlyoutWindow();

    bool is_visible() const { return hwnd_ != nullptr; }
    HWND hwnd() const { return hwnd_; }
    DWORD last_show_tick() const { return last_show_tick_; }
    DWORD last_hide_tick() const { return last_hide_tick_; }

    bool is_hover_preview() const { return hover_preview_; }
    void promote_from_hover_preview();
    bool get_screen_rect(RECT& out_rc) const;

    void set_external_menu_open(bool open) { menu_open_ = open; }
    void focus_if_visible();

    void set_show_offline(bool show);
    bool show_offline() const { return show_offline_; }

    void set_charging_animation(bool enabled);
    bool charging_animation() const { return charging_anim_; }

    void set_desktop_pinned(bool pinned);
    bool desktop_pinned() const { return desktop_pinned_; }

    bool is_temp_topmost() const { return temp_topmost_; }
    void set_temp_topmost(bool on, bool activate = false);

    void set_hidden_device_ids(const std::vector<std::string>& ids);
    void set_hide_callbacks(PinCallback on_hide, ActionCallback on_restore_hidden);

    void load_saved_layout();
    void reset_layout();

    void set_pinned_device_id(const std::string& id);

    void show(const MonitorSnapshot& snap, bool activate = true);
    void hide();
    void update(const MonitorSnapshot& snap);

private:
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    std::vector<DeviceBattery> visible_devices() const;
    bool is_device_hidden(const std::string& id) const;
    const DeviceBattery* find_selected_device() const;
    void compute_card_size_dip(float& out_w, float& out_h, size_t& out_cols) const;
    bool wants_bottom_layer() const { return desktop_pinned_ && !temp_topmost_; }
    void apply_z_order();

    void render_layered(bool keep_anchor);
    void sync_anim_timer();
    bool has_visible_charging_device() const;
    void draw_battery_ring(Gdiplus::Graphics& g, float cx, float cy, float radius, float stroke,
                           const DeviceBattery& dev, const ThemePalette& p);
    void paint_overview(Gdiplus::Graphics& g, const ThemePalette& p,
                        const std::vector<DeviceBattery>& devs, float cw, float ch, size_t cols);
    void paint_detail(Gdiplus::Graphics& g, const ThemePalette& p,
                      const DeviceBattery& dev, float cw, float ch);

    void draw_ring_tile(Gdiplus::Graphics& g, const DeviceBattery& dev,
                        Gdiplus::RectF rc, bool hovered, const ThemePalette& p);
    void draw_center_icon(Gdiplus::Graphics& g, DeviceKind kind, bool charging,
                          float cx, float cy, float scale, Gdiplus::Color col);
    void draw_text(Gdiplus::Graphics& g, const std::wstring& txt, float size_dip, int style,
                   Gdiplus::RectF rc, Gdiplus::StringAlignment align, Gdiplus::Color col);

    Gdiplus::RectF detail_back_rect() const;
    Gdiplus::RectF detail_hide_rect() const;
    Gdiplus::RectF detail_pin_rect() const;
    Gdiplus::RectF detail_refresh_rect() const;
    Gdiplus::RectF empty_restore_rect(float cw) const;
    Gdiplus::RectF resize_grip_rect(float cw, float ch) const;
    float effective_scale() const { return dpi_scale_ * ui_scale_; }
    void save_layout() const;
    void flush_layout_if_dirty();
    void update_cursor(LPCWSTR cursor_id);
    void schedule_throttled_render();

    HINSTANCE hinst_ = nullptr;
    HWND hwnd_ = nullptr;
    ActionCallback on_refresh_;
    MenuCallback on_menu_;
    PinCallback on_pin_;
    PinCallback on_hide_;
    ActionCallback on_restore_hidden_;
    MonitorSnapshot snap_;
    bool show_offline_ = true;
    bool charging_anim_ = true;
    bool desktop_pinned_ = false;
    bool temp_topmost_ = false;
    bool card_hover_peek_ = false;
    bool card_peek_pending_ = false;
    DWORD suppress_card_peek_until_ = 0;
    bool anim_timer_active_ = false;
    DWORD anim_start_tick_ = 0;
    std::string pinned_device_id_;
    std::string selected_device_id_;
    std::vector<std::string> hidden_device_ids_;

    float dpi_scale_ = 1.0f;
    float ui_scale_  = 1.0f;
    bool has_custom_pos_ = false;
    int custom_card_x_ = 0;
    int custom_card_y_ = 0;

    bool lbtn_down_ = false;
    bool dragging_  = false;
    bool resizing_  = false;
    POINT drag_down_screen_{};
    POINT drag_start_card_{};
    float resize_start_scale_ = 1.0f;
    float resize_base_cw_     = 332.0f;

    int hovered_tile_ = -1;
    int hovered_detail_btn_ = 0; // 0=none, 1=back, 2=pin, 3=refresh, 4=hide
    bool hovered_empty_restore_ = false;
    bool hovered_grip_ = false;
    bool tracking_mouse_ = false;
    bool menu_open_ = false;
    bool hover_preview_ = false;
    bool layout_dirty_ = false;
    bool resize_pending_ = false;
    DWORD last_resize_render_tick_ = 0;
    DWORD last_show_tick_ = 0;
    DWORD last_hide_tick_ = 0;
    POINT anchor_cursor_{};
    UINT taskbar_edge_ = 3; // ABE_BOTTOM
    HCURSOR current_cursor_ = nullptr;
    const wchar_t* cached_font_name_ = nullptr;
    std::unique_ptr<Gdiplus::FontFamily> cached_font_family_;
};

} // namespace bl::ui
