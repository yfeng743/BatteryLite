#include "core/i18n.hpp"
#include "setup/catalog_updater.hpp"
#include "setup/setup_scanner.hpp"
#include "setup/setup_window.hpp"

#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <string>
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

namespace {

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

void attach_stdout_for_cli() {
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
            } else if (fd != -1) {
                _close(fd);
            } else {
                CloseHandle(h_dup);
            }
        }
    } else if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* fp = nullptr;
        freopen_s(&fp, "CONOUT$", "w", stdout);
        freopen_s(&fp, "CONOUT$", "w", stderr);
    }
    SetConsoleOutputCP(CP_UTF8);
}

int run_headless_cli(bool deep_probe, bool dump_feedback, bool update_catalog) {
    attach_stdout_for_cli();
    const bool zh = bl::i18n::is_chinese();
    auto L = [&](const char* cn, const char* en) -> const char* { return zh ? cn : en; };

    std::printf("============================================================\n");
#ifdef BL_ENABLE_BLE_SIDECHANNEL
    std::printf("  %s\n", L("BatteryLite-BLE 首次检测与协议定制助手 (--auto)",
                            "BatteryLite-BLE Device & BLE Side-Channel Setup (--auto)"));
#else
    std::printf("  %s\n", L("BatteryLite 首次检测与低占用协议定制助手 (--auto)",
                            "BatteryLite First-Run Device & Protocol Setup (--auto)"));
#endif
    if (deep_probe) {
        std::printf("  %s\n", L("[已开启 --deep-probe 深度跨 VID 试探模式]",
                                "[--deep-probe enabled: extended cross-VID probing active]"));
    }
    std::printf("============================================================\n\n");

    if (update_catalog) {
        std::printf("%s\n", L("正在从云端同步并校验最新协议库...",
                              "Downloading and validating latest protocol catalog..."));
        auto upd = bl::setup::download_and_validate_catalog(zh);
        if (upd.ok) {
            std::printf(L("[OK] 规则库已更新（共 %zu 条，来源 %s）\n\n",
                          "[OK] Catalog updated (%zu rules via %s)\n\n"),
                        upd.rule_count, upd.source_name.c_str());
        } else {
            std::printf("[!] %s\n\n", bl::wide_to_utf8(upd.error_msg).c_str());
        }
    }

    auto res = bl::setup::run_setup_scan(deep_probe, dump_feedback, /*auto_accept_probed=*/true, zh);

    std::printf(L("已比对 %zu 条协议库规则，检测到 %zu 台已支持设备：\n",
                  "Checked %zu catalog rules; %zu supported device(s) detected:\n"),
                res.catalog_rule_count, res.supported_items.size());
    for (const auto& d : res.supported_items) {
        const char* tag = L("[已内置]", "[BuiltIn]");
        if (d.state == bl::setup::SetupItemState::ActiveRule) tag = L("[已启用]", "[Active ]");
        else if (d.state == bl::setup::SetupItemState::CatalogAdded ||
                 d.state == bl::setup::SetupItemState::ConfirmedAdded) tag = L("[+ 新增]", "[+ Added]");

        std::string pct = d.percent.has_value()
            ? (std::to_string(*d.percent) + "%")
            : (d.online ? "--" : L("离线", "Off"));
        std::printf("  %s %-26s | %4s | %s\n",
                    tag, bl::wide_to_utf8(d.name).c_str(), pct.c_str(),
                    bl::wide_to_utf8(d.subtitle).c_str());
    }

    if (!res.feedback_report.empty()) {
        std::printf("\n%s", res.feedback_report.c_str());
    }

    std::printf(L("\n本机专属配置: %zu 条按需规则（本次新增 %zu 条）%s\n",
                  "\nPersonalized config: %zu active rules (%zu added)%s\n"),
                res.active_rules.size(), res.added_count,
                res.notified_running_app ? L(" · 已热重载 BatteryLite", " · Hot-reloaded BatteryLite") : "");
    std::fflush(stdout);
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR cmdline, int) {
    bl::i18n::load_lang_from_registry();
    std::wstring args = cmdline ? cmdline : L"";
    bool auto_mode = (args.find(L"--auto") != std::wstring::npos) ||
                     (args.find(L"--cli") != std::wstring::npos);
    bool deep_probe = (args.find(L"--deep-probe") != std::wstring::npos);
    bool dump_feedback = (args.find(L"--dump-feedback") != std::wstring::npos);
    bool update_catalog = (args.find(L"--update-catalog") != std::wstring::npos);

    if (args.find(L"--lang=en") != std::wstring::npos) {
        bl::i18n::set_lang_mode(bl::i18n::LangMode::EnUS);
    } else if (args.find(L"--lang=zh") != std::wstring::npos) {
        bl::i18n::set_lang_mode(bl::i18n::LangMode::ZhCN);
    }

    if (auto_mode || update_catalog) {
        return run_headless_cli(deep_probe, dump_feedback, update_catalog);
    }

    enable_dpi_awareness();

    if (HWND existing = FindWindowW(L"BatteryLiteSetupGuiWnd", nullptr)) {
        ShowWindow(existing, SW_SHOW);
        SetForegroundWindow(existing);
        return 0;
    }

    ULONG_PTR gdiplus_token = 0;
    Gdiplus::GdiplusStartupInput si{};
    Gdiplus::GdiplusStartup(&gdiplus_token, &si, nullptr);

    int rc = 0;
    {
        bl::setup::SetupWindow win(hinst, deep_probe, dump_feedback);
        rc = win.run();
    }

    if (gdiplus_token != 0) {
        Gdiplus::GdiplusShutdown(gdiplus_token);
    }
    return rc;
}
