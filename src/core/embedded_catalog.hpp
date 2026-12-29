#pragma once

namespace bl {

// 内嵌主流外设社区协议库（224 条高可信协议族与精确型号规则，覆盖数百款主流 2.4G 外设）：
// 拷到新电脑哪怕忘记拷贝 catalog\protocols.conf，BatteryLite-Setup.exe 依然拥有完整协议库；
// 若存在外置 catalog\protocols.conf（或点击「↓ 规则库」热更新后），会自动与其合并（外置同 ID 规则优先）。
inline constexpr const char* kEmbeddedCatalogConf = R"CONF(
# ============================================================================
# BatteryLite 主流外设社区协议库 (catalog/protocols.conf)
# ============================================================================
# 支持 23 套按需 2.4G HID 协议族引擎（由 BatteryLite-Setup 匹配后按需写入 devices.conf）：
#   hidpp20 | razer | razer_headset | steelseries_headset | steelseries_mouse
#   hyperx_headset | corsair_headset | asus_rog | sony_pad | sony_inzone
#   switch_pro | hid_query | hid_feature | mchose_v3 | mchose_legacy
#   bytech_mouse | bytech_8k | rawm | rapoo_24g | gamesir_24g | betop_24g
#   leadjoy_zhiwan | hid_std_batt
# 提示：可通过 BatteryLite-Setup 右上角「↓ 规则库」一键热更新本文件，无需重装主程序。
# ============================================================================

# -------------------- 1. 罗技 Logitech（HID++ 2.0 鼠键 + G 系列无线耳机） --------------------
[device]
id=logitech:astro_a50_gen5
name=Logitech Astro A50 Gen 5
kind=headset
vid=046D
pid=0B1C
usage_page=FF32
engine=hid_query
tx_hex=02 0C 03 00 06 0C
match_offset=0
match_hex=02 0C ?? ?? 06
bat_offset=6
chg_offset=8
chg_mask=FF

[device]
id=logitech:astro_a50_gen4
name=Astro A50 Gen 4
kind=headset
vid=9886
pid=002C
usage_page=FF32
usage=0074
engine=hid_query
tx_hex=02 7C 00
match_offset=0
match_hex=02 02
bat_offset=3
bat_mask=7F
chg_offset=3
chg_mask=80

[device]
id=logitech:gpro_x2_centurion
name=Logitech G PRO X 2 LIGHTSPEED
kind=headset
vid=046D
pid=0AF7
usage_page=FFA0
usage=0001
engine=hid_query
tx_hex=51 08 00 03 1A 00 03 00 04 0A
match_offset=0
match_hex=51 0B ?? ?? ?? ?? ?? ?? 04
bat_offset=10
bat_min=1
bat_max=100
chg_offset=12
chg_mask=FF
chg_value=02

[device]
id=logitech:g325_wireless
name=Logitech G325 Wireless
kind=headset
vid=046D
pid=0B21
usage_page=FFA0
usage=0001
engine=hid_query
tx_hex=50 23 0B 00 03 1A 00 03 00 07 0A
match_offset=0
match_hex=50 23
bat_offset=12
bat_min=1
bat_max=100
chg_offset=13
chg_mask=FF
chg_value=02

[device]
id=logitech:centurion_g522
name=Logitech G522 LIGHTSPEED
kind=headset
vid=046D
pid=0B18
usage_page=FFA0
usage=0001
engine=hid_query
tx_hex=50 23 05 00 00 01 00 03
match_offset=0
match_hex=50 23 ?? 00
bat_offset=4
bat_min=1
bat_max=100

[device]
id=logitech:centurion_gprox3
name=Logitech G PRO X 3 LIGHTSPEED
kind=headset
vid=046D
pid=0B45
usage_page=FFA0
usage=0001
engine=hid_query
tx_hex=50 23 05 00 00 01 00 03
match_offset=0
match_hex=50 23 ?? 00
bat_offset=4
bat_min=1
bat_max=100

[device]
id=logitech:centurion_astro_a20x
name=Logitech ASTRO A20 X
kind=headset
vid=046D
pid=0B35
usage_page=FFA0
usage=0001
engine=hid_query
tx_hex=50 23 05 00 00 01 00 03
match_offset=0
match_hex=50 23 ?? 00
bat_offset=4
bat_min=1
bat_max=100

[device]
id=logitech:gpro_x_wireless
name=Logitech G PRO X Wireless
kind=headset
vid=046D
pid=0ABA
usage_page=FF43
usage=0202
engine=hidpp20

[device]
id=logitech:gpro_x2_wireless
name=Logitech G PRO X 2 Wireless
kind=headset
vid=046D
pid_min=0AFB
pid_max=0AFC
usage_page=FF43
usage=0202
engine=hidpp20

[device]
id=logitech:gpro_wireless
name=Logitech G PRO Wireless
kind=headset
vid=046D
pid_min=0AA7
pid_max=0AAA
usage_page=FF43
usage=0202
engine=hidpp20

[device]
id=logitech:g733_0ab5
name=Logitech G733 Wireless
kind=headset
vid=046D
pid=0AB5
usage_page=FF43
usage=0202
engine=hidpp20

[device]
id=logitech:g733_0afe
name=Logitech G733 Wireless
kind=headset
vid=046D
pid=0AFE
usage_page=FF43
usage=0202
engine=hidpp20

[device]
id=logitech:g733_0b1f
name=Logitech G733 Wireless
kind=headset
vid=046D
pid=0B1F
usage_page=FF43
usage=0202
engine=hidpp20

[device]
id=logitech:g535_ff43
name=Logitech G535 Wireless
kind=headset
vid=046D
pid=0AC4
usage_page=FF43
usage=0202
engine=hidpp20

[device]
id=logitech:g533_wireless
name=Logitech G533 Wireless
kind=headset
vid=046D
pid=0A66
usage_page=FF43
usage=0202
engine=hidpp20

[device]
id=logitech:g633_g933
name=Logitech G633 / G933 Wireless
kind=headset
vid=046D
pid_min=0A5B
pid_max=0A5C
usage_page=FF43
usage=0202
engine=hidpp20

[device]
id=logitech:g935_wireless
name=Logitech G935 Wireless
kind=headset
vid=046D
pid_min=0A87
pid_max=0A89
usage_page=FF43
usage=0202
engine=hidpp20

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

# -------------------- 2. 雷蛇 Razer（无线鼠键 + BlackShark / Kraken / Barracuda / Nari 耳机） --------------------
[device]
id=razer:blackshark_v3
name=Razer BlackShark V3 Wireless
kind=headset
vid=1532
pid_min=0576
pid_max=057A
usage_page=FF14
usage=0001
engine=razer_headset

[device]
id=razer:blackshark_v3_ps
name=Razer BlackShark V3 PS
kind=headset
vid=1532
pid=101E
usage_page=FF14
usage=0001
engine=razer_headset

[device]
id=razer:blackshark_v3x
name=Razer BlackShark V3 X HyperSpeed
kind=headset
vid=1532
pid_min=057C
pid_max=057D
usage_page=FF82
usage=0001
engine=razer_headset

[device]
id=razer:blackshark_v2_hs_kraken_v4
name=Razer BlackShark V2 HS / Kraken V4
kind=headset
vid=1532
pid_min=0565
pid_max=056E
usage_page=FF14
usage=0001
engine=razer_headset

[device]
id=razer:barracuda_x_chroma
name=Razer Barracuda X Chroma
kind=headset
vid=1532
pid=0574
usage_page=FF14
usage=0001
engine=razer_headset

[device]
id=razer:blackshark_v2_pro_2020
name=Razer BlackShark V2 Pro (2020)
kind=headset
vid=1532
pid=0528
usage_page=FF00
usage=0001
engine=razer_headset

[device]
id=razer:nari_wireless
name=Razer Nari Wireless
kind=headset
vid=1532
pid=051C
usage_page=FF00
usage=0001
engine=razer_headset

[device]
id=razer:nari_essential
name=Razer Nari Essential
kind=headset
vid=1532
pid=051E
usage_page=FF00
usage=0001
engine=razer_headset

[device]
id=razer:barracuda_x_2021
name=Razer Barracuda X (2021)
kind=headset
vid=1532
pid=0536
usage_page=FF00
usage=0001
engine=razer_headset

[device]
id=razer:1532:headset_ff14
name=Razer 无线耳机
kind=headset
vid=1532
usage_page=FF14
engine=razer_headset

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

# -------------------- 3. 赛睿 SteelSeries（Arctis / Nova 全系耳机 + Aerox / Rival / Prime 鼠标） --------------------
[device]
id=steelseries:arctis_nova_3p_5
name=SteelSeries Arctis Nova 3P / 5
kind=headset
vid=1038
pid_min=2232
pid_max=226D
usage_page=FFC0
usage=0001
engine=steelseries_headset

[device]
id=steelseries:arctis_nova_7
name=SteelSeries Arctis Nova 7
kind=headset
vid=1038
pid_min=2202
pid_max=22AD
usage_page=FFC0
usage=0001
engine=steelseries_headset

[device]
id=steelseries:arctis_nova_pro_12e0
name=SteelSeries Arctis Nova Pro Wireless
kind=headset
vid=1038
pid_min=12E0
pid_max=12E5
usage_page=FFC0
usage=0001
engine=steelseries_headset

[device]
id=steelseries:arctis_9
name=SteelSeries Arctis 9 Wireless
kind=headset
vid=1038
pid_min=12C2
pid_max=12C4
usage_page=FF43
engine=steelseries_headset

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

# -------------------- 4. 极度未知 HyperX（Cloud II Core / III / III S / II / Alpha / Flight / Stinger 2） --------------------
[device]
id=hyperx:cloud_alpha_wireless
name=HyperX Cloud Alpha Wireless
kind=headset
vid=03F0
pid=098D
usage_page=FF90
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
id=hyperx:cloud_iii_s_02cc
name=HyperX Cloud III S Wireless
kind=headset
vid=03F0
pid=02CC
usage_page=01C0
usage=0001
engine=hyperx_headset

[device]
id=hyperx:cloud_iii_s_06be
name=HyperX Cloud III S Wireless
kind=headset
vid=03F0
pid=06BE
usage_page=01C0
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
id=hyperx:cloud_ii_wireless_hp
name=HyperX Cloud II Wireless
kind=headset
vid=03F0
pid=018B
usage_page=FF90
engine=hyperx_headset

[device]
id=hyperx:cloud_ii_wireless_hp_ff13
name=HyperX Cloud II Wireless
kind=headset
vid=03F0
pid=018B
usage_page=FF13
engine=hyperx_headset

[device]
id=hyperx:cloud_stinger_2
name=HyperX Cloud Stinger 2 Wireless
kind=headset
vid=03F0
pid=0D93
usage_page=FF90
engine=hyperx_headset

[device]
id=hyperx:cloud_flight_2
name=HyperX Cloud Flight 2 Wireless
kind=headset
vid=03F0
pid=0AC1
usage_page=FF90
usage=FF00
engine=hid_query
tx_hex=50 02
match_offset=0
match_hex=51 02
bat_offset=2
chg_offset=3
chg_mask=FF
chg_value=01

[device]
id=hyperx:cloud_flight_hp
name=HyperX Cloud Flight Wireless
kind=headset
vid=03F0
pid=0E90
usage_page=FF90
engine=hyperx_headset

[device]
id=hyperx:cloud_flight_ks
name=HyperX Cloud Flight Wireless
kind=headset
vid=0951
pid_min=16C4
pid_max=1749
usage_page=FF90
engine=hyperx_headset

[device]
id=hyperx:cloud_ii_wireless_ks
name=HyperX Cloud II / Flight S Wireless
kind=headset
vid=0951
pid=1718
usage_page=FF13
engine=hyperx_headset

[device]
id=hyperx:cloud_flight_s
name=HyperX Cloud Flight S Wireless
kind=headset
vid=0951
pid_min=16EA
pid_max=16EB
usage_page=FF13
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

# -------------------- 5. 海盗船 Corsair（VOID / v2 / HS70 / HS80 / Virtuoso + Slipstream 鼠键） --------------------
[device]
id=corsair:k65_plus_wireless
name=Corsair K65 PLUS Wireless
kind=keyboard
vid=1B1C
pid=2B07
usage_page=FF42
usage=0001
engine=corsair_headset

[device]
id=corsair:1b1c:headset_ff42
name=Corsair 无线外设 (Slipstream / Bragi)
kind=headset
vid=1B1C
usage_page=FF42
usage=0001
engine=corsair_headset

[device]
id=corsair:1b1c:headset_ffc5
name=Corsair 无线耳机 (VOID / HS70)
kind=headset
vid=1B1C
usage_page=FFC5
engine=corsair_headset

[device]
id=corsair:1b1c:headset_ff00
name=Corsair 无线耳机
kind=headset
vid=1B1C
usage_page=FF00
engine=corsair_headset

# -------------------- 6. 华硕 ASUS ROG（无线耳机 / 键盘 / 鼠标 / Omni Receiver） --------------------
[device]
id=asus:rog_pelta_1b84
name=ROG Pelta / Delta II Wireless
kind=headset
vid=0B05
pid_min=1B82
pid_max=1B84
usage_page=FF00
usage=0001
engine=hid_query
tx_hex=CC 12 07
match_offset=0
match_hex=CC 12 07 00 00
bat_offset=6
bat_min=1
bat_max=100
tx2_hex=CC 12 08
match2_offset=0
match2_hex=CC 12 08 00 00
chg_offset=5
chg_mask=FF
chg_value=01
delay_ms=60

[device]
id=asus:rog_delta2_1afa
name=ROG Delta II Wireless
kind=headset
vid=0B05
pid=1AFA
usage_page=FF00
usage=0001
engine=hid_query
tx_hex=CC 12 07
match_offset=0
match_hex=CC 12 07 00 00
bat_offset=6
bat_min=1
bat_max=100
tx2_hex=CC 12 08
match2_offset=0
match2_hex=CC 12 08 00 00
chg_offset=5
chg_mask=FF
chg_value=01
delay_ms=60

[device]
id=asus:rog_delta2_1d41
name=ROG Delta II Wireless
kind=headset
vid=0B05
pid=1D41
usage_page=FF00
usage=0001
engine=hid_query
tx_hex=CC 12 07
match_offset=0
match_hex=CC 12 07 00 00
bat_offset=6
bat_min=1
bat_max=100
tx2_hex=CC 12 08
match2_offset=0
match2_hex=CC 12 08 00 00
chg_offset=5
chg_mask=FF
chg_value=01
delay_ms=60

[device]
id=asus:rog_pelta_1e6b
name=ROG Pelta Wireless
kind=headset
vid=0B05
pid=1E6B
usage_page=FF00
usage=0001
engine=hid_query
tx_hex=CC 12 07
match_offset=0
match_hex=CC 12 07 00 00
bat_offset=6
bat_min=1
bat_max=100
tx2_hex=CC 12 08
match2_offset=0
match2_hex=CC 12 08 00 00
chg_offset=5
chg_mask=FF
chg_value=01
delay_ms=60

[device]
id=asus:rog_cetra_1ad3
name=ROG Cetra True Wireless SpeedNova
kind=headset
vid=0B05
pid=1AD3
usage_page=FF00
usage=0001
engine=hid_query
tx_hex=CC 12 07
match_offset=0
match_hex=CC 12 07
bat_offset=6
bat_min=1
bat_max=100
tx2_hex=CC 12 08
match2_offset=0
match2_hex=CC 12 08
chg_offset=5
chg_mask=03
delay_ms=60

[device]
id=asus:rog_cetra_1cac
name=ROG Cetra True Wireless SpeedNova
kind=headset
vid=0B05
pid=1CAC
usage_page=FF00
usage=0001
engine=hid_query
tx_hex=CC 12 07
match_offset=0
match_hex=CC 12 07
bat_offset=6
bat_min=1
bat_max=100
tx2_hex=CC 12 08
match2_offset=0
match2_hex=CC 12 08
chg_offset=5
chg_mask=03
delay_ms=60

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
id=asus:rog_falchion_rx_lp
name=ROG Falchion RX LP
kind=keyboard
vid=0B05
pid=1B04
usage_page=FF00
usage=0001
engine=asus_rog

[device]
id=asus:rog_azoth_24g
name=ROG AZOTH
kind=keyboard
vid=0B05
pid_min=1A83
pid_max=1A85
usage_page=FF00
usage=0001
engine=asus_rog

[device]
id=asus:rog_azoth_x
name=ROG AZOTH X
kind=keyboard
vid=0B05
pid_min=1C24
pid_max=1C25
usage_page=FF00
usage=0001
engine=asus_rog

[device]
id=asus:rog_scope_ii_96
name=ROG Strix Scope II 96 Wireless
kind=keyboard
vid=0B05
pid=1AAE
usage_page=FF00
usage=0001
engine=asus_rog

[device]
id=asus:rog_claymore_ii
name=ROG Claymore II
kind=keyboard
vid=0B05
pid=196B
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

# -------------------- 7. 索尼 Sony（DualSense / DualShock 4 + INZONE 无线耳机/耳塞） --------------------
[device]
id=sony:inzone_h5
name=Sony INZONE H5
kind=headset
vid=054C
pid=0EBF
usage_page=FF04
engine=sony_inzone

[device]
id=sony:inzone_h9_ii
name=Sony INZONE H9 II
kind=headset
vid=054C
pid=0FA8
usage_page=FF04
engine=sony_inzone

[device]
id=sony:inzone_buds
name=Sony INZONE Buds
kind=headset
vid=054C
pid=0EC2
usage_page=FF04
usage=0001
engine=sony_inzone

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

# -------------------- 8. 任天堂 Nintendo（Switch Pro 及 Switch 模式 2.4G 手柄） --------------------
[device]
id=nintendo:switch_pro
name=Switch Pro 手柄
kind=gamepad
vid=057E
pid=2009
usage_page=0001
usage=0005
engine=switch_pro

# -------------------- 9. CHERRY / XTRFY 樱桃 --------------------
[device]
id=cherry:xtrfy_m64_wireless
name=CHERRY XTRFY M64 Wireless
kind=mouse
vid=046A
pid_min=0330
pid_max=0332
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
chg_offset=7
chg_mask=01

[device]
id=cherry:mx_30s_wireless
name=CHERRY MX 3.0S Wireless
kind=keyboard
vid=046A
pid_min=00E3
pid_max=00EA
usage_page=FF1C
usage=0092
engine=hid_query
tx_hex=04 72 00 1A 03 00 00 55
match_offset=0
match_hex=04 ?? ?? 1A
bat_offset=8
chg_offset=9
chg_mask=FF
chg_value=01

# -------------------- 10. ZOWIE / VAXEE / LAMZU / Pulsar / WLMouse / G-Wolves / Ninjutso / Incott / Keychron --------------------
[device]
id=zowie:04a5:ec_cw
name=ZOWIE EC-CW 无线鼠标
kind=mouse
vid=04A5
pid_min=8005
pid_max=8006
usage_page=FF00
engine=hid_query
tx_hex=00 A5 03
bat_offset=2
bat_min=1
bat_max=100

[device]
id=vaxee:3057:mouse
name=VAXEE / ZYGEN 无线鼠标
kind=mouse
vid=3057
usage_page=FF05
usage=0001
engine=hid_query
tx_hex=0E A5 0B 01 01
match_offset=2
match_value=0B
bat_offset=5
bat_max=20

[device]
id=lamzu:373e:maya_x
name=LAMZU Maya X 无线鼠标
kind=mouse
vid=373E
usage_page=FFFF
engine=hid_feature
feature_report_id=0
tx_hex=00 00 00 02 02 00 83
match_offset=1
match_hex=A1 ?? ?? 02 ?? 83
bat_offset=8
bat_min=1
bat_max=100
chg_offset=7
chg_mask=FF
delay_ms=100

[device]
id=lamzu:37b0:maya_inca
name=LAMZU Maya X / Inca 无线鼠标
kind=mouse
vid=37B0
usage_page=FFFF
engine=hid_feature
feature_report_id=0
tx_hex=00 00 00 02 02 00 83
match_offset=1
match_hex=A1 ?? ?? 02 ?? 83
bat_offset=8
bat_min=1
bat_max=100
chg_offset=7
chg_mask=FF
delay_ms=100

[device]
id=pulsar:3710:b4_dongle
name=Pulsar PRO Dongle 无线鼠标
kind=mouse
vid=3710
pid=5405
usage_page=0001
engine=hid_query
tx_hex=00 B4
match_offset=0
match_hex=B4 ?? ?? ?? ?? 40
bat_offset=1
bat_min=1
bat_max=100
chg_offset=6
chg_mask=FF

[device]
id=pulsar:3710:b4_zywoo
name=Pulsar ZYWOO The Chosen X
kind=mouse
vid=3710
pid=7401
usage_page=0001
engine=hid_query
tx_hex=00 B4
match_offset=0
match_hex=B4 ?? ?? ?? ?? 40
bat_offset=1
bat_min=1
bat_max=100
chg_offset=6
chg_mask=FF

[device]
id=pulsar:3710:ff02_u2
name=Pulsar / VXE / VGN 无线鼠标
kind=mouse
vid=3710
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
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
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
chg_offset=7
chg_mask=01

[device]
id=gwolves:33e4:8k_rx
name=G-Wolves 8K Wireless
kind=mouse
vid=33E4
pid=3854
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
chg_offset=7
chg_mask=01

[device]
id=endgame:xm2we
name=Endgame Gear XM2we
kind=mouse
vid=3367
pid=1961
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
chg_offset=7
chg_mask=01

[device]
id=hator:quasar_3_pro
name=HATOR Quasar 3 PRO
kind=mouse
vid=379A
pid=3328
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
chg_offset=7
chg_mask=01

[device]
id=irocks:m31r
name=iRocks M31R Wireless
kind=mouse
vid=14A5
pid_min=C009
pid_max=C010
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
chg_offset=7
chg_mask=01

[device]
id=wlmouse:36a7:beast_x_83
name=WLMouse Beast X 无线鼠标
kind=mouse
vid=36A7
usage_page=FFFF
usage=0002
engine=hid_feature
feature_report_id=0
tx_hex=00 00 00 02 02 00 83
match_offset=1
match_hex=A1 ?? ?? 02 ?? 83
bat_offset=8
bat_min=1
bat_max=100
chg_offset=7
chg_mask=FF
delay_ms=100

[device]
id=gwolves:33e4:feature_83
name=G-Wolves 无线鼠标
kind=mouse
vid=33E4
usage_page=FFFF
usage=0002
engine=hid_feature
feature_report_id=0
tx_hex=00 00 00 02 02 00 83
match_offset=1
match_hex=A1 ?? ?? 02 ?? 83
bat_offset=8
bat_min=1
bat_max=100
chg_offset=7
chg_mask=FF
delay_ms=100

[device]
id=ninjutso:1915:sora_v2
name=Ninjutso Sora V2 无线鼠标
kind=mouse
vid=1915
pid_min=AE11
pid_max=AE8C
usage_page=FFA0
usage=0001
engine=hid_feature
feature_report_id=5
tx_hex=05 15 00 00 01
match_offset=0
match_hex=05
bat_offset=9
bat_min=1
bat_max=100
chg_offset=10
chg_mask=FF
delay_ms=50

[device]
id=incott:093a:g23_522c
name=Incott G23 / G24 / Zero 鼠标
kind=mouse
vid=093A
pid=522C
usage_page=FF05
usage=0001
engine=hid_feature
feature_report_id=9
tx_hex=09
bat_offset=4
bat_min=1
bat_max=100
delay_ms=40

[device]
id=incott:093a:g23_622c
name=Incott G23 / G24 / Zero 鼠标
kind=mouse
vid=093A
pid=622C
usage_page=FF05
usage=0001
engine=hid_feature
feature_report_id=9
tx_hex=09
bat_offset=4
bat_min=1
bat_max=100
delay_ms=40

[device]
id=keychron:link_mouse
name=Keychron M1–M7 无线鼠标
kind=mouse
vid=3434
pid_min=D030
pid_max=D044
usage_page=008C
usage=0001
engine=hid_feature
feature_report_id=81
tx_hex=51 06 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
match_offset=0
match_hex=51 06
bat_offset=11
chg_offset=12
chg_mask=03
delay_ms=160
read_retries=4

[device]
id=keychron:m4_mouse
name=Keychron M4 无线鼠标
kind=mouse
vid=3434
pid_min=D043
pid_max=D053
usage_page=FF00
engine=hid_query
tx_hex=00 01 00 81 01 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 1E
match_offset=0
match_hex=01 ?? ?? 01 ?? ?? 34 34
bat_offset=11
bat_min=1
bat_max=100
chg_offset=10
chg_mask=FF

[device]
id=keychron:8k_d028
name=Keychron 8K 无线鼠标
kind=mouse
vid=3434
pid=D028
usage_page=FF00
engine=hid_query
tx_hex=00 41 00 81 01 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 DE
match_offset=0
match_hex=41 ?? ?? 01
bat_offset=11
bat_min=1
bat_max=100
chg_offset=10
chg_mask=FF
chg_value=01

[device]
id=keychron:8k_d038
name=Keychron 8K 无线鼠标
kind=mouse
vid=3434
pid=D038
usage_page=FF00
engine=hid_query
tx_hex=00 41 00 81 01 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 DE
match_offset=0
match_hex=41 ?? ?? 01
bat_offset=11
bat_min=1
bat_max=100
chg_offset=10
chg_mask=FF
chg_value=01

# -------------------- 11. ATK / VXE / VGN / Scyrox（CompX / 星闪 / KC2 / 8K 键盘 / 耳机） --------------------
[device]
id=atk:10d6:n9v2_headset
name=ATK N9V2 / 迈从 V9 无线耳机
kind=headset
vid=10D6
usage_page=FF90
usage=0001
engine=hid_query
tx_hex=55 65 01
match_offset=0
match_hex=55 65
bat_offset=2
online_offset=3
chg_offset=3
chg_mask=FF
chg_value=03

[device]
id=vgn:372e:zhouting_pro
name=VGN 周听 Pro / OMNISOUND 耳机
kind=headset
vid=372E
pid=10BB
usage_page=000C
usage=0001
engine=hid_query
tx_hex=55 65 01
match_offset=0
match_hex=55 65
bat_offset=2
bat_min=1
bat_max=100

[device]
id=vgn:391d:f1_kc2
name=VGN 蜻蜓 F1 V5 Turbo+ 鼠标
kind=mouse
vid=391D
usage_page=FFC1
usage=0001
engine=hid_query
tx_hex=B3 06
match_offset=0
match_hex=B4 06
bat_offset=20
bat_mask=7F
bat_min=1
bat_max=100
chg_offset=20
chg_mask=80

[device]
id=vgn:391d:ryms_mouse
name=VGN ryMs 2.4G 鼠标
kind=mouse
vid=391D
usage_page=FFFF
usage=0002
engine=hid_feature
feature_report_id=0
tx_hex=00 F7 00 00 00 00 00 00 08
match_offset=0
match_hex=00 00
online_offset=5
online_value=00
bat_offset=3
bat_min=1
bat_max=100
delay_ms=40

[device]
id=scyrox:395a:v12m_ultra
name=Scyrox V12M Ultra 鼠标
kind=mouse
vid=395A
pid=000A
usage_page=FF00
usage=0002
engine=hid_query
tx_hex=08 2E 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 36
match_offset=0
match_hex=08 0E
bat_offset=4
bat_min=1
bat_max=100
chg_offset=5
chg_mask=FF
chg_value=01

[device]
id=scyrox:395a:v12l_v8s
name=Scyrox V12L / V8s 鼠标
kind=mouse
vid=395A
pid_min=0004
pid_max=000E
usage_page=FF00
usage=0002
engine=hid_query
tx_hex=08 2E 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 36
match_offset=0
match_hex=08 2E ?? ?? ?? ?? 01
bat_offset=4
bat_min=1
bat_max=100
chg_offset=5
chg_mask=FF
chg_value=01

[device]
id=atk:neptune_n9_v2_ultra
name=ATK Neptune N9 V2 Ultra
kind=headset
vid=373B
pid=12D6
usage_page=FF90
usage=0001
engine=hid_query
tx_hex=55 65 01
match_offset=0
match_hex=55 65
bat_offset=2
online_offset=3
chg_offset=3
chg_mask=FF
chg_value=03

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
id=atk:nearlink_8k_108c
name=ATK X1 NearLink (8K)
kind=mouse
vid=373B
pid=108C
usage_page=FFB2
engine=hid_query
tx_hex=05 01 00 1A
match_offset=1
match_hex=01 00
bat_offset=8
chg_offset=9
chg_mask=FF

[device]
id=atk:nearlink_series
name=ATK NearLink 无线鼠标
kind=mouse
vid=373B
pid_min=108B
pid_max=11B5
usage_page=FFB2
engine=hid_query
tx_hex=04 01 00 1A
match_offset=1
match_hex=01 00
bat_offset=8
chg_offset=9
chg_mask=FF

[device]
id=atk:hechi_a9_pro_max
name=ATK A9 PRO MAX
kind=mouse
vid=373B
pid_min=1147
pid_max=1196
usage_page=FFA0
usage=0002
engine=hid_query
tx_hex=0B 13 00
match_offset=0
match_hex=0B 13
bat_offset=18
chg_offset=17
chg_mask=FF
chg_value=01

[device]
id=atk:duckbill_elite
name=ATK Duckbill ELITE
kind=mouse
vid=373B
pid_min=1282
pid_max=1283
usage_page=FF02
usage=0002
engine=hid_feature
feature_report_id=2
tx_hex=02 0E 81 01
match_offset=0
match_hex=02 ?? ?? 01
bat_offset=5
chg_offset=6
chg_mask=FF
chg_value=01
delay_ms=25

[device]
id=atk:373b:ff02_u2
name=ATK 无线鼠标
kind=mouse
vid=373B
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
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
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
chg_offset=7
chg_mask=01

[device]
id=vgn:kb_beiying_n75_v108
name=VGN N75 V2 / V108 无线键盘
kind=keyboard
vid=391D
pid_min=2A01
pid_max=2A02
usage_page=FF02
usage=0002
engine=mchose_legacy

[device]
id=vgn:kb_beiying_258a
name=VGN V87 V2 / V98pro V3 无线键盘
kind=keyboard
vid=258A
pid_min=024F
pid_max=027F
usage_page=FF02
usage=0002
engine=mchose_legacy

[device]
id=vgn:ldms_extreme
name=VGN 蜻蜓 F1 V2 / 猎鹰 3 Extreme
kind=mouse
vid=391D
pid_min=101B
pid_max=1A2A
usage_page=FFA0
usage=0002
engine=hid_query
tx_hex=A0 02 25
match_offset=0
match_hex=A0 02 25
bat_offset=3

[device]
id=vgn:391d:compx_ff02
name=VGN 蜻蜓 3 / CompX 无线鼠标
kind=mouse
vid=391D
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
chg_offset=7
chg_mask=01

# -------------------- 12. 迈从 MCHOSE（V3 鼠标 + G7 Max + 键盘 + X9 / V9 / R9 耳机） --------------------
[device]
id=mchose:x9_headset
name=MCHOSE X9 Wireless
kind=headset
vid=3837
pid=6045
usage_page=FF90
usage=0001
engine=hid_query
tx_hex=55 65 01
match_offset=0
match_hex=55 65
bat_offset=2
online_offset=3
chg_offset=3
chg_mask=FF
chg_value=03

[device]
id=mchose:v9_turbo_headset
name=MCHOSE V9 Turbo
kind=headset
vid=3837
pid=600D
usage_page=FF90
usage=0001
engine=hid_query
tx_hex=55 65 01
match_offset=0
match_hex=55 65
bat_offset=2
online_offset=3
chg_offset=3
chg_mask=FF
chg_value=03

[device]
id=mchose:v9_pro_cmedia
name=MCHOSE V9 / G9 / S9 PRO
kind=headset
vid=291D
pid=385D
usage_page=FF90
product_contains=PRO
engine=hid_query
tx_hex=55 65 01
match_offset=0
match_hex=55 65
bat_offset=2
chg_offset=3
chg_mask=FF
chg_value=03

[device]
id=mchose:v9_pro_2_r9
name=MCHOSE V9 Pro 2 / R9
kind=headset
vid=3837
pid_min=6011
pid_max=6013
usage_page=FF07
usage=0222
engine=hid_query
tx_hex=55 AA 01 00 01 00 01 0B 00
match_offset=0
match_hex=55 AA 01 ?? ?? 00 01 0B
online_offset=8
bat_offset=9
bat_mask=7F
chg_offset=9
chg_mask=80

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
name=MCHOSE V3 系列无线鼠标
kind=mouse
vid=3837
usage_page=FF01
usage=0001
engine=mchose_v3

[device]
id=mchose:3837:v3_ff0b
name=MCHOSE V3 系列无线鼠标
kind=mouse
vid=3837
usage_page=FF0B
engine=mchose_v3

[device]
id=mchose:3837:g87_v2_1k
name=MCHOSE G87 V2 (1K)
kind=keyboard
vid=3837
pid=201B
usage_page=FF02
usage=0002
engine=mchose_legacy

[device]
id=mchose:3837:kb_3033
name=MCHOSE G75/G87 V2 / K87S / K99 V3
kind=keyboard
vid=3837
pid=3033
usage_page=0001
engine=hid_query
tx_hex=00 55 05 00 38 38 00 00 00
match_offset=0
match_hex=AA 05 ?? ?? ?? 00 00
bat_offset=40
bat_mask=7F
chg_offset=40
chg_mask=80

[device]
id=mchose:3837:kb_k87_v3
name=MCHOSE K87 V3 / G87 V3
kind=keyboard
vid=3837
pid=1015
usage_page=FF80
usage=0001
engine=hid_query
tx_hex=4D 01 03 00 04 09 00 01 0F
match_offset=0
match_hex=4D 01 03 02 04 09
bat_offset=9
chg_offset=8
chg_mask=FF
chg_value=01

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
id=mchose:a8a5:g7
name=MCHOSE G7 无线鼠标
kind=mouse
vid=A8A5
pid=2255
usage_page=FF01
usage=0010
engine=hid_query
tx_hex=00 55 30 A5 0B 2E 01 01 01
match_offset=0
match_hex=AA 30
bat_offset=8
bat_min=1
bat_max=100
chg_offset=9
chg_mask=FF

[device]
id=mchose:3837:g3_a7e
name=MCHOSE G3 / A7e / G7 无线鼠标
kind=mouse
vid=3837
pid_min=4012
pid_max=418C
usage_page=FF01
usage=0010
engine=hid_query
tx_hex=00 55 30 A5 0B 2E 01 01 01
match_offset=0
match_hex=AA 30
bat_offset=8
bat_min=1
bat_max=100
chg_offset=9
chg_mask=FF

[device]
id=yjx:a8a5:generic
name=YJX-CHIP / 钛度 无线鼠标
kind=mouse
vid=A8A5
usage_page=FF01
usage=0010
engine=hid_query
tx_hex=00 55 30 A5 0B 2E 01 01 01
match_offset=0
match_hex=AA 30
bat_offset=8
bat_min=1
bat_max=100
chg_offset=9
chg_mask=FF

[device]
id=yjx:a8a4:generic
name=YJX-CHIP / 钛度 无线鼠标
kind=mouse
vid=A8A4
usage_page=FF01
usage=0010
engine=hid_query
tx_hex=00 55 30 A5 0B 2E 01 01 01
match_offset=0
match_hex=AA 30
bat_offset=8
bat_min=1
bat_max=100
chg_offset=9
chg_mask=FF

[device]
id=yjx:3a37:generic
name=YJX-CHIP / 钛度 无线鼠标
kind=mouse
vid=3A37
usage_page=FF01
usage=0010
engine=hid_query
tx_hex=00 55 30 A5 0B 2E 01 01 01
match_offset=0
match_hex=AA 30
bat_offset=8
bat_min=1
bat_max=100
chg_offset=9
chg_mask=FF

[device]
id=mchose:3837:inverted_ff01
name=MCHOSE A7X / AX5 V2 无线鼠标
kind=mouse
vid=3837
usage_page=FF01
usage=0001
engine=hid_feature
feature_report_id=18
tx_hex=12 F9 FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF
bat_invert=1
match_offset=1
match_hex=06
bat_offset=11
bat_min=1
bat_max=100
chg_offset=12
chg_mask=FF
delay_ms=80

[device]
id=mchose:41e4:inverted_ff01
name=MCHOSE A5 V2 Ultra 无线鼠标
kind=mouse
vid=41E4
pid=1102
usage_page=FF01
usage=0001
engine=hid_feature
feature_report_id=18
tx_hex=12 F9 FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF
bat_invert=1
match_offset=1
match_hex=06
bat_offset=11
bat_min=1
bat_max=100
chg_offset=12
chg_mask=FF
delay_ms=80

[device]
id=mchose:5253:inverted_ff0b
name=MCHOSE 无线鼠标 (反码 Feature)
kind=mouse
vid=5253
usage_page=FF0B
engine=hid_feature
feature_report_id=18
tx_hex=12 F9 FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF
bat_invert=1
match_offset=1
match_hex=06
bat_offset=11
bat_min=1
bat_max=100
chg_offset=12
chg_mask=FF
delay_ms=80

[device]
id=mchose:2023:feature_83
name=MCHOSE / 贴牌无线鼠标 (0x83)
kind=mouse
vid=2023
usage_page=FFFF
usage=0002
engine=hid_feature
feature_report_id=0
tx_hex=00 00 00 02 02 00 83
match_offset=1
match_hex=A1 ?? ?? 02 ?? 83
bat_offset=8
bat_min=1
bat_max=100
chg_offset=7
chg_mask=FF
delay_ms=100

[device]
id=mchose:41e4:kb_k87_g98_ff04
name=MCHOSE K87 / G98 Pro
kind=keyboard
vid=41E4
pid_min=2001
pid_max=2004
usage_page=FF04
usage=0002
engine=mchose_legacy

[device]
id=mchose:0d8c:v9_headset
name=MCHOSE V9 / S9 Pro 无线耳机
kind=headset
vid=0D8C
usage_page=FF90
usage=0001
engine=hid_query
tx_hex=55 65 01
match_offset=0
match_hex=55 65
bat_offset=2
online_offset=3
chg_offset=3
chg_mask=FF
chg_value=03

[device]
id=mchose:41e4:kb_k87_g98
name=MCHOSE K87 / G98 Pro
kind=keyboard
vid=41E4
pid_min=2001
pid_max=2004
usage_page=FF02
usage=0002
engine=mchose_legacy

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

# -------------------- 13. RAWM / SADES 2.4G 鼠标 --------------------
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

# -------------------- 14. 雷柏 Rapoo（VT9 / VT7 / VT3 / VT3s / VT0 / MT760 / V700DIY） --------------------
[device]
id=rapoo:24ae:kb_v700diy
name=Rapoo V700DIY 无线键盘
kind=keyboard
vid=24AE
pid_min=1905
pid_max=1907
usage_page=FF00
usage=0002
engine=rapoo_24g

[device]
id=rapoo:24ae:mt560_187b
name=Rapoo MT560 / MT 系列鼠标
kind=mouse
vid=24AE
pid=187B
usage_page=FF00
usage=000E
engine=rapoo_24g

[device]
id=rapoo:24ae:mouse_ff00_u2
name=Rapoo 雷柏 2.4G 鼠标
kind=mouse
vid=24AE
usage_page=FF00
usage=0002
engine=rapoo_24g

# -------------------- 15. IPI / 北盈 BY Tech / 前行者 EWEADN / 瓦尔基里 / 容源 / 狼蛛 / SONiX 键盘 --------------------
[device]
id=ipi:372e:float_piao
name=IPI 浮光 / PIAO 无线鼠标
kind=mouse
vid=372E
pid=1014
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
id=bytech:372e:mouse_ff00
name=IPI / 前行者 / BY Tech 无线鼠标
kind=mouse
vid=372E
usage_page=FF00
usage=0001
engine=bytech_mouse

[device]
id=bytech:374a:mouse_ff00
name=IPI / 瓦尔基里 / 前行者 无线鼠标
kind=mouse
vid=374A
usage_page=FF00
usage=0001
engine=bytech_mouse

[device]
id=bytech:331a:eweadn_503f
name=前行者 EWEADN 无线鼠标
kind=mouse
vid=331A
pid=503F
usage_page=FF00
usage=0001
engine=bytech_mouse

[device]
id=rongyuan:374a:mouse_a334
name=瓦尔基里 VK M5 EVO / 容源鼠标
kind=mouse
vid=374A
pid=A334
usage_page=FFFF
usage=0002
engine=hid_feature
feature_report_id=0
tx_hex=00 F7
match_offset=0
match_hex=00
online_offset=5
online_value=00
bat_offset=3
bat_min=1
bat_max=100
delay_ms=40

[device]
id=rongyuan:3151:keyboard
name=容源 Rongyuan / 黑爵 AK870 键盘
kind=keyboard
vid=3151
usage_page=FFFF
usage=0002
engine=hid_feature
feature_report_id=0
tx_hex=00 F7
match_offset=0
match_hex=00
online_offset=4
online_value=00
bat_offset=2
bat_min=1
bat_max=100
delay_ms=40

[device]
id=rongyuan:374a:keyboard
name=容源 Rongyuan 2.4G 键盘
kind=keyboard
vid=374A
pid_min=A270
pid_max=A290
usage_page=FFFF
usage=0002
engine=hid_feature
feature_report_id=0
tx_hex=00 F7
match_offset=0
match_hex=00
online_offset=4
online_value=00
bat_offset=2
bat_min=1
bat_max=100
delay_ms=40

[device]
id=bytech:258a:kb_20b
name=Bytech / RK / 凌豹 K98 Pro 键盘
kind=keyboard
vid=258A
usage_page=FF02
usage=0002
engine=mchose_legacy

[device]
id=bytech:379a:kb_20b
name=Bytech / RK / 凌豹 2.4G 键盘
kind=keyboard
vid=379A
usage_page=FF02
usage=0002
engine=mchose_legacy

[device]
id=sonix:0c45:kb_fefe
name=SONiX 2.4G 无线键盘 (RK / 狼蛛 / 黑爵 / WEIKAV)
kind=keyboard
vid=0C45
pid_min=FEF9
pid_max=FEFE
usage_page=FF60
usage=0061
engine=hid_query
tx_hex=00 20 01 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 21
match_offset=1
match_value=20
bat_offset=4
bat_min=1
bat_max=100

[device]
id=sonix:05ac:kb_024f
name=SONiX / RK / 狼蛛 2.4G 键盘
kind=keyboard
vid=05AC
pid=024F
usage_page=FF60
usage=0061
engine=hid_query
tx_hex=00 20 01 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 21
match_offset=1
match_value=20
bat_offset=4
bat_min=1
bat_max=100

[device]
id=sonix:342d:kb_generic
name=SONiX 方案 2.4G 无线键盘
kind=keyboard
vid=342D
usage_page=FF60
usage=0061
engine=hid_query
tx_hex=00 20 01 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 21
match_offset=1
match_value=20
bat_offset=4
bat_min=1
bat_max=100

[device]
id=sonix:36b0:kb_wob_pmo
name=WOB / PMO / SONiX 2.4G 键盘
kind=keyboard
vid=36B0
usage_page=FF60
usage=0061
engine=hid_query
tx_hex=00 20 01 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 21
match_offset=1
match_value=20
bat_offset=4
bat_min=1
bat_max=100

[device]
id=sonix:0db0:kb_0ca0
name=SONiX 方案 2.4G 无线键盘
kind=keyboard
vid=0DB0
pid=0CA0
usage_page=FF60
usage=0061
engine=hid_query
tx_hex=00 20 01 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 21
match_offset=1
match_value=20
bat_offset=4
bat_min=1
bat_max=100

[device]
id=aula:a700_headset
name=AULA A700 Wireless
kind=headset
vid=38A6
pid_min=0001
pid_max=001F
usage_page=FF90
usage=0001
product_contains=A700
engine=hid_query
tx_hex=55 65 01
match_offset=0
match_hex=55 65
bat_offset=2
online_offset=3
chg_offset=3
chg_mask=FF
chg_value=03

[device]
id=compx:3554:fa09_kb
name=AULA F87/F99 Pro / 灵豹 K98 / MCHOSE G75
kind=keyboard
vid=3554
pid=FA09
usage_page=FF02
usage=0002
engine=mchose_legacy

[device]
id=rk:258a:kb_0150
name=Royal Kludge 2.4G 无线键盘
kind=keyboard
vid=258A
pid=0150
usage_page=FF02
usage=0002
engine=mchose_legacy

[device]
id=lofree:flow_lite84
name=Lofree Flow Lite84
kind=keyboard
vid=3554
pid=FA0A
usage_page=FF02
usage=0002
product_contains=2.4G Wireless Receiver
engine=hid_query
tx_hex=08 04 00 00 00 80
checksum=compx
match_offset=1
match_value=04
bat_offset=6
chg_offset=7
chg_mask=01

[device]
id=compx:3554:ff02_u2
name=VXE / Scyrox / CompX 无线鼠标
kind=mouse
vid=3554
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
chg_offset=7
chg_mask=01

[device]
id=compx:3554:ff02_u1
name=VXE / Scyrox / CompX 无线鼠标
kind=mouse
vid=3554
usage_page=FF02
usage=0001
engine=hid_query
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
chg_offset=7
chg_mask=01

# -------------------- 16. AJAZZ / 达摩鲨 / 达尔优 / Akko / Wobkey / 漫步者 HECATE / FIFINE --------------------
[device]
id=ajazz:aj200_nl
name=AJAZZ AJ200 (NL AI)
kind=mouse
vid=363C
usage_page=FFA0
usage=0002
engine=hid_query
tx_hex=0B 13 00
match_offset=0
match_hex=?? 13 ?? 00
bat_offset=18
chg_offset=17
chg_mask=FF
chg_value=01

[device]
id=ajazz:aj179_v2
name=AJAZZ AJ179 V2 / VALKYRIE VK M3
kind=mouse
vid=249A
pid=5C2F
usage_page=FF00
engine=hid_query
tx_hex=00 10
match_offset=0
match_hex=10
bat_offset=13
chg_offset=12
chg_mask=01

[device]
id=darmoshark:m3_telink
name=Darmoshark M3 / Machenike L7
kind=mouse
vid=248A
pid_min=FF10
pid_max=FF18
usage_page=008C
usage=0001
engine=hid_feature
feature_report_id=81
tx_hex=51 06 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
match_offset=0
match_hex=51 06 01
bat_offset=11
chg_offset=12
chg_mask=FF
chg_value=01
delay_ms=80
read_retries=6

[device]
id=darmoshark:m3_receiver
name=Darmoshark M3 Receiver
kind=mouse
vid=248A
pid_min=FF30
pid_max=FF31
usage_page=008C
usage=0001
engine=hid_feature
feature_report_id=81
tx_hex=51 03 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
tx2_hex=51 06 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
match_offset=0
match_hex=51 06 01
bat_offset=11
chg_offset=12
chg_mask=FF
chg_value=01
delay_ms=80
read_retries=6

[device]
id=dareu:260d:compx_ff02
name=DAREU 达尔优 2.4G 鼠标
kind=mouse
vid=260D
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
chg_offset=7
chg_mask=03

[device]
id=akko:38ee:ff1c_evision
name=Akko 8K 无线外设
kind=mouse
vid=38EE
usage_page=FF1C
usage=0092
engine=hid_query
tx_hex=04 00 00 1A 06 00 00 00
match_offset=0
match_hex=04 ?? ?? 1A
bat_offset=8
chg_offset=9
chg_mask=FF
chg_value=01

[device]
id=telink:320f:ff1c_evision
name=Wobkey Rainy75 / Telink 无线外设
kind=keyboard
vid=320F
usage_page=FF1C
usage=0092
engine=hid_query
tx_hex=04 00 00 1A 06 00 00 00
match_offset=0
match_hex=04 ?? ?? 1A
bat_offset=8
chg_offset=9
chg_mask=FF
chg_value=01
read_retries=10

[device]
id=oem:320f:compx_ff02
name=Ajazz / OEM 无线鼠标
kind=mouse
vid=320F
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
chg_offset=7
chg_mask=01

[device]
id=oem:25a7:compx_ff02
name=Redragon / OEM 2.4G 鼠标 (CompX)
kind=mouse
vid=25A7
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
chg_offset=7
chg_mask=01

[device]
id=ajazz:363c:ahub_mouse
name=AJAZZ 黑爵 AHUB 无线鼠标
kind=mouse
vid=363C
usage_page=FFA0
usage=0002
engine=hid_query
tx_hex=0B 13
match_offset=0
match_hex=0A 13 ?? 00
bat_offset=18
bat_min=1
bat_max=100
chg_offset=17
chg_mask=FF
chg_value=01

[device]
id=lenovo:17ef:legion_m6x
name=联想拯救者 Legion M6X 无线鼠标
kind=mouse
vid=17EF
pid_min=61DB
pid_max=62DE
usage_page=0001
engine=hid_query
tx_hex=00 10
match_offset=0
match_hex=10 00
online_offset=14
online_value=01
bat_offset=13
bat_min=1
bat_max=100
chg_offset=12
chg_mask=FF
chg_value=01

[device]
id=lenovo:17ef:legion_m6x_pro
name=联想拯救者 Legion M6X Pro 鼠标
kind=mouse
vid=17EF
pid_min=61B7
pid_max=61B8
usage_page=FF00
usage=0001
engine=hid_feature
feature_report_id=12
tx_hex=0C 01 20
match_offset=0
match_hex=0C
online_offset=21
bat_offset=18
bat_min=1
bat_max=100
chg_offset=19
chg_mask=FF
chg_value=01
delay_ms=40

[device]
id=lenovo:17ef:legion_m6x_pro_8k
name=联想拯救者 Legion M6X Pro 8K 鼠标
kind=mouse
vid=17EF
pid=61E0
usage_page=FF1C
usage=0092
engine=hid_query
tx_hex=04 20 00 1A 06
match_offset=0
match_hex=04 ?? ?? 1A
bat_offset=8
bat_min=1
bat_max=100
chg_offset=9
chg_mask=FF
chg_value=01

[device]
id=hecate:35bb:g2_max_headset
name=漫步者 HECATE G2 MAX 耳机
kind=headset
vid=35BB
pid=A24A
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=D0 35 BB 01 00
match_offset=0
match_hex=D0 35 BB
bat_offset=6
bat_min=1
bat_max=100
chg_offset=7
chg_mask=FF

[device]
id=moondrop:35d8:gm01_pro
name=水月雨 MOONDROP GM01 Pro 耳机
kind=headset
vid=35D8
pid=0133
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=4B 80 27 00
match_offset=0
match_hex=4B
online_offset=8
bat_offset=9
bat_min=1
bat_max=100

[device]
id=xiberia:36f9:t7_headset
name=西伯利亚 XIBERIA T7 耳机
kind=headset
vid=36F9
usage_page=FF00
engine=hid_query
tx_hex=55 65 00 00
match_offset=0
match_hex=55
bat_offset=3
bat_min=1
bat_max=100

[device]
id=hecate:g3m_pro
name=HECATE G3M PRO Wireless
kind=mouse
vid=35BB
pid=D3FB
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
chg_offset=7
chg_mask=01

[device]
id=fifine:ht6_headset
name=FIFINE HT6 Wireless
kind=headset
vid=3142
pid=00C3
usage_page=FF90
usage=0001
engine=hid_query
tx_hex=55 65 01
match_offset=0
match_hex=55 65
bat_offset=2
online_offset=3
chg_offset=3
chg_mask=FF
chg_value=03

[device]
id=endorfy:viro_wireless
name=ENDORFY Viro Wireless
kind=headset
vid=3738
pid_min=0072
pid_max=00F0
usage_page=FF13
usage=0001
engine=hid_query
tx_hex=55 65 01
match_offset=0
match_hex=55 65
bat_offset=2
online_offset=3
chg_offset=3
chg_mask=FF
chg_value=03

# -------------------- 17. 飞智 Flydigi / 盖世小鸡 GameSir / 北通 BETOP / LeadJoy 智玩手柄 --------------------
[device]
id=flydigi:04b4:vader4
name=飞智 Flydigi Vader 3/4 / Apex 4 (DInput)
kind=gamepad
vid=04B4
pid_min=2410
pid_max=2415
usage_page=FFA0
usage=0001
engine=hid_query
tx_hex=05 EC
match_offset=0
match_hex=04 FF ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? EC
bat_offset=11
bat_mask=0F
bat_max=5
chg_offset=11
chg_mask=F0
chg_value=10
read_retries=8

[device]
id=flydigi:04b5:vader4
name=飞智 Flydigi Vader 3/4 / Apex 4 (DInput)
kind=gamepad
vid=04B5
pid_min=2410
pid_max=2415
usage_page=FFA0
usage=0001
engine=hid_query
tx_hex=05 EC
match_offset=0
match_hex=04 FF ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? EC
bat_offset=11
bat_mask=0F
bat_max=5
chg_offset=11
chg_mask=F0
chg_value=10
read_retries=8

[device]
id=flydigi:37d7:apex5
name=飞智 Flydigi APEX 5 手柄
kind=gamepad
vid=37D7
pid=2501
usage_page=FFA0
usage=0001
engine=hid_query
tx_hex=03 5A A5 01 02 03
match_offset=0
match_hex=04 5A A5 01 01 00 80
bat_offset=12
bat_mask=0F
bat_max=5
chg_offset=12
chg_mask=F0
chg_value=10
read_retries=8

[device]
id=flydigi:37d7:vader5_pro
name=飞智 Flydigi 黑武士 5 Pro 手柄
kind=gamepad
vid=37D7
pid=2401
usage_page=FFA0
usage=0001
engine=hid_query
tx_hex=00 5A A5 01 02 00
match_offset=0
match_hex=5A A5 01
bat_offset=11
bat_mask=0F
bat_max=5
chg_offset=11
chg_mask=F0
chg_value=10
read_retries=8

[device]
id=flydigi:37d7:direwolf4_2414
name=飞智 Flydigi 冰原狼 4 手柄
kind=gamepad
vid=37D7
pid=2414
usage_page=FFA0
usage=0001
engine=hid_query
tx_hex=00 5A A5 01 02 00
match_offset=0
match_hex=5A A5 01
bat_offset=11
bat_mask=0F
bat_max=5
chg_offset=11
chg_mask=F0
chg_value=10
read_retries=8

[device]
id=flydigi:37d7:direwolf4_2601
name=飞智 Flydigi 冰原狼 4 手柄
kind=gamepad
vid=37D7
pid=2601
usage_page=FFA0
usage=0001
engine=hid_query
tx_hex=00 5A A5 01 02 00
match_offset=0
match_hex=5A A5 01
bat_offset=11
bat_mask=0F
bat_max=5
chg_offset=11
chg_mask=F0
chg_value=10
read_retries=8

[device]
id=flydigi:37d7:new_gen
name=飞智 Flydigi 新架构 2.4G 手柄
kind=gamepad
vid=37D7
pid=2502
usage_page=FFA0
usage=0001
engine=hid_query
tx_hex=00 5A A5 01 02 00
match_offset=0
match_hex=5A A5 01
bat_offset=11
bat_mask=0F
bat_max=10
chg_offset=11
chg_mask=F0
chg_value=10
read_retries=8

[device]
id=gamesir:super_nova
name=GameSir Super Nova
kind=gamepad
vid=3537
pid=103E
usage_page=FFA0
usage=0001
engine=hid_query
tx_hex=07 03 0A 01
match_offset=0
match_hex=06 ?? 0A 01
bat_offset=13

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
id=leadjoy:4131:tianjian_pro
name=LeadJoy 天剑 Pro 手柄
kind=gamepad
vid=4131
pid=3519
usage_page=FF80
usage=0001
engine=leadjoy_zhiwan

[device]
id=leadjoy:4131:xeno_pro
name=LeadJoy 天剑 Pro / Xeno Pro
kind=gamepad
vid=4131
pid=830A
usage_page=FF80
usage=0001
engine=leadjoy_zhiwan

# -------------------- 18. 通用 CompX 公模无线鼠标安全兜底 --------------------
[device]
id=compx:generic:ff02
name=CompX 2.4G 无线鼠标
kind=mouse
vid=0000
usage_page=FF02
usage=0002
engine=hid_query
tx_hex=08 04
checksum=compx
match_offset=1
match_value=04
bat_offset=6
chg_offset=7
chg_mask=01
)CONF";

} // namespace bl
