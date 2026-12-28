# BatteryLite

简体中文 | [English](README_EN.md)

Windows 10 / 11 轻量无线外设电量托盘工具，用 C++20 + 原生 Win32 / GDI+ 编写，全静态编译，无第三方 DLL 依赖。

写这个工具的初衷很简单：手上的无线鼠标、手柄和蓝牙耳机分属不同品牌，不想为了看个电量在后台挂好几个占几百 MB 内存的官方驱动。BatteryLite 把“扫描设备和匹配协议”单独放在 `BatteryLite-Setup` 里，首次运行检测完只把本机实际用到的设备写进 `devices.conf`，主程序平时只查你自己的设备。常驻后台时任务管理器内存占用约 **1–2 MB**，单个 EXE 约 **450 KB**。

## 两个版本怎么选

| 版本 | 包含文件 | 大小 | 说明 |
| :--- | :--- | :---: | :--- |
| **标准版** | `BatteryLite.exe`<br>`BatteryLite-Setup.exe` | 450 KB<br>456 KB | 纯 Win32，不加载 WinRT。适合绝大多数用户，支持通用蓝牙、原生无线 XInput 手柄和 20 套 2.4G HID 协议。 |
| **BLE 增强版** | `BatteryLite-BLE.exe`<br>`BatteryLite-Setup-BLE.exe` | 488 KB<br>511 KB | 在标准版基础上增加并发 BLE 侧信道（`KRLY/QMacro`、`KeyLinker`、手柄 `0x180F`），适合 2.4G XInput 模式下无法走 HID 读电的第三方手柄（例如易速马 X5 Pro / X10 / X20）。仅在检测到 XInput 在线时按 55 秒节流短连读取，读完即断。 |

## 界面与功能说明

### 电量卡片与单设备详情页

左图为多设备总览卡片，右图为点击任意设备圆环进入的单设备详情页：
- 电量按档位变色：`≤20%` 红色、`21–30%` 琥珀色、`31–99%` 绿色、`100%` 随系统深浅主题切换白色或黑色；支持可选的充电呼吸/旋转动画。
- 详情页可查看设备类型、连接方式、协议和最后更新时间，并支持一键把常用设备固定到托盘显示。
- 卡片支持鼠标拖拽位置、滚轮或右下角拖拽缩放（`75%–200%`），也可以在右键菜单里固定在桌面不自动隐藏。

![电量卡片与单设备详情页](docs/images/main-card.png)

### 三种托盘图标样式

默认只占一个托盘图标（优先显示固定设备，否则显示当前电量最低的在线设备），也可在右键菜单切换为每台设备独立图标。图标使用 4 倍超采样绘制，随系统任务栏深浅色自动适配，可在菜单里直接切换 **圆环 / 数字 / 电池** 三种样式；鼠标悬停在托盘图标上会自动弹出预览（不抢占当前窗口焦点），移开自动收起。

![三种托盘图标样式](docs/images/tray-icons.png)

### 圆角右键菜单

使用 GDI+ 自绘圆角菜单替代系统默认菜单，开关项（桌面固定、悬停预览、多图标、离线设备、充电动画、开机自启）支持原地点击立即生效，托盘图标样式和语言（自动 / 中文 / English）内联切换，关闭菜单后立即释放绘制位图。

![圆角右键菜单](docs/images/context-menu.png)

### Setup 设备检测与配置向导

`BatteryLite-Setup` 内置 69 条常见外设规则（同时支持外置 `catalog/protocols.conf` 扩充）：
- 检测到的蓝牙和原生 XInput 设备直接显示，2.4G HID 与 BLE 侧信道设备按需写入本机 `devices.conf` 并通知主程序热重载。
- 遇到规则库里未收录的 2.4G 设备，默认先用零写入标准 HID 电池页和强校验协议做安全试探，命中后会给出实测电量由你核对确认后再写入；也可打开「深度试探」扩大范围。
- 仍然无法识别的设备会在底部生成只读 HID Report ID 指纹与被动采样数据，点击「一键复制反馈报告」即可直接贴到 Issue 请求适配。

![Setup 设备检测向导](docs/images/setup-wizard.png)

### 内存与体积实测

下图为 Windows 10 x64 本机实测数据（正常开关卡片并经过多轮后台 30 秒轮询后的稳态值，非刚修剪工作集时的瞬时谷值）：
- **标准版（`BatteryLite.exe`）**：稳态专用工作集约 **`1.12 MB`**（总工作集 `4.12 MB`，提交内存 `3.38 MB`），静默 `0% CPU`、`0% GPU`。
- **BLE 增强版（`BatteryLite-BLE.exe`）**：未连接 BLE 侧信道手柄时，BLE 版不会加载 WinRT 组件，两版静默稳态基本持平（`0.1–0.2 MB` 差值为 Windows 工作集分页正常波动）；手柄开机触发 BLE 侧信道读电并加载 WinRT 蓝牙栈后，稳态专用工作集约 **`1.51 MB`**（总工作集 `4.82 MB`，提交内存 `4.20 MB`）。

![稳态内存与体积实测](docs/images/memory-usage.png)

## 使用方法

1. 从 [Releases](https://github.com/yfeng743/BatteryLite/releases) 下载对应版本的 ZIP 并解压。
2. 插上 2.4G 接收器并唤醒无线设备，先运行 **`BatteryLite-Setup.exe`**（如果是 2.4G XInput 第三方手柄，运行 `BatteryLite-Setup-BLE.exe` 并保持电脑蓝牙开启，无需手动配对）。
3. 扫描完成后点击右下角启动主程序即可。

## 支持的协议与设备（按品牌知名度排序）

- **默认启用（无需写入 `devices.conf`）**：
  - **通用蓝牙**：Windows 经典蓝牙 HFP 与 BLE GATT（蓝牙耳机、鼠标、键盘、手柄等）。
  - **原生无线 XInput**：动态加载系统 `xinput1_4.dll`，支持 Xbox 无线手柄及原生上报电量的 XInput 手柄。

- **按需启用 2.4G HID（由 Setup 检测到后写入 `devices.conf` 生效，共 20 套引擎）**：

| 品牌 / 类型 | 引擎名 | 覆盖范围示例 |
| :--- | :--- | :--- |
| **Logitech 罗技** | `hidpp20` | Lightspeed / Bolt / Unifying 无线鼠标、键盘、耳机 |
| **Razer 雷蛇** | `razer` | 雷蛇无线鼠标、键盘（90B 协议） |
| **Sony PlayStation 索尼** | `sony_pad` | DualSense / DualSense Edge / DualShock 4（含切至 DS4 模式的第三方手柄） |
| **Nintendo 任天堂** | `switch_pro` | Switch Pro（含切至 Switch 模式的第三方手柄） |
| **ASUS ROG 华硕** | `asus_rog` | ROG 无线键盘、鼠标（如 Falchion / Azoth / Omni 接收器） |
| **SteelSeries 赛睿** | `steelseries_mouse` / `steelseries_headset` | Aerox / Rival / Prime 鼠标、Arctis / Nova 耳机 |
| **Corsair 海盗船** | `corsair_headset` | VOID / HS70 / HS80 / Virtuoso 无线耳机 |
| **HyperX 极度未知** | `hyperx_headset` | Cloud II / Cloud II Core / Cloud III / Cloud Alpha / Flight 无线耳机 |
| **GameSir 盖世小鸡** | `gamesir_24g` | 盖世小鸡 2.4G 接收器手柄 |
| **BETOP 北通** | `betop_24g` | 北通 2.4G 手柄 |
| **ATK / VXE / VGN / WLMouse 等** | `hid_query` / `hid_feature` / `bytech_8k` | CompX 公模鼠标、ATK 8K 键盘（A87/A98/RS8）及通用单包查询外设 |
| **MCHOSE 迈从** | `mchose_v3` / `bytech_mouse` / `mchose_legacy` | 迈从 A7 V3、G7 Max（41E4:1001）及旧版无线键鼠 |
| **AULA 狼蛛 / BY Tech 北盈** | `bytech_8k` / `bytech_mouse` | 狼蛛 HERO 68 Air/XS 8K 接收器（372E:106C）、IPI Float / PIAO 等鼠标 |
| **LeadJoy / LiteEMF** | `leadjoy_zhiwan` | LeadJoy 天剑 Pro / Xeno Pro（4131:830A，唤醒开机后识别） |
| **RAWM / SADES** | `rawm` | RAWM / 赛德斯 2.4G 无线鼠标（Nordic ESB） |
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
