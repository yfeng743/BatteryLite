# Changelog

## [v1.1.1] - 2026-12-29

- **修复雷柏 Rapoo 2.4G（VT3s Max / VT3 Max / VT3s Pro V2 / VT7 / VT9 / MT560 等）无法识别与漏检问题**：
  - 修复 `BatteryLite-Setup` 此前对 `rapoo_24g` 强制实时校验导致雷柏无线鼠标在未及时推帧时被误判为有线设备并隐藏（既未写入 `devices.conf` 也不在反馈区显示）的 Bug。
  - 升级 `run_rapoo_24g` 引擎：监听同 `VID:PID` 下的全部 `FF00:0002` 状态通道（兼容双 `FF00:0002` 接收器），将接收窗口由 `220 ms` 扩展至 `2.8 s` 并中途自动补发一次 `06 A5 A3` 轻量唤醒，显著提升慢推送雷柏二代 VT 鼠标的读电成功率（依然严禁触碰 Feature `0x2B`）。
  - 补充雷柏 `24AE:187B`（MT560 / MT 系列 `FF00:000E` 只听通道）规则。
- **新增 / 完善手柄协议支持（规则库 220 条 → 224 条）**：
  - **LeadJoy 天剑 Pro**：新增实测开机态 PID **`4131:3519`**（与 `4131:830A` 均走 `leadjoy_zhiwan` 只读 MessagePack 引擎，继续严格隔离待机态 `4131:8008`）。
  - **飞智 Flydigi**：新增 **冰原狼 4（`37D7:2414` / `37D7:2601`）** 2.4G 协议规则，并完善 `04B4` / `04B5` 规则标注（覆盖黑武士 3 / 黑武士 4 Pro / 八爪鱼 4 的 DInput 模式 `04B4:2412`）。
- **反馈报告新增本机蓝牙开关诊断**：
  - `BatteryLite-Setup` 反馈报告头部新增 `Bluetooth: on (radio active, N paired/cached)` / `off/disabled (adapter present)` / `no adapter detected` 状态行；BLE 增强版遇到纯 XInput 手柄且蓝牙关闭时会额外给出 `[Note]` 提示打开 Windows 蓝牙后再重扫。

## [v1.1.0] - 2026-12-29

- **增强声明式通用 HID 引擎（`hid_query` / `hid_feature`）**：
  - 新增多字节通配匹配（`match_hex`）、电量位掩码与移位（`bat_mask` / `bat_shift`）、按位取反解码（`bat_invert=1`）、16 位毫伏/千分比解析（`bat_format=u16le|u16be`、`bat_min` / `bat_max`）、在线状态字节过滤（`online_offset` / `online_value`）、充电精确值匹配（`chg_value`）、两步命令/独立查充电（`tx2_hex` / `match2_hex`）、延时与重试（`delay_ms` / `read_retries`）、内置校验和（`checksum=compx|xor|sum8|neg_sum8`），以及自动兼容 Windows 无报告号通道的前导 `0x00` 字节偏移。
  - 今后绝大多数新增 2.4G 鼠键/耳机协议只需在 `catalog/protocols.conf` 增加声明式配置，无需改动 C++ 代码。
- **Setup 手动在线热更新规则库与安全加固（主程序保持 100% 离线）**：
  - `BatteryLite-Setup` 右上角新增 **「↓ 规则库」** 按钮（命令行支持 `--update-catalog`），仅在用户手动点击时通过 `LoadLibraryExW(..., LOAD_LIBRARY_SEARCH_SYSTEM32)` 严格从系统目录加载 `winhttp.dll`（杜绝 DLL 搜索路径劫持，所有 4 个 EXE 均无静态 `winhttp.dll` 导入）。
  - 仅走 HTTPS 并显式锁死 TLS 1.2/1.3 与 `WINHTTP_OPTION_REDIRECT_POLICY_NEVER`（禁止重定向/协议降级）；优先 `jsDelivr` 镜像、失败自动回退 `GitHub Raw`。
  - 落盘前启用严格规则沙箱校验：固定 24 个合法引擎白名单（拒绝未知引擎与远端 `ble_*`）、封堵任意 `vid=0000` 泛写、对非厂商 `UsagePage` 强制要求精确 PID、禁止高危设备写入（`4131:8008` / `24AE` Feature）、限制规则数（`50..1000`）与单包体积（`<= 65B`）、检查非符号链接/重解析点后原子替换落盘。
- **主流外设协议库大规模扩充（69 条 → 220 条高可信规则，20 套 → 23 套按需 HID 引擎）**：
  - **社区用户反馈直通 & 公版补全**：新增 **迈从 MCHOSE G7（`A8A5:2255`）及永嘉微 YJX-CHIP 公版家族**（含迈从 G3/A7e、钛度 TSG809 `A8A5`/`A8A4`/`3A37`）、升级 `bytech_mouse` 双帧变体兼容 **IPI 浮光/PIAO（`372E:1014`）、前行者 EWEADN S9 Pro（`372E`/`374A`/`331A`）、瓦尔基里 Valkyrie VK 系列（`374A`）**、补齐 **迈从反码 Feature 鼠标（A7X / AX5 V2 / A5 V2 Ultra）** 与 `FF04` 键盘接收器。
  - **2.4G 手柄大补全**：新增 **飞智 Flydigi 全系 2.4G 手柄**（Vader 4 Pro `04B4`/`04B5`、APEX 5 `37D7:2501`、黑武士 5 Pro `37D7:2401`、新架构 `37D7:2502`）及 **盖世小鸡 Super Nova**。
  - **主流电竞鼠键大补全**：新增 **卓威 ZOWIE EC-CW**、**VAXEE / ZYGEN**、**兰族 LAMZU（Maya X / Inca）**、**Ninjutso Sora V2**、**因科特 Incott（G23/G24/Zero）**、**赛洛斯 Scyrox 新 VID（`395A` V12M Ultra/V12L/V8s）**、**联想拯救者 Legion（M6X / M6X Pro / 8K）**、**黑爵 AJAZZ AHUB（60 PID 公版）**、**雷柏 Rapoo 2.4G（`rapoo_24g`，绝不触碰 Feature `0x2B`）**、**Pulsar B4**、**WLMouse / G-Wolves `0x83` Feature**、**VGN 蜻蜓 F1 V5 (`kc2`) / ryMs**、**Keychron M1–M7 / M4 / 8K**、**容源 Rongyuan 键鼠（`3151`/`374A`）**、**SONiX 方案 2.4G 键盘（RK R75 Pro / 狼蛛 / 黑爵 / WOB / PMO / WEIKAV）**、**Bytech 20B 键盘（RK / 凌豹 K98 Pro）**、**Akko / Wobkey Rainy75 / CHERRY MX 3.0S（`FF1C:0092`）** 与 **CompX 全生态**。
  - **主流 2.4G 耳机大补全**：新增 **罗技 G PRO / PRO X / PRO X 2 / G325 / G522 / G PRO X 3 / ASTRO A20 X / G733 / G535 / G533 / G935 / Astro A50**、**雷蛇 BlackShark V3/V3 X/V2 HS/V2 Pro / Kraken V4 / Barracuda X / Nari（`razer_headset`）**、**华硕 ROG Pelta / Delta II / Cetra SpeedNova**、**赛睿 Arctis Nova 3P/5/7/Pro Wireless & Arctis 9**、**海盗船 Bragi/Slipstream（HS80/Virtuoso/VOID v2/K65 PLUS）**、**HyperX Cloud III S / Flight / Flight S / Flight 2 / Stinger 2**、**索尼 INZONE H5 / H9 II / INZONE Buds（`sony_inzone`）**、**漫步者 HECATE G2 MAX**、**水月雨 MOONDROP GM01 Pro**、**西伯利亚 T7**、**迈从 X9 / V9 / R9**、**ATK Neptune N9 V2 / VGN 周听 Pro**、**AULA A700**、**FIFINE HT6**、**ENDORFY Viro**。
- **跨 VID 默认强指纹安全探测扩充**：
  - 在严格限定精确 `UsagePage + Usage + 报告长度` 与强校验前提下，默认安全探测新增 6 套公版主控指纹：BY Tech Feature-03（双变体，`FF00:0001 Feat=64`）、北盈 8K CRC（`FF60:0061 20B`）、北盈 `13 4A` sum8 CRC（`FF02:0002 20B`）、C-Media `55 65`（`FF90:0001 64B`）、EVision `FF1C:0092`、永嘉微 YJX-CHIP `55 30 -> AA 30`（`FF01:0010 65B`）。
- **反馈报告诊断信息升级**：
  - 一键复制的设备反馈报告头部新增 **程序版本与发行版（Standard / BLE）**、**脱敏 Windows 版本号（Build）**、**内置与外置规则库条数**、**隐私脱敏声明** 及 **已命中 2.4G 设备在线状态摘要（`[Matched]`）**，显著提升社区排障效率且不含任何用户名、路径或序列号。
- **交互与休眠体验优化**：
  - **2.4G 设备 10 分钟休眠保活宽限期**：当 2.4G 接收器仍插在本机且此前已读到有效电量时，短时无线休眠（10 分钟内）继续保留上次电量显示，避免关闭「显示离线设备」后鼠标一休眠就从卡片消失；若拿去其他设备有线使用或关机超过 10 分钟，或直接拔掉接收器，仍会自动转为离线。
  - **「固定在桌面」升级为桌面底层小组件（Win32 `HWND_BOTTOM`）**：固定后贴在普通窗口下方、不遮挡游戏/浏览器/视频；悬停/左键托盘图标或鼠标直接移到卡片上（约 120ms 防误触）均可临时浮到最前预览，移开后自动压回底层且不抢占焦点。
  - **自定义隐藏 / 恢复设备**：单设备详情页新增「隐藏」按钮（持久化于注册表 `HiddenDevices`）；无论单图标还是多图标模式，隐藏全部在线设备后仍强制保留 1 个兜底灰环图标（`--`）防失联，并在空态卡片与右键菜单中提供一键恢复入口。

## [v1.0.1] - 2026-12-28

- **新增外设协议支持（规则库扩充至 69 条 / 20 套按需 2.4G HID 引擎）**：
  - **HyperX Cloud II Core Wireless**（`03F0:0995` / `0795` / `069F`）、**Cloud III Wireless**（`03F0:05B7` / `0C9D` / `0FCC`）`UP=FF13` `66 89` / `66 8A` 协议，以及 **Cloud II Wireless**（`03F0:0696` / `018B`）`06 FF BB` 协议。
  - **MCHOSE 迈从 G7 Max**（`41E4:1001` / `1003` / `1204`）与 BY Tech 无线鼠标（`372E`）`bytech_mouse` 引擎（`UP=FF00` Feature Report `0x03`）。
  - **北盈 8K 无线键盘接收器**（`372E:106C` 狼蛛 AULA HERO 68 Air/XS 等，以及 ATK A87/A98/RS8 8K）`bytech_8k` 引擎（`UP=FF60:0061` 20B Report `0x09` 分包 `0x87` + ACK）。
  - **LeadJoy / LiteEMF 天剑 Pro / Xeno Pro**（`4131:830A`）`leadjoy_zhiwan` 引擎（`UP=FF80:0001` 65B MessagePack 只读查询；严格排除待机态 PID `4131:8008` 零写入并在反馈区给出唤醒提示）。
- **修复**：
  - 修复 `BatteryLite-Setup` 此前错误过滤纯 Feature Report HID 接口（`In=0 && Out=0 && Feat>0`）导致 MCHOSE G7 Max `UP=FF00` 通道无法被发现的问题。
  - 修复 `hid_query` 将未充电且回报 `0%` 的休眠/离线接收器（如 CompX 1K/8K 接收器）误显示为“在线 0%”的问题，改为正确显示离线状态。

## [v1.0.0] - 2026-12-28

- 首个正式版本，提供标准版（`BatteryLite.exe` / `BatteryLite-Setup.exe`）和 BLE 侧信道版（`BatteryLite-BLE.exe` / `BatteryLite-Setup-BLE.exe`），全静态编译，无第三方 DLL。
- 协议支持：
  - 常驻：通用蓝牙（HFP + BLE GATT）、原生无线 XInput（`xinput1_4.dll`）。
  - 17 套按需 2.4G HID 引擎（按品牌知名度：罗技、雷蛇、索尼 PlayStation、任天堂 Switch Pro、华硕 ROG、赛睿、海盗船、HyperX、盖世小鸡、北通、ATK/VXE/VGN/CompX、迈从、RAWM 及标准 USB-IF HID 电池页），外加 3 套 BLE 侧信道引擎（`ble_krly`、`ble_keylinker`、`ble_gatt_batt`），内置 52 条常见外设规则。
- 界面与交互：
  - 单/多托盘图标模式，3 种 4× 超采样图标样式（圆环 / 数字 / 电池），支持鼠标悬停预览（不抢焦点）。
  - 圆角分层电量卡片与二级单设备详情页，支持深浅主题自适应、充电动画、拖拽定位、75%–200% 缩放与固定桌面。
  - GDI+ 自绘圆角右键菜单、中英双语热切换，以及图形化 `BatteryLite-Setup` 检测向导（含未收录设备只读指纹报告一键复制）。
- 体积与内存：
  - 使用 Win32 `SRWLOCK` / `CONDITION_VARIABLE` / `CreateThread` 替代 `libwinpthread`，开启 `-fno-exceptions -fno-rtti` 并移除符号反修饰表。
  - 托盘脏检查缓存、`devices.conf` 修改时间缓存、30 秒后台轮询与关闭卡片释放快照，稳态任务管理器内存约 1–2 MB，主程序约 450 KB。
