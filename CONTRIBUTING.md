# 参与贡献 / Contributing

欢迎提交未收录设备的反馈报告，或者直接补充 `catalog/protocols.conf` 里的设备规则。

## 1. 提交未收录设备（无需写代码）

1. 插好 2.4G 接收器并唤醒设备。
2. 运行 `BatteryLite-Setup.exe`（2.4G XInput 手柄请运行 `BatteryLite-Setup-BLE.exe`）。
3. 在窗口底部的反馈区点击 **「一键复制反馈报告 / Copy Report」**（命令行也可运行 `BatteryLite-Setup.exe --auto --dump-feedback`）。
4. 新建一个 [Device Support Request](.github/ISSUE_TEMPLATE/device-request.yml) Issue，粘贴完整报告并写明品牌型号与官方驱动里看到的当前电量。

## 2. 给协议库新增规则

- 外部规则库在 [`catalog/protocols.conf`](catalog/protocols.conf)，修改后请同步更新 [`src/core/embedded_catalog.hpp`](src/core/embedded_catalog.hpp) 里的内嵌副本。
- 支持的 2.4G HID 引擎（按品牌知名度排序）：
  `hidpp20`、`razer`、`sony_pad`、`switch_pro`、`asus_rog`、`steelseries_mouse`、`steelseries_headset`、`corsair_headset`、`hyperx_headset`、`gamesir_24g`、`betop_24g`、`hid_query`、`hid_feature`、`mchose_v3`、`mchose_legacy`、`bytech_mouse`、`bytech_8k`、`leadjoy_zhiwan`、`rawm`、`hid_std_batt`。
- BLE 侧信道引擎（仅 BLE 版）：`ble_krly`、`ble_keylinker`、`ble_gatt_batt`。

## 3. 本地编译约定

Windows 10/11 + MinGW-w64 `g++`（C++20）直接运行 `build.bat`。提交代码时请保持：
- 零第三方 DLL 依赖（`-static`）。
- 不引入 `<iostream>`、`<sstream>`、异常/RTTI、`std::thread`/`std::mutex`（请用 `src/core/win_sync.hpp`）、Direct2D/D3D11 或 `AttachThreadInput`。
- 在 `-Wall -Wextra -fno-exceptions -fno-rtti` 下保持 0 警告。
