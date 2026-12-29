#pragma once

#include "core/i18n.hpp"
#include "ui/theme.hpp"
#include "ui/tray_icon.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

namespace bl::ui {

struct ContextMenuState {
    bool desktop_pinned = false;
    bool hover_preview  = true;
    bool multi_icon     = false;
    bool show_offline   = true;
    size_t hidden_count = 0;
    bool charge_anim    = true;
    bool autostart      = false;
    TrayIconStyle icon_style = TrayIconStyle::Ring;
    i18n::LangMode lang = i18n::LangMode::Auto;
};

enum class MenuCloseReason {
    OutsideClick,
    Escape,
    ActionCommand,
    Programmatic,
};

// 方案A：纯 GDI+ + UpdateLayeredWindow 同款圆角自绘右键菜单（零原生 Win32 灰框、零常驻内存）
// - 与二级电量卡片共享深浅色主题，14px 抗锯齿圆角 + 4 层柔和阴影
// - 现代胶囊开关（支持原地连续切换即时生效）+ 内联 3 段式语言切换胶囊（零二级嵌套菜单）
// - 纯异步非模态架构，零 AttachThreadInput，WM_ACTIVATE 延迟关闭防卡死，关闭即释放位图
class ContextMenu {
public:
    using StateProvider   = std::function<ContextMenuState()>;
    using CommandCallback = std::function<void(UINT cmd)>;
    using CloseCallback   = std::function<void(MenuCloseReason reason, UINT executed_cmd)>;

    ContextMenu(HINSTANCE hinst,
                StateProvider get_state,
                CommandCallback on_command,
                CloseCallback on_close);
    ~ContextMenu();

    bool is_visible() const { return hwnd_ != nullptr; }
    HWND hwnd() const { return hwnd_; }

    void show(POINT anchor_screen);
    void hide(MenuCloseReason reason = MenuCloseReason::Programmatic);
    void refresh_if_visible();

private:
    enum class RowKind {
        Action,
        Toggle,
        IconStyle,
        Language,
        Divider,
    };

    enum class IconKind {
        None,
        Card,
        Refresh,
        Setup,
        Pin,
        HoverPreview,
        MultiIcon,
        Offline,
        RestoreHidden,
        ChargeAnim,
        Startup,
        Reset,
        TrayStyle,
        Globe,
        Exit,
    };

    struct MenuRow {
        RowKind kind = RowKind::Action;
        IconKind icon = IconKind::None;
        UINT cmd = 0;
        std::wstring label;
        const wchar_t* shortcut = nullptr;
        bool checked = false;
        bool danger = false;
        float y = 0.0f;
        float h = 0.0f;
    };

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    void rebuild_rows();
    float compute_menu_height_dip() const;
    Gdiplus::RectF segment_rect(const MenuRow& row, int seg_idx) const;

    void render_layered(bool reposition);
    void draw_icon(Gdiplus::Graphics& g, IconKind kind, float cx, float cy, Gdiplus::Color col);
    void draw_toggle_pill(Gdiplus::Graphics& g, float x, float y, bool on, const ThemePalette& p);
    void draw_segmented_row(Gdiplus::Graphics& g, const MenuRow& row, int row_idx,
                            const wchar_t* const labels[3], int active_seg, const ThemePalette& p);
    void draw_text(Gdiplus::Graphics& g, const std::wstring& txt, float size_dip, int style,
                   Gdiplus::RectF rc, Gdiplus::StringAlignment align, Gdiplus::Color col);

    void hit_test(float x_dip, float y_dip, int& out_row, int& out_seg) const;
    void activate_row(int row_idx, int seg_idx);
    void move_keyboard_selection(int delta);
    void update_cursor(LPCWSTR cursor_id);
    void close_internal(MenuCloseReason reason, UINT executed_cmd);

    HINSTANCE hinst_ = nullptr;
    HWND hwnd_ = nullptr;
    StateProvider get_state_;
    CommandCallback on_command_;
    CloseCallback on_close_;

    ContextMenuState state_{};
    std::vector<MenuRow> rows_;

    float dpi_scale_ = 1.0f;
    POINT anchor_screen_{};
    int hovered_row_ = -1;
    int hovered_seg_ = -1;
    bool tracking_mouse_ = false;
    bool closing_ = false;
    DWORD last_show_tick_ = 0;
    HCURSOR current_cursor_ = nullptr;
    const wchar_t* cached_font_name_ = nullptr;
    std::unique_ptr<Gdiplus::FontFamily> cached_font_family_;
};

} // namespace bl::ui
