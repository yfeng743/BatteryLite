# Changelog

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
