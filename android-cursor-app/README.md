# HID 光标（android-cursor-app）

配套 esp32-keymapper stealth 固件 **2026122005+** 的「不暴露 vendor 接口」光标通道。

## 原理

- 板子只有 **1 个 HID 接口（触摸屏）**，描述符、字符串、端点、VID/PID 都和纯 stealth 完全一样，没有 0xFF 厂商接口。
- 板端在 `tud_hid_get_report_cb` 里额外应答一个 **不写进描述符的隐藏 Feature Report（Report ID `0x20`）**——只响应主机的 `GET_REPORT(Feature)` 控制请求，不增加接口/端点，枚举结果看不出差别。回调缓冲 8 字节：`[0] flags(bit0 显示, bit1 按下) [1..2] x 小端 [3..4] y 小端 [5] seq [6] 0xC5 [7] ver=1`；**主机收到的回应最前面还有 1 字节 Report ID 0x20（TinyUSB 自动补），共 9 字节**。
- 本 App 用 `UsbDeviceConnection.controlTransfer(0xA1, 0x01, 0x0300|0x20, 0, buf, 9, 100)` 每 ~16 ms 轮询一次（**不 claim 接口、不碰 vendor bulk**，内核 hid 驱动仍照常管触摸屏）：`buf[0]==0x20`，`flags=buf[1]`，x=buf[2..3]，y=buf[4..5]，`buf[7]==0xC5`，`buf[8]==1`。这次读取同时当作板端 `cursor_requested` 的心跳——板子 3 秒收不到轮询会自动把 `cursor_enabled` 关掉。
- 拿到 `flags/x/y` 后在本 App 的前台服务里用 `TYPE_APPLICATION_OVERLAY` 全屏透明层画箭头（`FLAG_NOT_FOCUSABLE | FLAG_NOT_TOUCHABLE`，alpha 0.75，Android 12+ 触控可穿透）。光标的位置/按下状态和触控输出还是板端说了算，本 App 只负责画。

## 编译

和 `android-app/build.sh` 用同一套 SDK 工具（JDK 17 + Android SDK platform 34 + build-tools 34.0.0）：

```bash
cd android-cursor-app
./build.sh            # → build/hid-cursor.apk
# SDK 不在 ../.tools/android 时：
ANDROID_SDK=/c/Android/Sdk ./build.sh
```

`build.sh` 需要 `aapt2 / javac / d8 / zipalign / apksigner / keytool`。没装 SDK 的 Windows 机器可以直接用 Android Studio 新建空工程把 `src/` 与 `AndroidManifest.xml` 拷进去（包名 `com.diy.hidcursor`，minSdk 26，target 34）。

## 使用

1. 装 APK → 打开 → 「1. 授予悬浮窗权限」→ 「2. 启动光标服务」。
2. 插上板子（stealth 默认 `222A:0001`，只有 1 个 HID 接口）→ 第一次会弹 USB 授权（不是 vendor 接口那种，就是普通 USB 设备权限）→ 允许。
3. 在游戏里按板子上的光标呼出键（默认 `` ` ``，可在网页/官方 APP 配置的呼出键）→ 箭头出现；再按隐藏。颜色变绿=按下（光标点击/射击由板端输出）。
4. 光标隐藏/3 秒没轮询/拔线 → 箭头自动消失。

> 注意：本 App 只做「画光标」。官方 APP（`com.hyc.computer`）的键位编辑/检测/官方悬浮箭头需要 USB 厂商接口，`STEALTH_APP_BRIDGE=1` 才可用；用本通道时把 `STEALTH_APP_BRIDGE` 留 0（2026122005 默认）。

## 已编译产物（2026-12-20，v1.2）

- `dist/hid-cursor.apk` — 16,588 字节，`com.diy.hidcursor` v1.2（versionCode 3，minSdk 26，targetSdk 34），SHA-256 `E7F6ACBF8A3A7EF0B52D029A6CC91AFF099FC78BC4C4157AE94150DFFB55F853`
- **v1.1 修了 GET_REPORT 解析**：HID 回應最前面有 1 字节 Report ID（0x20，TinyUSB 自动补），App 之前按 8 字节读、把 0x20 当成 flags → bit0=0 → 箭头永远不显示；而且 wLength=8 时板端回调只收到 len=7、直接返回 0（主机只拿到 1 字节 ID）。现在读 **9 字节**并校验 `buf[0]==0x20 / buf[7]==0xC5 / buf[8]==1`；logcat tag `HidCursor`（USB opened / GET_REPORT ok flags=… / bad reply n=…）。
- **v1.2（「根本没有 USB 连接」）**：Android 14 的 `connectedDevice` 前台服务类型要求至少一项运行时前提（CHANGE_NETWORK_STATE / CHANGE_WIFI_STATE / …），缺了会在 `startForeground` 抛 SecurityException → 服务立刻崩，连 USB 授权弹窗都不会出现。manifest 加了 `CHANGE_NETWORK_STATE` + `CHANGE_WIFI_STATE`（普通权限，安装即授予）；`startForeground` 包了 try/catch 并 logcat；主页 onResume 会显示 **USB：看到 <deviceName>（已授权/未授权）** 或 **没看到 222A:0001 设备**。
- 签名：debug keystore，APK Signature Scheme **v2**（ApkVerifier: verified=true）；`resources.arsc` 保持 STORED + 4 字节对齐
- 构建方式：本机没有 Android SDK，用 **JDK 17**（Tsinghua Adoptium zip）+ **robolectric android-all:14-robolectric-10818077** 当 `android.jar`（内含类与 resources.arsc）+ **aapt2 8.7.3-12006047**（windows jar，Aliyun Google Maven）+ **r8 8.7.18** 的 D8 + **apksig 8.0.2** 的 ApkSigner（`signer/Sign.java`）。脚本：`build-offline.ps1`；有完整 SDK 时仍可用 `build.sh`。
- 安装：`adb install -r android-cursor-app/dist/hid-cursor.apk`
