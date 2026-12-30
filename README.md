# BatteryLite

简体中文 | [English](README_EN.md)

Windows 10 / 11 轻量无线外设电量托盘工具，用 C++20 + 原生 Win32 / GDI+ 编写，全静态编译，无第三方 DLL 依赖。

写这个工具的初衷很简单：手上的无线鼠标、手柄和蓝牙耳机分属不同品牌，不想为了看个电量在后台挂好几个占几百 MB 内存的官方驱动。BatteryLite 把“扫描设备和匹配协议”单独放在 `BatteryLite-Setup` 里，首次运行检测完只把本机实际用到的设备写进 `devices.conf`，主程序平时只查你自己的设备。常驻后台时任务管理器内存占用约 **0.8–1.5 MB**，单个 EXE 约 **750 KB**，全静态零第三方 DLL。

## 两个版本怎么选

| 版本 | 包含文件 | 大小 | 说明 |
| :--- | :--- | :---: | :--- |
| **标准版** | `BatteryLite.exe`<br>`BatteryLite-Setup.exe` | ~747 KB<br>~840 KB | 纯 Win32，不加载 WinRT，主程序零联网。适合绝大多数用户，支持通用蓝牙（含 6 大品牌 RFCOMM 耳机增强）、原生无线 XInput 手柄、USB/HID UPS 与 57 套按需 2.4G HID 协议引擎。 |
| **BLE 增强版** | `BatteryLite-BLE.exe`<br>`BatteryLite-Setup-BLE.exe` | ~802 KB<br>~915 KB | 在标准版基础上增加并发 BLE 侧信道（`KRLY/QMacro`、`KeyLinker`、手柄 `0x180F`）及 Apple Continuity / Google Fast Pair (`0xFE2C`) 被动广播，适合 2.4G XInput 第三方手柄（如易速马 X5 Pro / X10 / X20）及 AirPods/Beats/Fast Pair 耳机。 |

## 界面与功能说明

### 电量卡片与单设备详情页

左图为多设备总览卡片，右图为点击任意设备圆环进入的单设备详情页：
- 电量按档位变色：`≤20%` 红色、`21–30%` 琥珀色、`31–99%` 绿色、`100%` 随系统深浅主题切换白色或黑色；支持可选的充电呼吸/旋转动画。
- 详情页可查看设备类型、连接方式、协议和最后更新时间，支持一键把常用设备固定到托盘显示，或临时隐藏不需要显示的设备（全部隐藏时托盘仍保留兜底灰环图标，可在空态卡片或右键菜单一键恢复）。
- 卡片支持鼠标拖拽位置、滚轮或右下角拖拽缩放（`75%–200%`），在右键菜单开启「固定在桌面」后会贴在普通窗口底层不遮挡游戏/视频，悬停或点击托盘图标、或将鼠标移至卡片上均可临时浮到最前查看（移开后自动压回底层，不抢占焦点）。
- 2.4G 外设支持 10 分钟休眠保活宽限期：接收器在位且短时无线休眠时保留上次电量，不因关闭「显示离线设备」突然消失；异机使用或关机超过 10 分钟、或拔掉接收器后自动转为离线。

![电量卡片与单设备详情页](docs/images/main-card.png)

### 三种托盘图标样式

默认只占一个托盘图标（优先显示固定设备，否则显示当前电量最低的在线设备），也可在右键菜单切换为每台设备独立图标。图标使用 4 倍超采样绘制，随系统任务栏深浅色自动适配，可在菜单里直接切换 **圆环 / 数字 / 电池** 三种样式；鼠标悬停在托盘图标上会自动弹出预览（不抢占当前窗口焦点），移开自动收起。

![三种托盘图标样式](docs/images/tray-icons.png)

### 圆角右键菜单

使用 GDI+ 自绘圆角菜单替代系统默认菜单，开关项（桌面固定、悬停预览、多图标、离线设备、充电动画、开机自启）支持原地点击立即生效，托盘图标样式和语言（自动 / 中文 / English）内联切换，关闭菜单后立即释放绘制位图。

![圆角右键菜单](docs/images/context-menu.png)

### Setup 设备检测与配置向导

`BatteryLite-Setup` 内置 **329 条**高可信外设规则（同时支持外置 `catalog/protocols.conf` 扩充，点击右上角 **「↓ 规则库」** 可手动拉取仓库最新规则热更新；更新过程仅从 `System32` 加载 `winhttp.dll`、锁死 HTTPS TLS 1.2+ 与禁重定向，并经过严格引擎白名单与硬件安全红线沙箱校验，主程序保持彻底离线），支持在设备列表直接打开圆角卡片弹窗自定义设备中英文显示名并热重载主程序：
- 检测到的蓝牙和原生 XInput 设备直接显示，2.4G HID 与 BLE 侧信道设备按需写入本机 `devices.conf` 并通知主程序热重载。
- 遇到规则库里未收录的 2.4G 设备，默认先用零写入标准 HID 电池页和强校验公版方案（CompX CRC-0x55、HID++ 2.0、MCHOSE V3 XOR、Razer 90B CRC、BY Tech Feature-03 双变体、北盈 8K / 13-4A CRC、C-Media 55-65、EVision FF1C、永嘉微 YJX-CHIP AA-30）做安全试探，命中后会给出实测电量由你核对确认后再写入；也可打开「深度试探」扩大范围。
- 仍然无法识别的设备会在底部生成脱敏诊断报告（含程序版本、系统 Build、本机蓝牙开关状态、规则库统计、已命中设备状态与只读 HID Report ID 指纹，不含用户名、路径或序列号），点击「一键复制反馈报告」即可直接贴到 Issue 请求适配。

![Setup 设备检测向导](docs/images/setup-wizard.png)

### 内存与体积实测

下图为 Windows 10 x64 本机实测数据（正常开关卡片并经过多轮后台 30 秒轮询后的稳态值，非刚修剪工作集时的瞬时谷值）：
- **标准版（`BatteryLite.exe`）**：稳态专用工作集约 **`0.82 MB`**（总工作集 `3.00 MB`，提交内存 `3.39 MB`，GDI `14` / USER `18`），静默 `0% CPU`、`0% GPU`。
- **BLE 增强版（`BatteryLite-BLE.exe`）**：未连接 BLE 侧信道手柄时，BLE 版不会加载 WinRT 组件，两版静默稳态基本持平（`0.1–0.2 MB` 差值为 Windows 工作集分页正常波动）；手柄开机触发 BLE 侧信道读电并加载 WinRT 蓝牙栈后，稳态专用工作集约 **`1.51 MB`**（总工作集 `4.82 MB`，提交内存 `4.20 MB`）。

![稳态内存与体积实测](docs/images/memory-usage.png)

## 使用方法

1. 从 [Releases](https://github.com/yfeng743/BatteryLite/releases) 下载对应版本的 ZIP 并解压。
2. 插上 2.4G 接收器并唤醒无线设备，先运行 **`BatteryLite-Setup.exe`**（如果是 2.4G XInput 第三方手柄，运行 `BatteryLite-Setup-BLE.exe` 并保持电脑蓝牙开启，无需手动配对）。
3. 扫描完成后点击右下角启动主程序即可。

## 支持的协议与设备（按品牌知名度排序）

- **默认启用（无需写入 `devices.conf`）**：
  - **通用蓝牙 + RFCOMM 耳机增强**：Windows 经典蓝牙 HFP、BLE GATT（支持充电状态与 ZMK 分体键盘多电池），以及动态按需 RFCOMM 1% 精准读电（OPPO / 一加 / 真我 HeyMelody、华为 FreeBuds、三星 Galaxy Buds、Sony WH/WF-1000XM3~5、Anker Soundcore、Nothing Ear / CMF Buds）。
  - **原生无线 XInput**：动态加载系统 `xinput1_4.dll`，自动识别并过滤蓝牙 Xbox 手柄防止重复卡片。
  - **USB / HID UPS 不间断电源**：纯 Win32 `GUID_DEVICE_BATTERY` 直读外置 UPS 电量与充放电状态（严格排除笔记本内置电池）。

- **按需启用 2.4G HID（由 Setup 检测到后写入 `devices.conf` 生效，共 57 套引擎 / 329 条内置规则，含 2.4G 键盘休眠防唤醒保护）**：

| 品牌 / 类型 | 引擎名 | 覆盖范围示例 |
| :--- | :--- | :--- |
| **Logitech 罗技** | `hidpp20` / `hid_query` | Lightspeed / Bolt / Unifying 鼠键、G PRO / PRO X / PRO X 2 / G325 / G522 / PRO X 3 / G733 / G535 / G533 / G935 耳机、Astro A50 / A20 X |
| **Razer 雷蛇** | `razer` / `razer_headset` | 雷蛇无线鼠键（90B）、BlackShark V3/V3 X/V2 HS/V2 Pro、Kraken V4、Barracuda X、Nari 耳机 |
| **SteelSeries 赛睿** | `steelseries_headset` / `steelseries_mouse` | Arctis 7/7+/9、Arctis Nova 3P/5/7/Pro Wireless 耳机，Aerox / Rival / Prime 鼠标 |
| **HyperX 极度未知** | `hyperx_headset` / `hid_query` | Cloud II Core / Cloud III / Cloud III S / Cloud II / Cloud Alpha / Flight / Flight S / Flight 2 / Stinger 2 |
| **Corsair 海盗船** | `corsair_headset` | VOID / VOID v2 / HS70 / HS80 / Virtuoso 无线耳机及 Slipstream 鼠键（含 K65 PLUS） |
| **ASUS ROG 华硕** | `asus_rog` / `hid_query` | ROG Falchion / Azoth / Azoth X / Scope II / Claymore II / Omni 接收器鼠键、ROG Pelta / Delta II / Cetra SpeedNova 耳机 |
| **Sony 索尼** | `sony_pad` / `sony_inzone` | DualSense / DualSense Edge / DualShock 4 手柄、INZONE H5 / H9 II / INZONE Buds |
| **Nintendo 任天堂** | `switch_pro` | Switch Pro（含切至 Switch 模式的第三方手柄） |
| **ZOWIE / VAXEE / LAMZU / Pulsar 等** | `hid_query` / `hid_feature` | 卓威 EC-CW、VAXEE / ZYGEN、兰族 Maya X / Inca、Pulsar（含 B4）、WLMouse Beast X、G-Wolves、Ninjutso Sora V2、Incott G23/G24、Endgame Gear、Keychron M1–M7 / M4 / 8K、CHERRY |
| **ATK / VXE / VGN / Scyrox** | `hid_query` / `hid_feature` / `bytech_8k` / `mchose_legacy` | CompX 全系鼠标、星闪 NearLink、Hechi A9 Pro Max、Duckbill、VGN 蜻蜓 F1 V5 / ryMs、Scyrox V12M/V12L/V8s、ATK 8K 键盘、Neptune N9 V2 / 周听 Pro 耳机 |
| **MCHOSE 迈从 / YJX-CHIP** | `mchose_v3` / `bytech_mouse` / `mchose_legacy` / `hid_query` / `hid_feature` | A7/A5/K7/R7 V3、G7（`A8A5:2255`）/ G3 / A7e / 钛度 TSG809、G7 Max、A7X/AX5 V2 反码鼠标、G75/G87/K87/G98 键盘、X9 / V9 / R9 耳机 |
| **IPI / 前行者 / 瓦尔基里 / 北盈 / 容源 / SONiX** | `bytech_mouse` / `bytech_8k` / `mchose_legacy` / `hid_feature` / `hid_query` | IPI 浮光/PIAO（`372E:1014`）、前行者 S9 Pro、瓦尔基里 VK M1–M5、狼蛛 HERO 68 / F87 / F99 Pro、容源键鼠、SONiX 方案键盘（RK / 狼蛛 / 黑爵 / WOB / PMO / WEIKAV）、灵豹 K98 |
| **RAWM / SADES** | `rawm` | RAWM / 赛德斯 2.4G 无线鼠标（Nordic ESB） |
| **Rapoo 雷柏** | `rapoo_24g` | VT9 / VT7 / VT3 / VT3s Max / VT0 / MT760 / MT560 鼠标、V700DIY 无线键盘 |
| **拯救者 / 黑爵 / 达摩鲨 / 达尔优 / 漫步者 / 水月雨等** | `hid_query` / `hid_feature` | 联想拯救者 M6X / Pro / 8K、黑爵 AHUB / AJ200 / AJ179 V2、达摩鲨 M3、达尔优、Akko / Rainy75、HECATE G3M PRO / G2 MAX 耳机、水月雨 GM01 Pro、西伯利亚 T7、FIFINE HT6、Lofree |
| **飞智 / 盖世小鸡 / 北通 / LeadJoy** | `hid_query` / `gamesir_24g` / `betop_24g` / `leadjoy_zhiwan` | 飞智 Vader 3/4 / Apex 4 (DInput)、APEX 5 / 黑武士 5 Pro / 冰原狼 4、盖世小鸡 Cyclone 2 / Super Nova、北通 2.4G、LeadJoy 天剑 Pro（`4131:3519` / `830A`） |
| **标准 USB-IF HID** | `hid_std_batt` | 按标准 HID Battery Page 上报电量的 2.4G 外设 |

- **按需启用 BLE 侧信道（仅 BLE 增强版，共 3 套引擎）**：
  - `ble_krly`（QMacro / 易速马 X5 Pro、X10 等）、`ble_keylinker`（KeyLinker 协议手柄）、`ble_gatt_batt`（标准手柄 `0x180F` 电池服务）。

## 提交未收录设备

如果手上的 2.4G 外设暂时没识别出来：
1. 唤醒设备后运行 `BatteryLite-Setup.exe`，在底部反馈区点 **「一键复制反馈报告」**。
2. 到本仓库 [Issues](https://github.com/yfeng743/BatteryLite/issues/new/choose) 选择 **Device Support Request**，把报告粘贴进去并附上型号和当前电量即可。
3. 会改配置的话也可以参照 [CONTRIBUTING.md](CONTRIBUTING.md) 直接给 `catalog/protocols.conf` 提 PR。

## 自行编译

环境要求：Windows 10/11 + 支持 C++20 的 MinGW-w64 `g++`（如 MSYS2 UCRT64 或 WinLibs）。

```bat
build.bat
```

常用调试参数：
- `BatteryLite.exe --demo`（可加 `--lang=en` / `--lang=zh`）：界面预览模式
- `BatteryLite.exe --probe`：在终端打印各通道实时探测日志
- `BatteryLite-Setup.exe --auto`：无界面命令行直接检测并更新 `devices.conf`
- `BatteryLite-Setup.exe --auto --update-catalog`：先从云端拉取并校验最新 `catalog/protocols.conf` 再检测
- `BatteryLite-Setup.exe --auto --dump-feedback`：强制导出全部厂商 HID 接口的只读指纹
- `BatteryLite-Setup.exe --deep-probe`：开启跨 VID 深度试探

## 关于安全提示

个人开源项目没有买商业代码签名证书，首次运行如果遇到 Windows SmartScreen 拦截，点「更多信息 → 仍要运行」即可。每个版本都在 [Releases](https://github.com/yfeng743/BatteryLite/releases) 附带了 `SHA256SUMS.txt`，安装包由 [GitHub Actions](.github/workflows/release.yml) 公开编译生成，也可以直接拉源码本地运行 `build.bat` 编译。

## 致谢与许可

部分设备的 2.4G HID 与 BLE 协议参考了开源社区的逆向资料：
- `edgardmessias/easygamepad`（KRLY / QMacro BLE 协议）
- `AmjadAAYD/Voltgeist`、`operaodev/golinker`（KeyLinker 协议）
- `solaar`、`openrazer`、`HeadsetControl`、`rivalcfg` 等项目

代码基于 [MIT License](LICENSE) 开源。
