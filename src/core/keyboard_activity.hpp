#pragma once

#include "core/config.hpp"
#include "core/hid_transport.hpp"

#include <cstdint>
#include <string>
#include <vector>
#include <windows.h>

namespace bl {

// 宿主窗口内部消息：由后台轮询线程通知 UI 线程按需注册/注销键盘 RAWINPUT 监听
inline constexpr UINT WM_SYNC_KBD_RAW_INPUT = WM_APP + 19;

// 2.4G 键盘休眠防唤醒门控（借鉴 Octans keyboard_activity.c）：
// - 仅在本机配置了易唤醒 2.4G 键盘规则时才按需注册 RAWINPUT（仅读取 RID_HEADER 设备句柄与时间戳，
//   绝不读取任何按键内容或键码）；无受保护键盘时彻底注销，静默期 0 开销。
void keyboard_activity_attach(HWND host_hwnd);
void keyboard_activity_apply_registration(HWND host_hwnd);
void keyboard_activity_sync(const std::vector<HidDeviceInfo>& all_hid,
                            const std::vector<DeviceProtocolRule>& active_rules);
void keyboard_activity_on_wm_input(HRAWINPUT input);
void keyboard_activity_forget_handle();

// 返回 true 表示该物理容器下的 2.4G 键盘正处于受保护监控且静默时间 >= quiet_ms
bool keyboard_activity_is_quiet(const std::string& container_id, uint64_t quiet_ms = 30000);

// 判断某条规则是否为需要防唤醒保护的 2.4G 主动写入键盘
bool is_write_wake_keyboard_rule(const DeviceProtocolRule& rule);

} // namespace bl
