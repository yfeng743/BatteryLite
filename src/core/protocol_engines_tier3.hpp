#pragma once

#include "core/config.hpp"
#include "core/hid_transport.hpp"
#include "core/protocol_engines.hpp"

namespace bl::engines_tier3 {

// ---------------------------------------------------------------------------
// Phase C Tier-3A 独立 HID 协议与零写入被动引擎
// ---------------------------------------------------------------------------

// Finalmouse ULX (361D:0100) / Starlight X (361D:0300/0301)
ProtocolQueryResult run_finalmouse_ulx(const HidDeviceInfo& info, bool verbose = false);

// BenQ ZOWIE DW / U2 (04A5:800A/8008) & EC-CW (04A5:8005/8006)
// 红线：严格仅发送电量查询字节（08 B4 15 / 00 A5 03），绝不发其他命令
ProtocolQueryResult run_zowie_dw(const HidDeviceInfo& info, bool verbose = false);

// Delux M800 Ultra / Pro (248A:5B2F/5B2E) Feature 0x0C
ProtocolQueryResult run_delux_m800(const HidDeviceInfo& info, bool verbose = false);

// A4Tech Bloody 2.4G 鼠标 (1956:*) FF02 Feature -> FF01 Input 06 56
ProtocolQueryResult run_a4tech_bloody(const HidDeviceInfo& info, bool verbose = false);

// SinoWealth 公版鼠标接收器 (258A:002F) FF00:0001 8B Feature 0x05 (0x80 链路 -> 0x90 电量)
ProtocolQueryResult run_sinowealth_05(const HidDeviceInfo& info, bool verbose = false);

// Sony PULSE 3D / Gold / Platinum (054C:0D5E, 12BA:0035/0050) 零写入 Report 0xB0
ProtocolQueryResult run_sony_pulse_3d(const HidDeviceInfo& info, bool verbose = false);

// PlayStation Link / PULSE Explore (054C:0ECC) 零写入 GetFeature 0x82/0xB0
ProtocolQueryResult run_ps_link(const HidDeviceInfo& info, bool verbose = false);

// Alienware AW920H (413C:A515) FF13:0001 62B Output 0x06 -> Input 0x07 XOR 校验
ProtocolQueryResult run_alienware_aw920h(const HidDeviceInfo& info, bool verbose = false);

// EPOS H3PRO Hybrid (1395:00CD~00D0) FFFF:0001 107B CRC-8
ProtocolQueryResult run_epos_h3pro(const HidDeviceInfo& info, bool verbose = false);

// Poly / Plantronics BT600 (047F:02EE/02F7) FFA2:0003 64B
ProtocolQueryResult run_poly_bt600(const HidDeviceInfo& info, bool verbose = false);

// ROCCAT Syn Max Air (1E7D:3A3F) FF00 64B mV 曲线
ProtocolQueryResult run_roccat_syn(const HidDeviceInfo& info, bool verbose = false);

// EDIFIER Halo Space / Evo Space (2D99:E049/E048/E057 等) FF14:0001 EC 加密协议
ProtocolQueryResult run_edifier_halo(const HidDeviceInfo& info, bool verbose = false);

// Logitech G735 (046D:0AD8) FF03:0001 271B Report 0xF2
ProtocolQueryResult run_logitech_g735(const HidDeviceInfo& info, bool verbose = false);

// Apple Magic Keyboard 蓝牙 HID (004C/05AC) 零写入 GetInputReport(0x90)
ProtocolQueryResult run_apple_magic_hid(const HidDeviceInfo& info, bool verbose = false);

// Lenovo Legion Go 手柄 (17EF:61EB~61EE) FFA0:0003 零写入被动监听
ProtocolQueryResult run_legion_go_hid(const HidDeviceInfo& info, bool verbose = false);

// Glorious Model I 2 Wireless (093A:821D) FF00:FF00 8B 零写入被动监听
ProtocolQueryResult run_glorious_i2_passive(const HidDeviceInfo& info, bool verbose = false);

// Razer PA 协议耳机：BlackShark V2 Pro 2023 (0555/0A49)、Barracuda Pro/2.4 (053A/053C)、Barracuda X 2022 (054E/0550/0552)
ProtocolQueryResult run_razer_pa_headset(const HidDeviceInfo& info, bool verbose = false);

} // namespace bl::engines_tier3
