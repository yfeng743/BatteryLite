# BatteryLite

简体中文 | [English](README_EN.md)

[![Platform](https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011%20x64-0078D6)](#)
[![Language](https://img.shields.io/badge/C%2B%2B-C%2B%2B20%20Pure%20Win32-00599C)](#)
[![Dependencies](https://img.shields.io/badge/Dependencies-0%20Third--Party%20DLLs-22C55E)](#)
[![License](https://img.shields.io/badge/License-MIT-blue)](LICENSE)

极简、超低内存占用的 Windows 10 / Windows 11 无线外设电量托盘监控软件（C++20 + 纯 Win32 + GDI+ 分层窗口，全静态编译、零第三方 DLL），采用 **“重配置分离，轻常驻运行”** 的双程序按需架构。

> **为什么做 BatteryLite？**  
> 无线鼠标、手柄、蓝牙耳机往往分属不同品牌，同时常驻多个官方驱动动辄占用数百 MB 内存。BatteryLite 将“设备扫描与协议匹配”剥离给一次性向导 `BatteryLite-Setup`，主程序仅按 `devices.conf` 激活你本机真正拥有的外设协议，后台稳态常驻内存（任务管理器专用工作集）仅 **~1.0–2.0 MB**（总工作集 ~3.3 MB），单文件仅 **~450 KB**。

---

## 界面与实测预览

### 主电量卡片 & 二级单设备详情页
![主电量卡片与二级单设备详情页](docs/images/main-card.png)

### 3 套高 DPI 托盘图标样式（4× 超采样，自动适配深浅色任务栏）
![3 套高 DPI 托盘图标全景对比](docs/images/tray-icons.png)

### 纯 GDI+ 圆角自绘右键菜单
![纯 GDI+ 圆角自绘右键菜单](docs/images/context-menu.png)

### BatteryLite-Setup 图形化按需定制向导
![BatteryLite-Setup 图形向导](docs/images/setup-wizard.png)

### 实机稳态内存占用与体积实测
![实机稳态内存占用与体积实测](docs/images/memory-usage.png)

---

## 两个独立版本（互不覆盖，按需下载）

| 版本 | 包含程序 | EXE 体积 | 适用场景 |
| :--- | :--- | :---: | :--- |
| **标准极致轻量版** | `BatteryLite.exe`<br>`BatteryLite-Setup.exe` | ~450 KB<br>~456 KB | 纯 Win32 零 WinRT 依赖；开箱支持所有**蓝牙（HFP + BLE GATT）**与**原生无线 XInput** 手柄，并支持 **17 套按需 2.4G HID 协议引擎**。 |
| **BLE 侧信道增强版** | `BatteryLite-BLE.exe`<br>`BatteryLite-Setup-BLE.exe` | ~488 KB<br>~511 KB | 在标准版基础上额外内置 **3 套按需 BLE 侧信道引擎（`KRLY/QMacro`、`KeyLinker`、手柄 `0x180F`）**，可在保持 **2.4G XInput 高回报率模式** 的同时读取易速马 X5 Pro / X10 / X20 等第三方 2.4G 手柄实时电量（支持 XInput 在线门控 + 55 秒读完即断 + `combase.dll` 延迟加载）。 |

---

## 核心特性

- **极致轻量化**：
  - 全静态编译，无 `libwinpthread`、无 Direct2D / D3D11、无 .NET、无 WebView2，复制到任意 Win10 / Win11 电脑双击即用。
  - 原生 Win32 `SRWLOCK` / `CONDITION_VARIABLE` / `CreateThread` 调度，30 秒低唤醒轮询 + 托盘图标脏检查缓存 + 配置文件 `mtime` 缓存 + 首轮探测后与关闭卡片自动修剪工作集。
- **清爽托盘体验与 3 套高清图标样式**：
  - 默认仅占 **1 个托盘图标**（自动显示固定设备或最低电量在线设备，也支持切换多设备独立托盘图标）。
  - 托盘右键内联三段切换 **圆环 / 数字 / 电池** 三种 4× 超采样满幅高 DPI 图标。
  - 支持 **鼠标悬停托盘图标直接预览**（200ms 防误触延迟、不抢占游戏/输入焦点、移向旁边任务栏图标快速收起；也可左键点击展开/锁定）。
- **圆角分层电量卡片 & 自定义右键菜单**：
  - 自动跟随系统深/浅色主题；电量分档着色（`≤20%` 红、`21–30%` 琥珀、`31–99%` 绿、`100%` 随主题黑白），可选 30 FPS 充电呼吸 / 旋转绿弧动效。
  - 点击任意圆环进入**二级单设备详情页**并支持一键固定到托盘；卡片支持自由拖动位置、滚轮/角柄 `75%–200%` 矢量缩放与**固定桌面小组件模式**。
  - 纯 GDI+ 圆角自绘右键菜单，内联胶囊开关即点即生效。
- **图形化按需定制助手 (`BatteryLite-Setup`)**：
  - 内置 **52 条**社区协议规则（支持通过 `catalog/protocols.conf` 免编译扩充），所有 2.4G HID（含 RAWM）与 BLE 侧信道协议均 **100% 按需写入 `devices.conf` 后才启用**。
  - 默认严格安全白名单自动试探，支持可选“深度试探”并需人工核对电量确认写入。
  - 针对暂未收录的外设提供 **零写入 HID Report ID 指纹提取 + 被动样本抓取**，一键复制开发者反馈报告即可提交适配。
- **双语支持**：自动跟随 Windows 系统语言（简体中文 / English），支持右键菜单即时热切换。

---

## 快速上手

### 1. 标准版（无线鼠标 / 耳机 / 键盘 / 蓝牙 / 原生 XInput 手柄）
1. 下载解压 `BatteryLite-v1.0.0-win64.zip`。
2. 插入 2.4G 接收器并唤醒无线设备，先双击运行 **`BatteryLite-Setup.exe`** 完成本机检测并自动生成 `devices.conf`。
3. 点击向导底部 **「启动 BatteryLite」**（或直接双击 `BatteryLite.exe`）常驻托盘即可。

### 2. BLE 侧信道增强版（2.4G 第三方 XInput 手柄，如易速马 X5 Pro / X10 / X20）
1. 下载解压 `BatteryLite-BLE-v1.0.0-win64.zip`。
2. 保持手柄处于 2.4G 开机连接状态，同时打开电脑蓝牙开关（**无需手动配对**）。
3. 先运行 **`BatteryLite-Setup-BLE.exe`** 自动识别并绑定并发 BLE 侧信道，再启动 `BatteryLite-BLE.exe`。

---

## 支持的协议族总览

| 通道类型 | 触发方式 | 已支持协议 / 覆盖品牌示例 |
| :--- | :---: | :--- |
| **通用蓝牙** | 默认常驻 | 经典蓝牙 HFP + BLE GATT（OPPO / Sony / AirPods / 各品牌蓝牙耳机、鼠标、键盘、手柄） |
| **原生无线 XInput** | 默认常驻 | Windows `xinput1_4.dll`（Xbox 无线手柄及原生上报电量的无线 XInput 手柄） |
| **17 套 2.4G HID 引擎** | `devices.conf` 按需 | `rawm`（RAWM / 赛德斯）、`hidpp20`（罗技 Lightspeed/Bolt/Unifying）、`razer`（雷蛇 90B）、`asus_rog`（华硕 ROG）、`mchose_v3` / `mchose_legacy`（迈从）、`steelseries_mouse` / `steelseries_headset`（赛睿）、`hyperx_headset`（极度未知）、`corsair_headset`（海盗船）、`gamesir_24g`（盖世小鸡）、`betop_24g`（北通）、`sony_pad`（DualSense / DS4）、`switch_pro`（Switch Pro）、`hid_std_batt`（标准 HID 电池页）、`hid_query` / `hid_feature`（ATK / VXE / VGN / WLMouse / CompX 公模等） |
| **3 套 BLE 侧信道引擎**<br>*(仅 BLE 版)* | `devices.conf` 按需 | `ble_krly`（QMacro / 易速马 X5 Pro / X10）、`ble_keylinker`（KeyLinker 生态手柄）、`ble_gatt_batt`（手柄 0x180F 服务） |

---

## 未收录设备如何反馈适配？

1. 运行 `BatteryLite-Setup.exe`，在底部 **“暂未收录 / 未识别设备反馈区”** 点击 **「一键复制反馈报告」**。
2. 前往本仓库 **Issues → Device Support Request**，直接粘贴反馈文本并注明品牌型号与当前电量即可。
3. 你也可以参照 [`CONTRIBUTING.md`](CONTRIBUTING.md) 直接向 [`catalog/protocols.conf`](catalog/protocols.conf) 提交 PR。

---

## 从源码编译

需要 Windows 10/11 + MinGW-w64 GCC（支持 C++20，如 MSYS2 UCRT64 或 WinLibs）：

```bat
build.bat
```

编译产物位于 `build\` 目录（4 个独立 EXE + `build\catalog\protocols.conf`）。

### 常用命令行参数
- `BatteryLite.exe --demo`：多状态 UI 演示模式（可附加 `--lang=en` 或 `--lang=zh`）
- `BatteryLite.exe --probe`：在终端输出各通道实时硬件探测日志
- `BatteryLite-Setup.exe --auto`：无界面命令行自动检测并写入 `devices.conf`
- `BatteryLite-Setup.exe --auto --dump-feedback`：强制导出所有厂商 HID 通道只读指纹用于协议分析
- `BatteryLite-Setup.exe --deep-probe`：启用跨 VID 深度试探模式

---

## 关于 Windows SmartScreen / 杀毒误报说明

本项目为个人开源免费软件，未购买商业代码签名证书，首次运行可能触发 Windows SmartScreen “Windows 已保护你的电脑” 提示：
- 点击 **「更多信息」→「仍要运行」** 即可。
- 每次 Release 均附带 [`SHA256SUMS.txt`](https://github.com/yfeng743/BatteryLite/releases) 校验值，且仓库配置了 GitHub Actions 云端透明编译工作流（[`.github/workflows/release.yml`](.github/workflows/release.yml)），你也可以随时拉取源码运行 `build.bat` 自行编译。

---

## 社区协议致谢 (Acknowledgments)

本项目部分 2.4G HID 与 BLE 侧信道协议参考了以下开源社区研究与文档：
- KRLY / QMacro BLE 协议分析：Edgard Messias (`edgardmessias/easygamepad`)
- KeyLinker / EasySMX 协议研究：`AmjadAAYD/Voltgeist`、`operaodev/golinker`
- 主流外设 2.4G HID 协议资料：`solaar`、`openrazer`、`HeadsetControl`、`rivalcfg` 等开源项目

## License

基于 [MIT License](LICENSE) 开源。
