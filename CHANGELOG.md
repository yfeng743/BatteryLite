# Changelog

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
