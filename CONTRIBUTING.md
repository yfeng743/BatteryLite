# 参与贡献 / Contributing

欢迎提交未收录设备的反馈报告，或者直接补充 `catalog/protocols.conf` 里的设备规则。

## 1. 提交未收录设备（无需写代码）

1. 插好 2.4G 接收器并唤醒设备。
2. 运行 `BatteryLite-Setup.exe`（2.4G XInput 手柄请运行 `BatteryLite-Setup-BLE.exe`）。
3. 在窗口底部的反馈区点击 **「一键复制反馈报告 / Copy Report」**（命令行也可运行 `BatteryLite-Setup.exe --auto --dump-feedback`）。
4. 新建一个 [Device Support Request](.github/ISSUE_TEMPLATE/device-request.yml) Issue，粘贴完整报告并写明品牌型号与官方驱动里看到的当前电量。

## 2. 给协议库新增规则（大多数设备无需写 C++）

- 外部规则库在 [`catalog/protocols.conf`](catalog/protocols.conf)，修改后请同步更新 [`src/core/embedded_catalog.hpp`](src/core/embedded_catalog.hpp) 里的内嵌副本。
- `BatteryLite-Setup` 右上角支持点击 **「↓ 规则库」** 从本仓库热更新最新的 `catalog/protocols.conf`（严格限定 `System32\winhttp.dll`、禁用重定向、锁定 TLS 1.2+ 与引擎/HID 规则沙箱校验），合并规则 PR 后老用户无需重装主程序即可生效。
- 增强声明式引擎（`hid_query` / `hid_feature`）常用字段：
  - `tx_hex` / `tx2_hex`：发送的一步或两步报文（含 Report ID）
  - `match_offset` + `match_hex`（支持 `??` 通配符）或 `match_value`：多字节响应头校验（自动兼容 Windows 无报告号通道的前导 `0x00`）
  - `bat_offset` / `bat_mask` / `bat_shift` / `bat_format`（`u8` / `u16le` / `u16be`） / `bat_invert`（按位取反解码） / `bat_min` / `bat_max`
  - `online_offset` / `online_value`：设备在线状态字节过滤
  - `chg_offset` / `chg_mask` / `chg_value`（配 `tx2_hex` + `match2_hex` 可做独立第二步查充电）
  - `delay_ms` / `read_retries` / `checksum`（`compx` / `xor` / `sum8` / `neg_sum8`）
- 支持的 23 套 2.4G HID 引擎（按品牌知名度排序）：
  `hidpp20`、`razer`、`razer_headset`、`steelseries_headset`、`steelseries_mouse`、`hyperx_headset`、`corsair_headset`、`asus_rog`、`sony_pad`、`sony_inzone`、`switch_pro`、`gamesir_24g`、`betop_24g`、`hid_query`、`hid_feature`、`mchose_v3`、`mchose_legacy`、`bytech_mouse`、`bytech_8k`、`rapoo_24g`、`leadjoy_zhiwan`、`rawm`、`hid_std_batt`。
- BLE 侧信道引擎（仅 BLE 版）：`ble_krly`、`ble_keylinker`、`ble_gatt_batt`。

## 3. 本地编译约定

Windows 10/11 + MinGW-w64 `g++`（C++20）直接运行 `build.bat`。提交代码时请保持：
- 零第三方 DLL 依赖（`-static`）。
- 不引入 `<iostream>`、`<sstream>`、异常/RTTI、`std::thread`/`std::mutex`（请用 `src/core/win_sync.hpp`）、Direct2D/D3D11 或 `AttachThreadInput`。
- 在 `-Wall -Wextra -fno-exceptions -fno-rtti` 下保持 0 警告。
