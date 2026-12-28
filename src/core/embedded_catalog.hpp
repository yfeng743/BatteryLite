#pragma once

namespace bl {

// 内嵌主流外设社区协议库（69 条核心协议族与精确型号规则，覆盖数百款主流 2.4G 外设）：
// 拷到新电脑哪怕忘记拷贝 catalog\protocols.conf，BatteryLite-Setup.exe 依然拥有完整协议库；
// 若存在外置 catalog\protocols.conf，会自动与其合并（外置同 ID 规则优先生效）。
inline constexpr const char* kEmbeddedCatalogConf = R"CONF(
# ============================================================================
# BatteryLite 主流外设社区协议库 (catalog/protocols.conf)
# ============================================================================
# 支持的 20 套按需 2.4G HID 协议族引擎（由 BatteryLite-Setup 检测后按需写入 devices.conf）：
#   hidpp20 | razer | sony_pad | switch_pro | asus_rog | steelseries_mouse
#   steelseries_headset | corsair_headset | hyperx_headset | gamesir_24g
#   betop_24g | hid_query | hid_feature | mchose_v3 | mchose_legacy
#   bytech_mouse | bytech_8k | leadjoy_zhiwan | rawm | hid_std_batt
# ============================================================================

# -------------------- 1. RAWM / SADES 2.4G 鼠标 --------------------
[device]
id=rawm:1915:series
name=RAWM 2.4G 鼠标
kind=mouse
vid=1915
pid_min=2320
pid_max=2360
usage_page=FF00
usage=0001
engine=rawm

# -------------------- 2. ATK / VXE / VGN / CompX 生态无线鼠标 --------------------
[device]
id=atk:373b:ff02_u2
name=ATK 无线鼠标
kind=mouse
vid=373B
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04 00 00 00 00 00 00 00 00 00 00 00 00 00 00 49
match_offset=1
match_value=04
bat_offset=6
bat_max=100
chg_offset=7
chg_mask=01

[device]
id=atk:373b:ff02_u1
name=ATK 无线鼠标
kind=mouse
vid=373B
usage_page=FF02
usage=0001
engine=hid_query
tx_hex=08 04 00 00 00 00 00 00 00 00 00 00 00 00 00 00 49
match_offset=1
match_value=04
bat_offset=6
bat_max=100
chg_offset=7
chg_mask=01

[device]
id=compx:3554:ff02_u2
name=ATK / VXE / Pulsar 无线鼠标
kind=mouse
vid=3554
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04 00 00 00 00 00 00 00 00 00 00 00 00 00 00 49
match_offset=1
match_value=04
bat_offset=6
bat_max=100
chg_offset=7
chg_mask=01

[device]
id=compx:3554:ff02_u1
name=ATK / VXE / Pulsar 无线鼠标
kind=mouse
vid=3554
usage_page=FF02
usage=0001
engine=hid_query
tx_hex=08 04 00 00 00 00 00 00 00 00 00 00 00 00 00 00 49
match_offset=1
match_value=04
bat_offset=6
bat_max=100
chg_offset=7
chg_mask=01

[device]
id=vxe:3710:ff02_u2
name=VXE / VGN 无线鼠标
kind=mouse
vid=3710
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04 00 00 00 00 00 00 00 00 00 00 00 00 00 00 49
match_offset=1
match_value=04
bat_offset=6
bat_max=100
chg_offset=7
chg_mask=01

[device]
id=wlmouse:36a7:ff02
name=WLMouse 无线鼠标
kind=mouse
vid=36A7
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04 00 00 00 00 00 00 00 00 00 00 00 00 00 00 49
match_offset=1
match_value=04
bat_offset=6
bat_max=100
chg_offset=7
chg_mask=01

[device]
id=oem:25a7:compx_ff02
name=2.4G 无线鼠标 (CompX)
kind=mouse
vid=25A7
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04 00 00 00 00 00 00 00 00 00 00 00 00 00 00 49
match_offset=1
match_value=04
bat_offset=6
bat_max=100
chg_offset=7
chg_mask=01

[device]
id=oem:320f:compx_ff02
name=Ajazz / OEM 无线鼠标
kind=mouse
vid=320F
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04 00 00 00 00 00 00 00 00 00 00 00 00 00 00 49
match_offset=1
match_value=04
bat_offset=6
bat_max=100
chg_offset=7
chg_mask=01

# -------------------- 3. 迈从 MCHOSE 无线鼠标与键盘 --------------------
[device]
id=mchose:3837:a7_v3_pro
name=MCHOSE A7 V3 Pro
kind=mouse
vid=3837
pid=1018
usage_page=FF01
usage=0001
engine=mchose_v3

[device]
id=mchose:3837:a7_v3_ultra
name=MCHOSE A7 V3
kind=mouse
vid=3837
pid=1014
usage_page=FF01
usage=0001
engine=mchose_v3

[device]
id=mchose:3837:v3_generic
name=MCHOSE V3 无线鼠标
kind=mouse
vid=3837
usage_page=FF01
usage=0001
engine=mchose_v3

[device]
id=mchose:3837:legacy_4a
name=MCHOSE 无线外设
kind=keyboard
vid=3837
usage_page=FF00
engine=mchose_legacy

[device]
id=mchose:41e4:g7_max
name=MCHOSE G7 Max
kind=mouse
vid=41E4
pid=1001
usage_page=FF00
usage=0001
engine=bytech_mouse

[device]
id=mchose:41e4:g7_max_alt
name=MCHOSE G7 Max
kind=mouse
vid=41E4
pid=1003
usage_page=FF00
usage=0001
engine=bytech_mouse

[device]
id=mchose:41e4:g7_max_wired
name=MCHOSE G7 Max
kind=mouse
vid=41E4
pid=1204
usage_page=FF00
usage=0001
engine=bytech_mouse

[device]
id=bytech:372e:mouse_ff00
name=BY Tech 无线鼠标
kind=mouse
vid=372E
usage_page=FF00
usage=0001
engine=bytech_mouse

[device]
id=bytech:372e:kb_8k
name=北盈 8K 无线键盘 (AULA HERO 68)
kind=keyboard
vid=372E
pid=106C
usage_page=FF60
usage=0061
engine=bytech_8k

[device]
id=atk:373b:kb_8k_a87
name=ATK A87 Ultra (8K)
kind=keyboard
vid=373B
pid=1242
usage_page=FF60
usage=0061
engine=bytech_8k

[device]
id=atk:373b:kb_8k_a98
name=ATK A98 Ultra (8K)
kind=keyboard
vid=373B
pid=1244
usage_page=FF60
usage=0061
engine=bytech_8k

[device]
id=atk:373b:kb_8k_rs8
name=ATK RS8 Neo (8K)
kind=keyboard
vid=373B
pid=1255
usage_page=FF60
usage=0061
engine=bytech_8k

[device]
id=mchose:41e4:legacy_4a
name=MCHOSE 无线外设
kind=keyboard
vid=41E4
usage_page=FF00
engine=mchose_legacy

[device]
id=mchose:5253:legacy_4a
name=MCHOSE 无线外设
kind=mouse
vid=5253
usage_page=FF00
engine=mchose_legacy

# -------------------- 4. 罗技 Logitech HID++ 2.0（上百款全系） --------------------
[device]
id=logitech:046d:hidpp_ff00
name=Logitech 无线外设
kind=mouse
vid=046D
usage_page=FF00
engine=hidpp20

[device]
id=logitech:046d:hidpp_ff43
name=Logitech 无线外设
kind=mouse
vid=046D
usage_page=FF43
engine=hidpp20

# -------------------- 5. 雷蛇 Razer 无线鼠标/键盘（90B 协议） --------------------
[device]
id=razer:1532:mouse_0001
name=Razer 无线鼠标
kind=mouse
vid=1532
usage_page=0001
usage=0002
engine=razer

[device]
id=razer:1532:kb_0001
name=Razer 无线键盘
kind=keyboard
vid=1532
usage_page=0001
usage=0006
engine=razer

[device]
id=razer:1532:vendor_ff00
name=Razer 无线外设
kind=mouse
vid=1532
usage_page=FF00
engine=razer

# -------------------- 6. 华硕 ASUS ROG 无线键盘/鼠标 --------------------
[device]
id=asus:rog_falchion_24g
name=ROG FALCHION
kind=keyboard
vid=0B05
pid=193E
usage_page=FF00
usage=0001
engine=asus_rog

[device]
id=asus:rog_falchion_wired
name=ROG FALCHION
kind=keyboard
vid=0B05
pid=193C
usage_page=FF00
usage=0001
engine=asus_rog

[device]
id=asus:rog_omni
name=ROG Omni Receiver
kind=mouse
vid=0B05
pid=1ACE
usage_page=FF00
usage=0001
engine=asus_rog

[device]
id=asus:rog_azoth_24g
name=ROG AZOTH
kind=keyboard
vid=0B05
pid=1A85
usage_page=FF00
usage=0001
engine=asus_rog

[device]
id=asus:0b05:rog_kb_generic
name=ASUS ROG 无线键盘
kind=keyboard
vid=0B05
usage_page=FF00
usage=0001
engine=asus_rog

[device]
id=asus:0b05:rog_mouse_generic
name=ASUS ROG 无线鼠标
kind=mouse
vid=0B05
usage_page=FF00
usage=0001
engine=asus_rog

# -------------------- 7. 赛睿 SteelSeries 无线耳机与鼠标 --------------------
[device]
id=steelseries:1038:headset_ffc0
name=SteelSeries 无线耳机
kind=headset
vid=1038
usage_page=FFC0
engine=steelseries_headset

[device]
id=steelseries:1038:headset_ff43
name=SteelSeries 无线耳机
kind=headset
vid=1038
usage_page=FF43
engine=steelseries_headset

[device]
id=steelseries:1038:headset_ff00
name=SteelSeries 无线耳机
kind=headset
vid=1038
usage_page=FF00
engine=steelseries_headset

[device]
id=steelseries:1038:mouse_ffc0
name=SteelSeries 无线鼠标
kind=mouse
vid=1038
usage_page=FFC0
engine=steelseries_mouse

[device]
id=steelseries:1038:mouse_ff00
name=SteelSeries 无线鼠标
kind=mouse
vid=1038
usage_page=FF00
engine=steelseries_mouse

# -------------------- 8. 极度未知 HyperX 无线耳机 --------------------
[device]
id=hyperx:cloud_alpha_wireless
name=HyperX Cloud Alpha Wireless
kind=headset
vid=03F0
pid=098D
usage_page=FF90
engine=hyperx_headset

[device]
id=hyperx:cloud_ii_wireless_hp
name=HyperX Cloud II Wireless
kind=headset
vid=03F0
pid=018B
usage_page=FF13
engine=hyperx_headset

[device]
id=hyperx:cloud_ii_wireless_ks
name=HyperX Cloud II Wireless
kind=headset
vid=0951
pid=1718
usage_page=FF13
engine=hyperx_headset

[device]
id=hyperx:cloud_ii_core_wireless
name=HyperX Cloud II Core Wireless
kind=headset
vid=03F0
pid=0995
usage_page=FF13
usage=0001
engine=hyperx_headset

[device]
id=hyperx:cloud_ii_core_chg
name=HyperX Cloud II Core Wireless
kind=headset
vid=03F0
pid=0795
usage_page=FF13
usage=0001
engine=hyperx_headset

[device]
id=hyperx:cloud_ii_core_alt
name=HyperX Cloud II Core Wireless
kind=headset
vid=03F0
pid=069F
usage_page=FF13
usage=0001
engine=hyperx_headset

[device]
id=hyperx:cloud_ii_wireless_0696
name=HyperX Cloud II Wireless
kind=headset
vid=03F0
pid=0696
usage_page=FF90
engine=hyperx_headset

[device]
id=hyperx:cloud_iii_wireless
name=HyperX Cloud III Wireless
kind=headset
vid=03F0
pid=05B7
usage_page=FF13
usage=0001
engine=hyperx_headset

[device]
id=hyperx:cloud_iii_wireless_ff90
name=HyperX Cloud III Wireless
kind=headset
vid=03F0
pid=05B7
usage_page=FF90
engine=hyperx_headset

[device]
id=hyperx:cloud_iii_wireless_0c9d
name=HyperX Cloud III Wireless
kind=headset
vid=03F0
pid=0C9D
usage_page=FF13
usage=0001
engine=hyperx_headset

[device]
id=hyperx:cloud_iii_wireless_0fcc
name=HyperX Cloud III Wireless
kind=headset
vid=03F0
pid=0FCC
usage_page=FF13
usage=0001
engine=hyperx_headset

[device]
id=hyperx:03f0:generic
name=HyperX 无线耳机
kind=headset
vid=03F0
usage_page=FF90
engine=hyperx_headset

[device]
id=hyperx:03f0:generic_ff13
name=HyperX 无线耳机
kind=headset
vid=03F0
usage_page=FF13
engine=hyperx_headset

[device]
id=hyperx:0951:generic
name=HyperX 无线耳机
kind=headset
vid=0951
usage_page=FF13
engine=hyperx_headset

# -------------------- 9. 海盗船 Corsair 无线耳机 --------------------
[device]
id=corsair:1b1c:headset_ff00
name=Corsair 无线耳机
kind=headset
vid=1B1C
usage_page=FF00
engine=corsair_headset

[device]
id=corsair:1b1c:headset_ff42
name=Corsair 无线耳机
kind=headset
vid=1B1C
usage_page=FF42
engine=corsair_headset

[device]
id=corsair:1b1c:headset_ffc5
name=Corsair 无线耳机
kind=headset
vid=1B1C
usage_page=FFC5
engine=corsair_headset

# -------------------- 10. 北通 / 盖世小鸡 / PlayStation / Switch Pro 手柄 --------------------
[device]
id=betop:20bc:kp_00ff
name=北通 2.4G 手柄
kind=gamepad
vid=20BC
usage_page=00FF
usage=0003
engine=betop_24g

[device]
id=betop:20bc:kp_ff00
name=北通 2.4G 手柄
kind=gamepad
vid=20BC
usage_page=FF00
usage=0003
engine=betop_24g

[device]
id=betop:20bc:generic_00ff
name=北通 2.4G 手柄
kind=gamepad
vid=20BC
usage_page=00FF
engine=betop_24g

[device]
id=betop:20bc:generic_ff00
name=北通 2.4G 手柄
kind=gamepad
vid=20BC
usage_page=FF00
engine=betop_24g

[device]
id=gamesir:3537:ff00
name=GameSir 2.4G 手柄
kind=gamepad
vid=3537
usage_page=FF00
engine=gamesir_24g

[device]
id=gamesir:3537:ff01
name=GameSir 2.4G 手柄
kind=gamepad
vid=3537
usage_page=FF01
engine=gamesir_24g

[device]
id=sony:dualsense
name=DualSense 手柄
kind=gamepad
vid=054C
pid=0CE6
usage_page=0001
usage=0005
engine=sony_pad

[device]
id=sony:dualsense_edge
name=DualSense Edge 手柄
kind=gamepad
vid=054C
pid=0DF2
usage_page=0001
usage=0005
engine=sony_pad

[device]
id=sony:ds4_v2
name=DualShock 4 / DS4 手柄
kind=gamepad
vid=054C
pid=09CC
usage_page=0001
usage=0005
engine=sony_pad

[device]
id=sony:ds4_v1
name=DualShock 4 手柄
kind=gamepad
vid=054C
pid=05C4
usage_page=0001
usage=0005
engine=sony_pad

[device]
id=nintendo:switch_pro
name=Switch Pro 手柄
kind=gamepad
vid=057E
pid=2009
usage_page=0001
usage=0005
engine=switch_pro

[device]
id=leadjoy:4131:xeno_pro
name=LeadJoy 天剑 Pro / Xeno Pro
kind=gamepad
vid=4131
pid=830A
usage_page=FF80
usage=0001
engine=leadjoy_zhiwan

# -------------------- 11. 通用 CompX 公模无线鼠标安全探针 --------------------
[device]
id=compx:generic:ff02
name=CompX 2.4G 无线鼠标
kind=mouse
vid=0000
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04 00 00 00 00 00 00 00 00 00 00 00 00 00 00 49
match_offset=1
match_value=04
bat_offset=6
bat_max=100
chg_offset=7
chg_mask=01
)CONF";

} // namespace bl
