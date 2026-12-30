#include "core/config.hpp"
#include "core/i18n.hpp"
#include "core/keyboard_activity.hpp"
#include "core/monitor.hpp"
#include "providers/registry.hpp"
#include "ui/context_menu.hpp"
#include "ui/flyout_window.hpp"
#include "ui/tray_icon.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dbt.h>
#include <fcntl.h>
#include <hidsdi.h>
#include <io.h>
#include <memory>
#include <shellapi.h>
#include <string>
#include <windows.h>

namespace {

constexpr const wchar_t* kHostClassName = L"BatteryLiteHostWnd";
constexpr const wchar_t* kMutexName     = L"Local\\BatteryLite_SingleInstance_Mutex";
constexpr UINT_PTR kTimerHoverShow      = 101;
constexpr UINT_PTR kTimerHoverWatch     = 102;
constexpr DWORD kHoverShowDelayMs       = 200;
constexpr DWORD kHoverLeaveGraceMs      = 140;

struct AppContext {
    bl::BatteryMonitor* monitor = nullptr;
    bl::ui::TrayIcon* tray = nullptr;
    bl::ui::FlyoutWindow* flyout = nullptr;
    bl::ui::ContextMenu* context_menu = nullptr;
    HDEVNOTIFY dev_notify_hid = nullptr;
    HDEVNOTIFY dev_notify_bth = nullptr;
    UINT taskbar_created_msg = 0;
    DWORD last_open_refresh_tick = 0;
    bool demo_mode = false;
    bool initial_trim_done = false;

    // 悬停托盘预览状态（仅在鼠标悬停/预览展开期间启定时器，静默期 0 CPU）
    bool hover_preview_enabled = true;
    bool hover_pending = false;
    UINT hover_tray_uid = 1;
    POINT hover_last_pt{};
    DWORD hover_leave_since = 0;
    DWORD suppress_hover_until = 0;
    std::vector<std::string> hidden_device_ids;
};

std::vector<std::string> parse_hidden_device_ids(const std::string& raw) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t sep = raw.find(';', pos);
        std::string item = (sep == std::string::npos) ? raw.substr(pos) : raw.substr(pos, sep - pos);
        if (!item.empty() && std::find(out.begin(), out.end(), item) == out.end()) {
            out.push_back(std::move(item));
        }
        if (sep == std::string::npos) break;
        pos = sep + 1;
    }
    return out;
}

std::string serialize_hidden_device_ids(const std::vector<std::string>& ids) {
    std::string out;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (i > 0) out.push_back(';');
        out += ids[i];
    }
    return out;
}

void sync_hidden_devices(AppContext* ctx) {
    if (!ctx) return;
    bl::ui::TrayIcon::write_str_pref(L"HiddenDevices", serialize_hidden_device_ids(ctx->hidden_device_ids));
    if (ctx->tray) ctx->tray->set_hidden_device_ids(ctx->hidden_device_ids);
    if (ctx->flyout) ctx->flyout->set_hidden_device_ids(ctx->hidden_device_ids);
}

bool get_tray_hover_rect(const AppContext* ctx, RECT& out_rc) {
    if (ctx && ctx->tray && ctx->tray->get_icon_rect(ctx->hover_tray_uid, out_rc) &&
        out_rc.right > out_rc.left && out_rc.bottom > out_rc.top) {
        return true;
    }
    if (!ctx) return false;
    out_rc.left   = ctx->hover_last_pt.x - 18;
    out_rc.top    = ctx->hover_last_pt.y - 18;
    out_rc.right  = ctx->hover_last_pt.x + 18;
    out_rc.bottom = ctx->hover_last_pt.y + 18;
    return true;
}

bool pt_in_padded(POINT pt, const RECT& r, int pad) {
    return pt.x >= (r.left - pad) && pt.x <= (r.right + pad) &&
           pt.y >= (r.top - pad)  && pt.y <= (r.bottom + pad);
}

bool is_cursor_in_hover_zone(const AppContext* ctx, POINT cur) {
    RECT icon_rc{};
    if (get_tray_hover_rect(ctx, icon_rc) && pt_in_padded(cur, icon_rc, 2)) {
        return true;
    }
    RECT card_rc{};
    if (!ctx || !ctx->flyout || !ctx->flyout->get_screen_rect(card_rc)) {
        return false;
    }
    // 剔除分层窗口外围约 8px 不可见阴影边，贴合实际可见卡片边缘
    RECT visible_card = card_rc;
    if (visible_card.right - visible_card.left > 40 && visible_card.bottom - visible_card.top > 40) {
        visible_card.left   += 8;
        visible_card.top    += 8;
        visible_card.right  -= 8;
        visible_card.bottom -= 8;
    }
    if (PtInRect(&visible_card, cur)) {
        return true;
    }
    // 仅保留“托盘图标正上方/正下方 <-> 可见卡片边缘”的窄颈过渡通道，
    // 绝不横向扩散到旁边的网络/音量/输入法/时钟等任务栏区域
    if (visible_card.bottom <= icon_rc.top + 4 && (icon_rc.top - visible_card.bottom) <= 44) {
        RECT neck{ icon_rc.left - 2, visible_card.bottom - 4, icon_rc.right + 2, icon_rc.top + 2 };
        if (PtInRect(&neck, cur)) return true;
    } else if (icon_rc.bottom <= visible_card.top + 4 && (visible_card.top - icon_rc.bottom) <= 44) {
        RECT neck{ icon_rc.left - 2, icon_rc.bottom - 2, icon_rc.right + 2, visible_card.top + 4 };
        if (PtInRect(&neck, cur)) return true;
    } else if (visible_card.right <= icon_rc.left + 4 && (icon_rc.left - visible_card.right) <= 44) {
        RECT neck{ visible_card.right - 4, icon_rc.top - 2, icon_rc.left + 2, icon_rc.bottom + 2 };
        if (PtInRect(&neck, cur)) return true;
    } else if (icon_rc.right <= visible_card.left + 4 && (visible_card.left - icon_rc.right) <= 44) {
        RECT neck{ icon_rc.right - 2, icon_rc.top - 2, visible_card.left + 4, icon_rc.bottom + 2 };
        if (PtInRect(&neck, cur)) return true;
    }
    return false;
}

void open_context_menu(AppContext* ctx, POINT pt) {
    if (!ctx || !ctx->context_menu) return;
    if (ctx->flyout) ctx->flyout->set_external_menu_open(true);
    ctx->context_menu->show(pt);
    if (ctx->flyout && !ctx->context_menu->is_visible()) {
        ctx->flyout->set_external_menu_open(false);
    }
}

void enable_dpi_awareness() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        auto fn = reinterpret_cast<SetDpiCtxFn>(
            reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
        if (fn && fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
            return;
        }
    }
    SetProcessDPIAware();
}

bl::MonitorSnapshot build_demo_snapshot() {
    bl::MonitorSnapshot s;
    s.updated_unix = bl::unix_now_sec();

    // 1. 100% 满电（深色页白色环 / 浅色页黑色环）
    bl::DeviceBattery d1;
    d1.id = "demo:full";
    d1.name = L"OPPO Enco Free4";
    d1.provider_name = "Bluetooth";
    d1.kind = bl::DeviceKind::Headset;
    d1.connection = bl::ConnectionType::Bluetooth;
    d1.percent = 100;
    d1.online = true;
    d1.last_seen_unix = s.updated_unix;

    // 2. 68% 充电中（绿色圆环呼吸效果）
    bl::DeviceBattery d2;
    d2.id = "demo:chg_pct";
    d2.name = L"SA-MH01";
    d2.provider_name = "RAWM";
    d2.kind = bl::DeviceKind::Mouse;
    d2.connection = bl::ConnectionType::Wireless24G;
    d2.percent = 68;
    d2.charging = true;
    d2.online = true;
    d2.last_seen_unix = s.updated_unix;

    // 3. 仅报告充电中（旋转绿色圆弧）
    bl::DeviceBattery d3;
    d3.id = "demo:chg_only";
    d3.name = bl::i18n::is_chinese() ? L"2.4G 游戏耳机" : L"2.4G Headset";
    d3.provider_name = "ConfigHID";
    d3.kind = bl::DeviceKind::Headset;
    d3.connection = bl::ConnectionType::Wireless24G;
    d3.percent = std::nullopt;
    d3.charging = true;
    d3.online = true;
    d3.last_seen_unix = s.updated_unix;

    // 4. 25% 琥珀色（21-30%）
    bl::DeviceBattery d4;
    d4.id = "demo:amber";
    d4.name = L"ATK F1 Pro";
    d4.provider_name = "ConfigHID";
    d4.kind = bl::DeviceKind::Mouse;
    d4.connection = bl::ConnectionType::Wireless24G;
    d4.percent = 25;
    d4.online = true;
    d4.last_seen_unix = s.updated_unix;

    // 5. 15% 红色（<=20%）
    bl::DeviceBattery d5;
    d5.id = "demo:red";
    d5.name = bl::i18n::is_chinese() ? L"盖世小鸡手柄" : L"GameSir Gamepad";
    d5.provider_name = "ConfigHID";
    d5.kind = bl::DeviceKind::Gamepad;
    d5.connection = bl::ConnectionType::Wireless24G;
    d5.percent = 15;
    d5.online = true;
    d5.last_seen_unix = s.updated_unix;

    // 6. 80% 离线灰环
    bl::DeviceBattery d6;
    d6.id = "demo:offline";
    d6.name = L"YY2950";
    d6.provider_name = "Bluetooth";
    d6.kind = bl::DeviceKind::Headset;
    d6.connection = bl::ConnectionType::Bluetooth;
    d6.percent = 80;
    d6.online = false;
    d6.last_seen_unix = s.updated_unix - 600;

    s.devices = {d1, d2, d3, d4, d5, d6};
    return s;
}

bl::MonitorSnapshot get_current_snapshot(AppContext* ctx) {
    if (ctx->demo_mode) return build_demo_snapshot();
    return ctx->monitor->snapshot();
}

LRESULT CALLBACK host_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* ctx = reinterpret_cast<AppContext*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        ctx = static_cast<AppContext*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(ctx));
        return TRUE;
    }
    if (!ctx) return DefWindowProcW(hwnd, msg, wp, lp);

    if (ctx->taskbar_created_msg != 0 && msg == ctx->taskbar_created_msg) {
        ctx->tray->recreate();
        return 0;
    }

    switch (msg) {
        case bl::ui::WM_DEVICES_UPDATED: {
            auto snap = get_current_snapshot(ctx);
            ctx->tray->update(snap);
            ctx->flyout->update(snap);
            if (!ctx->initial_trim_done) {
                ctx->initial_trim_done = true;
                if (!ctx->flyout->is_visible()) {
                    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
                }
            }
            return 0;
        }

        case bl::ui::WM_SHOW_EXISTING_FLYOUT:
            ctx->flyout->show(get_current_snapshot(ctx));
            if (!ctx->demo_mode && GetTickCount() - ctx->last_open_refresh_tick > 2500) {
                ctx->last_open_refresh_tick = GetTickCount();
                ctx->monitor->request_refresh(0);
            }
            return 0;

        case bl::ui::WM_RELOAD_CONFIG:
            if (!ctx->demo_mode) ctx->monitor->request_refresh(0);
            return 0;

        case bl::ui::WM_TRAY_CALLBACK: {
            UINT ev = static_cast<UINT>(lp);
            if (ev == WM_MOUSEMOVE) {
                if (!ctx->hover_preview_enabled) return 0;
                if (ctx->context_menu && ctx->context_menu->is_visible()) return 0;
                if (GetTickCount() < ctx->suppress_hover_until) return 0;

                ctx->hover_tray_uid = static_cast<UINT>(wp);
                GetCursorPos(&ctx->hover_last_pt);
                ctx->hover_leave_since = 0;

                const bool can_hover_show = !ctx->flyout->is_visible() ||
                                            (ctx->flyout->desktop_pinned() && !ctx->flyout->is_temp_topmost());
                if (can_hover_show && !ctx->hover_pending) {
                    ctx->hover_pending = true;
                    SetTimer(hwnd, kTimerHoverShow, kHoverShowDelayMs, nullptr);
                }
            } else if (ev == WM_LBUTTONUP) {
                KillTimer(hwnd, kTimerHoverShow);
                ctx->hover_pending = false;
                if (ctx->context_menu && ctx->context_menu->is_visible()) {
                    ctx->context_menu->hide();
                }
                if (ctx->flyout->desktop_pinned()) {
                    if (!ctx->flyout->is_visible()) {
                        ctx->flyout->show(get_current_snapshot(ctx), /*activate=*/true);
                    } else if (!ctx->flyout->is_temp_topmost()) {
                        ctx->flyout->set_temp_topmost(true, /*activate=*/true);
                    } else if (ctx->flyout->is_hover_preview() &&
                               GetTickCount() - ctx->flyout->last_show_tick() < 450) {
                        KillTimer(hwnd, kTimerHoverWatch);
                        ctx->flyout->promote_from_hover_preview();
                    } else {
                        KillTimer(hwnd, kTimerHoverWatch);
                        ctx->flyout->set_temp_topmost(false, false);
                        ctx->suppress_hover_until = GetTickCount() + 900;
                    }
                    if (!ctx->demo_mode && GetTickCount() - ctx->last_open_refresh_tick > 2500) {
                        ctx->last_open_refresh_tick = GetTickCount();
                        ctx->monitor->request_refresh(0);
                    }
                } else if (ctx->flyout->is_visible()) {
                    // 若刚刚通过悬停弹出（<450ms）用户顺手点了左键，转为正常交互焦点而不误关
                    if (ctx->flyout->is_hover_preview() &&
                        GetTickCount() - ctx->flyout->last_show_tick() < 450) {
                        KillTimer(hwnd, kTimerHoverWatch);
                        ctx->flyout->promote_from_hover_preview();
                    } else {
                        KillTimer(hwnd, kTimerHoverWatch);
                        ctx->flyout->hide();
                        ctx->suppress_hover_until = GetTickCount() + 900;
                    }
                } else if (GetTickCount() - ctx->flyout->last_hide_tick() > 180) {
                    ctx->flyout->show(get_current_snapshot(ctx), /*activate=*/true);
                    // 打开卡片时主动异步刷新一次，确保“后开机/刚唤醒”的设备立刻由离线转为在线
                    if (!ctx->demo_mode && GetTickCount() - ctx->last_open_refresh_tick > 2500) {
                        ctx->last_open_refresh_tick = GetTickCount();
                        ctx->monitor->request_refresh(0);
                    }
                }
            } else if (ev == WM_RBUTTONUP) {
                KillTimer(hwnd, kTimerHoverShow);
                ctx->hover_pending = false;
                POINT pt{};
                GetCursorPos(&pt);
                open_context_menu(ctx, pt);
            }
            return 0;
        }

        case WM_TIMER:
            if (wp == kTimerHoverShow) {
                KillTimer(hwnd, kTimerHoverShow);
                ctx->hover_pending = false;
                if (!ctx->hover_preview_enabled) return 0;
                if (ctx->context_menu && ctx->context_menu->is_visible()) return 0;
                if (GetTickCount() < ctx->suppress_hover_until) return 0;

                const bool pinned_peek = ctx->flyout->is_visible() &&
                                         ctx->flyout->desktop_pinned() &&
                                         !ctx->flyout->is_temp_topmost();
                if (ctx->flyout->is_visible() && !pinned_peek) return 0;

                POINT cur{};
                GetCursorPos(&cur);
                RECT icon_rc{};
                if (get_tray_hover_rect(ctx, icon_rc) && pt_in_padded(cur, icon_rc, 3)) {
                    // 悬停预览以不抢焦点模式展开（固定底层时临时浮到顶层预览，移开再自动压回底层）
                    if (pinned_peek) {
                        ctx->flyout->set_temp_topmost(true, /*activate=*/false);
                    } else {
                        ctx->flyout->show(get_current_snapshot(ctx), /*activate=*/false);
                        if (ctx->flyout->desktop_pinned()) {
                            ctx->flyout->set_temp_topmost(true, /*activate=*/false);
                        }
                    }
                    ctx->hover_leave_since = 0;
                    SetTimer(hwnd, kTimerHoverWatch, 50, nullptr);
                    if (!ctx->demo_mode && GetTickCount() - ctx->last_open_refresh_tick > 2500) {
                        ctx->last_open_refresh_tick = GetTickCount();
                        ctx->monitor->request_refresh(0);
                    }
                }
                return 0;
            }
            if (wp == kTimerHoverWatch) {
                if (!ctx->flyout->is_visible() || !ctx->flyout->is_hover_preview() ||
                    (ctx->flyout->desktop_pinned() && !ctx->flyout->is_temp_topmost())) {
                    KillTimer(hwnd, kTimerHoverWatch);
                    ctx->hover_leave_since = 0;
                    return 0;
                }
                if (ctx->context_menu && ctx->context_menu->is_visible()) {
                    ctx->hover_leave_since = 0;
                    return 0;
                }
                POINT cur{};
                GetCursorPos(&cur);
                if (is_cursor_in_hover_zone(ctx, cur)) {
                    ctx->hover_leave_since = 0;
                } else {
                    DWORD now = GetTickCount();
                    if (ctx->hover_leave_since == 0) {
                        ctx->hover_leave_since = now;
                    } else if (now - ctx->hover_leave_since >= kHoverLeaveGraceMs) {
                        KillTimer(hwnd, kTimerHoverWatch);
                        ctx->hover_leave_since = 0;
                        if (ctx->flyout->desktop_pinned()) {
                            ctx->flyout->set_temp_topmost(false, false);
                        } else {
                            ctx->flyout->hide();
                        }
                    }
                }
                return 0;
            }
            break;

        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case bl::ui::IDM_REFRESH_NOW:
                    if (!ctx->demo_mode) ctx->monitor->request_refresh(0);
                    return 0;

                case bl::ui::IDM_RUN_SETUP: {
#ifdef BL_ENABLE_BLE_SIDECHANNEL
                    std::wstring setup_exe = bl::get_exe_dir() + L"\\BatteryLite-Setup-BLE.exe";
                    if (GetFileAttributesW(setup_exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
                        setup_exe = bl::get_exe_dir() + L"\\BatteryLite-Setup.exe";
                    }
#else
                    std::wstring setup_exe = bl::get_exe_dir() + L"\\BatteryLite-Setup.exe";
#endif
                    ShellExecuteW(nullptr, L"open", setup_exe.c_str(), nullptr,
                                  bl::get_exe_dir().c_str(), SW_SHOWNORMAL);
                    return 0;
                }

                case bl::ui::IDM_TOGGLE_DESKTOP_PIN: {
                    bool next = !ctx->flyout->desktop_pinned();
                    ctx->flyout->set_desktop_pinned(next);
                    if (next && !ctx->flyout->is_visible()) {
                        ctx->flyout->show(get_current_snapshot(ctx), /*activate=*/false);
                    }
                    return 0;
                }

                case bl::ui::IDM_TOGGLE_HOVER_PREVIEW: {
                    ctx->hover_preview_enabled = !ctx->hover_preview_enabled;
                    bl::ui::TrayIcon::write_bool_pref(L"HoverPreview", ctx->hover_preview_enabled);
                    ctx->tray->set_suppress_tooltip(ctx->hover_preview_enabled);
                    if (!ctx->hover_preview_enabled) {
                        KillTimer(hwnd, kTimerHoverShow);
                        KillTimer(hwnd, kTimerHoverWatch);
                        ctx->hover_pending = false;
                        ctx->hover_leave_since = 0;
                    }
                    return 0;
                }

                case bl::ui::IDM_RESET_CARD_LAYOUT:
                    ctx->flyout->reset_layout();
                    if (!ctx->flyout->is_visible()) {
                        ctx->flyout->show(get_current_snapshot(ctx));
                    }
                    return 0;

                case bl::ui::IDM_TOGGLE_MULTI_ICON:
                    ctx->tray->set_multi_icon_mode(!ctx->tray->multi_icon_mode());
                    return 0;

                case bl::ui::IDM_TOGGLE_OFFLINE: {
                    bool next = !ctx->flyout->show_offline();
                    ctx->flyout->set_show_offline(next);
                    bl::ui::TrayIcon::write_bool_pref(L"ShowOffline", next);
                    return 0;
                }

                case bl::ui::IDM_RESTORE_HIDDEN: {
                    ctx->hidden_device_ids.clear();
                    sync_hidden_devices(ctx);
                    return 0;
                }

                case bl::ui::IDM_TOGGLE_CHARGE_ANIM: {
                    bool next = !ctx->flyout->charging_animation();
                    ctx->flyout->set_charging_animation(next);
                    bl::ui::TrayIcon::write_bool_pref(L"ChargingAnim", next);
                    return 0;
                }

                case bl::ui::IDM_ICON_RING:
                    ctx->tray->set_icon_style(bl::ui::TrayIconStyle::Ring);
                    return 0;

                case bl::ui::IDM_ICON_NUMBER:
                    ctx->tray->set_icon_style(bl::ui::TrayIconStyle::Number);
                    return 0;

                case bl::ui::IDM_ICON_BATTERY:
                    ctx->tray->set_icon_style(bl::ui::TrayIconStyle::Battery);
                    return 0;

                case bl::ui::IDM_LANG_AUTO:
                case bl::ui::IDM_LANG_ZH:
                case bl::ui::IDM_LANG_EN: {
                    bl::i18n::LangMode next_lang = bl::i18n::LangMode::Auto;
                    if (LOWORD(wp) == bl::ui::IDM_LANG_ZH) next_lang = bl::i18n::LangMode::ZhCN;
                    else if (LOWORD(wp) == bl::ui::IDM_LANG_EN) next_lang = bl::i18n::LangMode::EnUS;
                    bl::i18n::save_lang_to_registry(next_lang);
                    auto snap = get_current_snapshot(ctx);
                    ctx->tray->update(snap);
                    ctx->flyout->update(snap);
                    return 0;
                }

                case bl::ui::IDM_TOGGLE_AUTOSTART: {
                    bool enabled = bl::ui::TrayIcon::is_autostart_enabled();
                    bl::ui::TrayIcon::set_autostart_enabled(!enabled);
                    return 0;
                }

                case bl::ui::IDM_EXIT_APP:
                    KillTimer(hwnd, kTimerHoverShow);
                    KillTimer(hwnd, kTimerHoverWatch);
                    if (ctx->context_menu) ctx->context_menu->hide();
                    ctx->flyout->hide();
                    PostQuitMessage(0);
                    return 0;
            }
            break;

        case bl::WM_SYNC_KBD_RAW_INPUT:
            bl::keyboard_activity_apply_registration(hwnd);
            return 0;

        case WM_INPUT:
            bl::keyboard_activity_on_wm_input(reinterpret_cast<HRAWINPUT>(lp));
            return 0;

        case WM_INPUT_DEVICE_CHANGE:
            bl::keyboard_activity_forget_handle();
            return 0;

        case WM_DEVICECHANGE:
            bl::keyboard_activity_forget_handle();
            if (!ctx->demo_mode && (wp == DBT_DEVICEARRIVAL ||
                                    wp == DBT_DEVICEREMOVECOMPLETE ||
                                    wp == DBT_DEVNODES_CHANGED)) {
                // 蓝牙设备连入/断开或 2.4G 接收器插拔都会触发 DBT_DEVNODES_CHANGED，防抖 1.5s 自动刷新
                ctx->monitor->request_refresh(1500);
            }
            return TRUE;

        case WM_SETTINGCHANGE:
            if (lp && wcscmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0) {
                auto snap = get_current_snapshot(ctx);
                ctx->tray->update(snap);
                ctx->flyout->update(snap);
                if (ctx->context_menu) ctx->context_menu->refresh_if_visible();
            }
            return 0;

        case WM_DESTROY:
            bl::keyboard_activity_attach(nullptr);
            KillTimer(hwnd, kTimerHoverShow);
            KillTimer(hwnd, kTimerHoverWatch);
            if (ctx->dev_notify_hid) {
                UnregisterDeviceNotification(ctx->dev_notify_hid);
                ctx->dev_notify_hid = nullptr;
            }
            if (ctx->dev_notify_bth) {
                UnregisterDeviceNotification(ctx->dev_notify_bth);
                ctx->dev_notify_bth = nullptr;
            }
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wp, lp);
}

int run_probe_cli() {
    HANDLE h_out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD ftype = (h_out && h_out != INVALID_HANDLE_VALUE) ? GetFileType(h_out) : FILE_TYPE_UNKNOWN;
    if (ftype == FILE_TYPE_PIPE || ftype == FILE_TYPE_DISK) {
        HANDLE h_dup = INVALID_HANDLE_VALUE;
        if (DuplicateHandle(GetCurrentProcess(), h_out, GetCurrentProcess(), &h_dup, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
            FILE* fp = nullptr;
            freopen_s(&fp, "NUL", "w", stdout);
            int fd = _open_osfhandle(reinterpret_cast<intptr_t>(h_dup), _O_TEXT);
            if (fd != -1 && _fileno(stdout) >= 0) {
                _dup2(fd, _fileno(stdout));
                _close(fd);
                setvbuf(stdout, nullptr, _IONBF, 0);
            }
        }
    } else if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* fp = nullptr;
        freopen_s(&fp, "CONOUT$", "w", stdout);
        freopen_s(&fp, "CONOUT$", "w", stderr);
    }
    SetConsoleOutputCP(CP_UTF8);

#ifdef BL_ENABLE_BLE_SIDECHANNEL
    std::printf("=== BatteryLite-BLE --probe 硬件探测模式 (XInput + BLE 侧信道) ===\n");
#else
    std::printf("=== BatteryLite --probe 硬件探测模式 ===\n");
#endif
    bl::BatteryMonitor monitor(bl::providers::create_default_providers(), 30);
    auto snap = monitor.poll_once_sync(true);

    std::printf("\n--- 探测结果汇总 (%zu 台设备) ---\n", snap.devices.size());
    for (const auto& d : snap.devices) {
        const char* conn = (d.connection == bl::ConnectionType::Bluetooth) ? "Bluetooth" : "2.4G";
        if (d.percent.has_value()) {
            std::printf("  * [%s] %s (%s): %u%%%s%s\n",
                        conn,
                        bl::wide_to_utf8(d.name).c_str(),
                        d.id.c_str(),
                        *d.percent,
                        d.charging ? " [充电中]" : "",
                        d.online ? " [在线]" : " [离线]");
        } else {
            std::printf("  * [%s] %s (%s): -- (接收器已连接，等待唤醒/读数)\n",
                        conn,
                        bl::wide_to_utf8(d.name).c_str(),
                        d.id.c_str());
        }
    }
    std::fflush(stdout);
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR cmdline, int) {
    bl::i18n::load_lang_from_registry();
    std::wstring args = cmdline ? cmdline : L"";
    if (args.find(L"--lang=en") != std::wstring::npos) {
        bl::i18n::set_lang_mode(bl::i18n::LangMode::EnUS);
    } else if (args.find(L"--lang=zh") != std::wstring::npos) {
        bl::i18n::set_lang_mode(bl::i18n::LangMode::ZhCN);
    }
    if (args.find(L"--probe") != std::wstring::npos) {
        return run_probe_cli();
    }
    const bool demo_mode = (args.find(L"--demo") != std::wstring::npos);

    enable_dpi_awareness();

    HANDLE single_mutex = nullptr;
    if (!demo_mode) {
        single_mutex = CreateMutexW(nullptr, TRUE, kMutexName);
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            HWND existing = FindWindowW(kHostClassName, nullptr);
            if (existing) PostMessageW(existing, bl::ui::WM_SHOW_EXISTING_FLYOUT, 0, 0);
            if (single_mutex) CloseHandle(single_mutex);
            return 0;
        }
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &host_wnd_proc;
    wc.hInstance = hinst;
    wc.lpszClassName = kHostClassName;
    RegisterClassExW(&wc);

    bl::BatteryMonitor monitor(bl::providers::create_default_providers(), 30);
    bl::ui::TrayIcon tray;

    AppContext ctx{};
    ctx.monitor = &monitor;
    ctx.tray = &tray;
    ctx.taskbar_created_msg = RegisterWindowMessageW(L"TaskbarCreated");
    ctx.demo_mode = demo_mode;

    HWND host_hwnd = CreateWindowExW(
        0, kHostClassName, L"BatteryLiteHost", 0,
        0, 0, 0, 0, nullptr, nullptr, hinst, &ctx);
    if (!host_hwnd) {
        if (single_mutex) CloseHandle(single_mutex);
        return 1;
    }
    bl::keyboard_activity_attach(host_hwnd);

    bl::ui::FlyoutWindow flyout(
        hinst,
        [&]() {
            if (!demo_mode) monitor.request_refresh(0);
        },
        [&](POINT pt) {
            open_context_menu(&ctx, pt);
        },
        [&](const std::string& pinned_id) {
            tray.set_pinned_device_id(pinned_id);
        });
    ctx.hidden_device_ids = parse_hidden_device_ids(bl::ui::TrayIcon::read_str_pref(L"HiddenDevices"));
    tray.set_hidden_device_ids(ctx.hidden_device_ids);

    flyout.set_show_offline(bl::ui::TrayIcon::read_bool_pref(L"ShowOffline", true));
    flyout.set_charging_animation(bl::ui::TrayIcon::read_bool_pref(L"ChargingAnim", true));
    flyout.load_saved_layout();
    flyout.set_pinned_device_id(tray.pinned_device_id());
    flyout.set_hidden_device_ids(ctx.hidden_device_ids);
    flyout.set_hide_callbacks(
        [&](const std::string& id) {
            if (!id.empty() &&
                std::find(ctx.hidden_device_ids.begin(), ctx.hidden_device_ids.end(), id) == ctx.hidden_device_ids.end()) {
                ctx.hidden_device_ids.push_back(id);
                sync_hidden_devices(&ctx);
            }
        },
        [&]() {
            ctx.hidden_device_ids.clear();
            sync_hidden_devices(&ctx);
        });
    ctx.flyout = &flyout;

    bl::ui::ContextMenu context_menu(
        hinst,
        [&]() {
            bl::ui::ContextMenuState st;
            st.desktop_pinned = flyout.desktop_pinned();
            st.hover_preview  = ctx.hover_preview_enabled;
            st.multi_icon     = tray.multi_icon_mode();
            st.show_offline   = flyout.show_offline();
            st.hidden_count   = ctx.hidden_device_ids.size();
            st.charge_anim    = flyout.charging_animation();
            st.autostart      = bl::ui::TrayIcon::is_autostart_enabled();
            st.icon_style     = tray.icon_style();
            st.lang           = bl::i18n::get_lang_mode();
            return st;
        },
        [host_hwnd](UINT cmd) {
            SendMessageW(host_hwnd, WM_COMMAND, MAKEWPARAM(cmd, 0), 0);
        },
        [&](bl::ui::MenuCloseReason reason, UINT executed_cmd) {
            flyout.set_external_menu_open(false);
            if (!flyout.is_visible()) return;
            if (reason == bl::ui::MenuCloseReason::Escape ||
                executed_cmd == bl::ui::IDM_REFRESH_NOW ||
                executed_cmd == bl::ui::IDM_RESET_CARD_LAYOUT ||
                executed_cmd == bl::ui::IDM_RESTORE_HIDDEN) {
                flyout.focus_if_visible();
            } else if (reason == bl::ui::MenuCloseReason::OutsideClick) {
                HWND fg = GetForegroundWindow();
                if (!flyout.desktop_pinned() && fg != flyout.hwnd()) {
                    flyout.hide();
                } else if (flyout.desktop_pinned() && flyout.is_temp_topmost() && fg != flyout.hwnd()) {
                    flyout.set_temp_topmost(false, false);
                }
            }
        });
    ctx.context_menu = &context_menu;

    GUID hid_guid{};
    HidD_GetHidGuid(&hid_guid);
    DEV_BROADCAST_DEVICEINTERFACE_W filter{};
    filter.dbcc_size = sizeof(filter);
    filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    filter.dbcc_classguid = hid_guid;
    ctx.dev_notify_hid = RegisterDeviceNotificationW(host_hwnd, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);

    // 同时注册蓝牙无线端口接口通知（配合 DBT_DEVNODES_CHANGED 捕获后开机蓝牙连接）
    constexpr GUID kGuidBthPort = {
        0x0850302A, 0xB344, 0x4FDA, {0x9B, 0xE9, 0x90, 0x57, 0x6B, 0x8D, 0x46, 0xF0}};
    DEV_BROADCAST_DEVICEINTERFACE_W bth_filter{};
    bth_filter.dbcc_size = sizeof(bth_filter);
    bth_filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    bth_filter.dbcc_classguid = kGuidBthPort;
    ctx.dev_notify_bth = RegisterDeviceNotificationW(host_hwnd, &bth_filter, DEVICE_NOTIFY_WINDOW_HANDLE);

    ctx.hover_preview_enabled = bl::ui::TrayIcon::read_bool_pref(L"HoverPreview", true);
    tray.set_suppress_tooltip(ctx.hover_preview_enabled);
    tray.create(host_hwnd);

    if (demo_mode) {
        auto snap = build_demo_snapshot();
        tray.update(snap);
        flyout.show(snap);
    } else {
        monitor.start([host_hwnd]() {
            PostMessageW(host_hwnd, bl::ui::WM_DEVICES_UPDATED, 0, 0);
        });
        if (flyout.desktop_pinned()) {
            flyout.show(monitor.snapshot(), /*activate=*/false);
        }
    }

    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    monitor.stop();
    context_menu.hide();
    flyout.hide();
    tray.destroy();
    DestroyWindow(host_hwnd);
    if (single_mutex) CloseHandle(single_mutex);
    return 0;
}
