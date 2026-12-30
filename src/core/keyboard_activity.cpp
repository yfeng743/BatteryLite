#include "core/keyboard_activity.hpp"

#include "core/win_sync.hpp"

#include <algorithm>
#include <atomic>

namespace bl {

namespace {

struct KeyboardWatchSource {
    uint64_t path_hash = 0;
    uint64_t last_ms = 0;
    std::string container_id;
};

WinMutex g_kbd_mtx;
std::vector<KeyboardWatchSource> g_sources;
std::atomic<HWND> g_host_hwnd{nullptr};
std::atomic<bool> g_want_registered{false};
bool g_registered_on_ui = false;

// 以下两项仅在 UI 宿主窗口线程访问
HANDLE g_last_raw_device = nullptr;
uint64_t g_last_path_hash = 0;

uint64_t hash_hid_path_norm(const wchar_t* path) {
    if (!path || !*path) return 0;
    const wchar_t* p = path;
    // 兼容部分 Windows 版本 RIDI_DEVICENAME 返回 "\??\HID#..." 而非 "\\?\HID#..."
    uint64_t h = 14695981039346656037ULL;
    auto feed = [&](wchar_t c) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
        h ^= static_cast<uint64_t>(c & 0xFFu);
        h *= 1099511628211ULL;
    };
    if (p[0] == L'\\' && p[1] == L'?' && p[2] == L'?' && p[3] == L'\\') {
        feed(L'\\');
        feed(L'\\');
        feed(L'?');
        feed(L'\\');
        p += 4;
    }
    for (; *p; ++p) {
        feed(*p);
    }
    return h;
}

} // namespace

bool is_write_wake_keyboard_rule(const DeviceProtocolRule& rule) {
    if (rule.kind != DeviceKind::Keyboard) return false;
    if (rule.is_ble_sidechannel()) return false;
    if (rule.engine == "hid_passive" ||
        rule.engine == "hid_std_batt" ||
        rule.engine == "beken_passive") {
        return false;
    }
    return true;
}

void keyboard_activity_attach(HWND host_hwnd) {
    g_host_hwnd.store(host_hwnd);
}

void keyboard_activity_apply_registration(HWND host_hwnd) {
    if (!host_hwnd) return;
    const bool want = g_want_registered.load();
    if (want == g_registered_on_ui) return;

    RAWINPUTDEVICE rid{};
    rid.usUsagePage = 0x01; // Generic Desktop
    rid.usUsage     = 0x06; // Keyboard
    rid.dwFlags     = want ? (RIDEV_INPUTSINK | RIDEV_DEVNOTIFY) : RIDEV_REMOVE;
    rid.hwndTarget  = want ? host_hwnd : nullptr;
    if (RegisterRawInputDevices(&rid, 1, sizeof(rid))) {
        g_registered_on_ui = want;
        if (!want) {
            g_last_raw_device = nullptr;
            g_last_path_hash = 0;
        }
    }
}

void keyboard_activity_sync(const std::vector<HidDeviceInfo>& all_hid,
                            const std::vector<DeviceProtocolRule>& active_rules) {
    std::vector<KeyboardWatchSource> next;
    constexpr size_t kMaxSources = 24;

    for (const auto& rule : active_rules) {
        if (!is_write_wake_keyboard_rule(rule)) continue;
        for (const auto& rx : all_hid) {
            if (rx.container_id.empty()) continue;
            if (!rule.matches_device(rx.vid, rx.pid, rx.usage_page, rx.usage, rx.product)) continue;

            for (const auto& kb : all_hid) {
                if (next.size() >= kMaxSources) break;
                if (kb.usage_page != 0x0001 || kb.usage != 0x0006 || kb.path.empty()) continue;
                if (kb.vid != rx.vid || kb.pid != rx.pid || kb.container_id != rx.container_id) continue;

                uint64_t ph = hash_hid_path_norm(kb.path.c_str());
                if (ph == 0) continue;
                bool dup = false;
                for (const auto& item : next) {
                    if (item.path_hash == ph) {
                        dup = true;
                        break;
                    }
                }
                if (!dup) {
                    KeyboardWatchSource s;
                    s.path_hash = ph;
                    s.last_ms = 0;
                    s.container_id = rx.container_id;
                    next.push_back(std::move(s));
                }
            }
        }
    }

    const bool want = !next.empty();
    bool need_notify = false;
    {
        WinLockGuard lk(g_kbd_mtx);
        if (next.empty() && g_sources.empty() && !g_want_registered.load()) {
            return;
        }
        for (auto& item : next) {
            for (const auto& prev : g_sources) {
                if (prev.path_hash == item.path_hash && prev.container_id == item.container_id) {
                    item.last_ms = prev.last_ms;
                    break;
                }
            }
        }
        g_sources = std::move(next);
        if (g_want_registered.exchange(want) != want) {
            need_notify = true;
        }
    }

    if (need_notify) {
        HWND host = g_host_hwnd.load();
        if (host) {
            PostMessageW(host, WM_SYNC_KBD_RAW_INPUT, 0, 0);
        }
    }
}

void keyboard_activity_forget_handle() {
    g_last_raw_device = nullptr;
    g_last_path_hash = 0;
}

void keyboard_activity_on_wm_input(HRAWINPUT input) {
    if (!input) return;
    // 仅请求 RID_HEADER：绝不读取按键扫描码、虚拟键或任何键盘内容
    RAWINPUTHEADER header{};
    UINT size = sizeof(header);
    if (GetRawInputData(input, RID_HEADER, &header, &size, sizeof(header)) != sizeof(header)) {
        return;
    }
    if (header.dwType != RIM_TYPEKEYBOARD || !header.hDevice) return;

    if (header.hDevice != g_last_raw_device) {
        wchar_t name[512]{};
        UINT chars = static_cast<UINT>(std::size(name) - 1);
        UINT n = GetRawInputDeviceInfoW(header.hDevice, RIDI_DEVICENAME, name, &chars);
        if (n == 0 || n == static_cast<UINT>(-1) || n >= std::size(name)) {
            return;
        }
        name[n] = L'\0';
        g_last_path_hash = hash_hid_path_norm(name);
        g_last_raw_device = header.hDevice;
    }
    if (g_last_path_hash == 0) return;

    const uint64_t now = GetTickCount64();
    WinLockGuard lk(g_kbd_mtx);
    for (auto& src : g_sources) {
        if (src.path_hash == g_last_path_hash) {
            src.last_ms = now;
        }
    }
}

bool keyboard_activity_is_quiet(const std::string& container_id, uint64_t quiet_ms) {
    if (container_id.empty()) return false;
    const uint64_t now = GetTickCount64();
    bool tracked = false;
    bool quiet = false;
    WinLockGuard lk(g_kbd_mtx);
    for (const auto& src : g_sources) {
        if (src.container_id != container_id) continue;
        tracked = true;
        if (src.last_ms == 0 || (now >= src.last_ms && (now - src.last_ms) >= quiet_ms)) {
            quiet = true;
        } else {
            return false;
        }
    }
    return tracked && quiet;
}

} // namespace bl
