# ESP32-S3 外接触摸屏 stealth 改版

> 基于 `esp32-keymapper` 的改版，仅供自有设备与授权测试研究使用。

本项目的目标：让键鼠通过 ESP32-S3（S3-B 开发板）变成手机上的 USB HID 触摸屏，同时外接触摸屏的设备身份、报告描述符、上报节拍、落点轨迹和触控板侧内核身份都尽量接近手机内置触摸屏。配套的 `skroot-touch-normalize/` 是一个 SKRoot Pro 内核模块。

本改版主要按 **S3-B 单板 + Windows `keymapper-pc`（经 USB 串口 COM 口发送键鼠帧）** 使用；原始工程里的 S3-A 双板、Android APP 源码仍然保留。`STEALTH_MODE=1` 时默认 **`STEALTH_APP_BRIDGE=1`**（2026122006 改回）：保留 0xFF 厂商接口 + `app_task`，**官方 APP（com.hyc.computer）可以照常连接**（键位编辑/官方悬浮光标/检测）。另外 `STEALTH_HID_CURSOR=1` 的隐藏 Feature Report 通道也还在（配 `android-cursor-app/`）。想要最干净的纯触摸屏人格（单 HID 接口、无 vendor 接口）把 `stealth.h` 的 `STEALTH_APP_BRIDGE` 改 0。

## 改版内容

### 0. 已同步上游新版（origin/main `f38996a`，2026-12-19）

2026-12-20 合并了原作者 2026-12-17 ~ 2026-12-19 的 9 个提交，冲突按「上游新算法 + 本改版 stealth 补丁」解决：

- **拟真 360° 轮盘**：不规则曲线（弹弓弧／贝塞尔／S 摆线／涡旋／混合随机）、动态变速、持续斜跑角度游走、延迟抬手（`hold_ms`）；轮盘分档 `JOY_CLASSIC / JOY_CRISP / JOY_NATURAL / JOY_DEEP`，默认 `JOY_NATURAL`
- 按下方向键后卡屏与转视角不动的修复：柔性椭圆安全包络墙、iOS 单键双指接力、三指防卡视角默认关闭（保留垫底键）
- 手机连接自动恢复（`phone_link.h`）：开机先干净断开再接，长时间没连上或触控送不出去时自动重接；网页显示手机实际收到的触控报告数
- S3-A 键鼠识别修复（左 Ctrl 锁死、非 Boot 键鼠、随机 ID 撞驱动）；Windows 1.3.5 烧录一律从 0x0 写完整固件；Safari 图标请求返回 204 等
- 固件版本号 `FW_BUILD = 2026122002`（合入 stealth 改版后的版本；上游原版为 2026121910）
- 2026122003：新增 `STEALTH_APP_BRIDGE`（默认 1）——恢复厂商接口 + `app_task` 后官方 APP 可连，**游戏光标加回来了**（APP 悬浮箭头 / 呼出键 / 光标灵敏度照旧）；代价是描述符多一个 0xFF 厂商接口，不再是纯触摸屏
- 2026122004：移植 Misaka-Ahoge `TouchHid.h` 的触点治理（Contact ID 冷却 50 ms、抬手↔新按下 ≥5 ms、按键抬起→新视角按下 ≥15 ms）+ 小 ring-buffer 触点 trace（`#KMTRACE ON/OFF/CLEAR/DUMP`，`tools/km_trace.ps1`）
- 2026122005：新增**不暴露 vendor 接口的光标通道**——HID 隐藏 Feature Report（ID 0x20，只增加 GET_REPORT 应答，描述符/接口/端点不变）+ 配套 App `android-cursor-app/`；`STEALTH_APP_BRIDGE` 默认改回 0（纯单 HID 接口）。
- 2026122006：`STEALTH_APP_BRIDGE` 默认改回 **1** —— 官方 APP 的连接/键位编辑/官方悬浮光标加回来（同时放弃「单 HID 接口」的纯 stealth；`STEALTH_HID_CURSOR` 通道仍在）。
- **2026122002 修疾跑卡屏**：`STEALTH_MODE` 的 Android 模式强制用单指视角（`LOOK_SINGLE`），不用上游新版默认的「双指接力」。接力时轮盘指 + 两根视角指同时在屏 = 3 指；按 Shift 疾跑把轮盘指快速推到奔跑钮时位移超过 24 px touchSlop，Android 三指手势会拦截并下发 ACTION_CANCEL → 卡屏（host 模拟：双指接力按 Shift 后 10~30 ms 出现 11 ms 三指重叠，期间轮盘指移动约 30 px；单指后全程 ≤2 指）
- 原版新增的网页文案与界面已同步做繁体→简体转换（`CHY.html`、`hand.js`、`profile.js`）

### 1. USB HID 外接触摸屏 stealth 模式

默认 `STEALTH_MODE=1`，定义在 `touch-side/main/stealth.h`。

- 只暴露一个 HID 触摸屏接口，去掉 0xFF 厂商接口和 bulk 端点；
- 不识别私有厂商控制请求 `0x4E / 0x4D / 0x44`；
- 固定 USB 身份，不再每次上电随机轮换：
  - VID：`0x222A`
  - Android PID：`0x0001`；iOS PID：`0x0020`
  - 厂商字符串：`ILITEK`
  - 产品字符串：`ILITEK Multi-Touch Screen`
  - bcdDevice：`0x0100`
  - 序列号：`STEALTH_SERIAL` 为空时使用芯片 MAC 的 12 位十六进制（固定，不再是随机 `B-` 序列号）
- 触摸报告：
  - 移植 5 指描述符，每指 9 字节：flags（Tip | InRange）、Contact ID（0–255）、X、Y、压力、宽度、高度；
  - 每份报告末尾带 16 位 scan time（单位 100µs）和 Contact Count，总长 48 字节；
  - feature report id 2 返回 5；
  - Contact ID 从 0–15 的空号池随机分配；
  - 新触点的压力在 112–167 范围内随机，之后做一阶平滑（3/4 旧值 + 1/4 新值）；宽度/高度在 8–11 间偶发变化；
  - 扫描节拍默认 8ms（可在 4–16ms 范围内变化），约 ±1ms 抖动，约 1/64 概率跳一拍；有手指时每拍都发报告（包括无变化的重复报告）；
- 映射算法随机源使用硬件随机数（xoshiro128** + `esp_fill_random`）。

### 2. 落点与随机源

- 映射层随机源（`ESP_PLATFORM` 下）换成硬件真随机数：`esp_fill_random` 播种的 xoshiro128**（`mapper_seed()`）；电脑端测试仍沿用原来的 LCG，结果可复现；
- 圆形落点偏移改为二维高斯采样（σ ≈ 0.42R，截断在 0.98R 内），落点聚在中心而不是把圆盘铺满；
- 随机时间改用两次均匀取样的平均（三角分布），均值附近的时长更常见；
- 摇杆轨迹使用上游新版的「拟真 360° 轮盘」模型（见第 0 节）。旧版叠加的 JoystickMotion 移植（`joystick_motion.c/h`）已被上游新模型取代，本次合并将其移除；USB 描述符、报告节拍、压力/宽高随机、硬件随机数等 stealth 改动全部保留。

### 3. 板载网页

- `touch-side/web/CHY.html`、`profile.js`、`hand.js` ，`<html lang="zh-Hans">`，页面标题为「键鼠映射」；
- 键位配置与手型编辑都在网页内完成，不再依赖手机 APP；
- `web.c` 增加 `/` 到 `get_html` 的显式路由，并保留 `/CHY.html`、`/api/info` 等路由。

### 4. SKRoot touch-normalize 模块

源码和说明见 [`skroot-touch-normalize/`](skroot-touch-normalize/README.md)。

- 通过 BTF 解析 `struct input_dev` 偏移，遍历 `input_dev_list`；
- 找到内置 `touchpanel` 和外接 `222a:0001` 触摸屏；
- 复制内置屏的 `id`、`name/phys/uniq` 及 `propbit/evbit/keybit/mscbit` 位图（不复制 `absbit/absinfo`）；
- v1.3.0 增加 `input_register_device` 前置钩子，热插拔时在注册前就修改；
- 现有实测（v1.2.0）：外接屏 `Classes: KEYBOARD | TOUCH | TOUCH_MT`、`Sources: KEYBOARD | TOUCHSCREEN`、`IsExternal:false`、`UniqueId` 空、`KeyLayoutFile: Generic.kl`，与内置 `touchpanel` 一致。

版本下载见仓库 Releases：

- [module_touch_normalize-v1.2.1.zip](https://github.com/oYoY1337/SKRoot-touch-normalize-/releases/download/v1.2.1/module_touch_normalize-v1.2.1.zip)（实测稳定版）
- [module_touch_normalize-v1.3.0.zip](https://github.com/oYoY1337/SKRoot-touch-normalize-/releases/download/v1.3.0/module_touch_normalize-v1.3.0.zip)（预发布：新增 `input_register_device` 前置钩子，尚未实机验证）
- 仓库内副本：`skroot-touch-normalize/dist/module_touch_normalize-v1.2.0.zip`、`module_touch_normalize-v1.2.1.zip`

### 5. 触点治理与触点 trace（2026122004）

**编号冷却 / 动作间隔**（`stealth.h` 可调）：思路取自 Misaka-Ahoge 的 `TouchHid.h`，实现在 `usb.c` 的 stealth 发送器里：

- `STEALTH_CID_REUSE_MS = 50`：一个 Contact ID 的抬手报告真正送出后，50 ms 内不再分配给任何新手指（原来随机 0–15，抬手后下一拍可能又抽到同一个号）；
- `STEALTH_ACTION_GAP_MS = 5`：同一次扫描里既有抬手又有新按下时，这一拍只送抬手，新按下顺延一拍（≥1 个扫描周期 7–16 ms ≥5 ms）；
- `STEALTH_CAMERA_GAP_MS = 15`：按键槽（槽 ≥2，按键/点击类）的抬起送出后 15 ms 内，不让新视角指（槽 1）按下；
- 没有号可用（16 个都在冷却）时该指这一拍先不按、下一拍再试；按下还没送出就放开的手指会收回编号（没上过屏的号不进冷却）。

**触点 trace**：`stealth_trace.c` 里一个 `STEALTH_TRACE_N = 256` 条的环形缓冲（约 2 秒 @125 Hz），只记「真正发出去的」HID 报告：`ms seq 触点数 marks` + 每指 `id,flags,x,y`。`marks`：bit0=这一拍有抬手、bit1=有新按下、bit2=有按下被延后（动作间隔/视角等待/编号冷却）。默认关，串口命令（2,000,000 8N1，keymapper-pc 会独占 COM3，先关掉它）：

```
#KMTRACE ON      开始记录（清空旧记录）
#KMTRACE OFF     停止记录
#KMTRACE CLEAR   清空
#KMTRACE DUMP    打印  #KMT ms seq n marks | id,flags,x,y ...
```

或者用现成脚本：`powershell -ExecutionPolicy Bypass -File tools\km_trace.ps1 -Port COM3 -Action ON`，复现问题后 `-Action DUMP -OutFile trace.txt`。

### 6. 不暴露 vendor 接口的光标通道（2026122005）

- 设备仍是 **单接口 HID 触摸屏**，描述符、VID/PID、字符串一个字没改；没有了 0xFF 厂商接口和 `app_task`。
- 板端 `tud_hid_get_report_cb` 额外应答一个**没写进描述符的 Feature Report（ID `0x20`）**：只响应主机 `GET_REPORT(Feature)` 控制请求（`bmRequestType 0xA1, bRequest 0x01, wValue 0x0300|0x20`），不新增接口/端点，枚举看不出区别。回调缓冲 8 字节：`flags(bit0 显示, bit1 按下) | x lo | x hi | y lo | y hi | seq | 0xC5 | ver=1`（x/y 同官方 APP_CURSOR，0..65535）。**注意 HID 规定 Report ID≠0 的回应开头自动带 1 字节 Report ID（0x20，TinyUSB 补）→ 主机看到的是 9 字节，`wLength` 要 ≥9**；App 1.1 起按 9 字节解析。
- 每次读取同时作为「光标服务在线」的心跳（`app_cursor_enable(true)`）——3 秒不轮询，`cursor_enabled` 自动失效；呼出键/移动/点击逻辑与官方完全共用（`app_cursor_state`）。
- 配套 App 在 [`android-cursor-app/`](android-cursor-app/README.md)：前台服务 + 悬浮窗箭头（不 claim 接口、不走 vendor bulk），每 ~16 ms 轮询一次。用 `android-cursor-app/build.sh` 编 APK（需 Android SDK 34 + JDK 17）。
- 开关：`stealth.h` 的 `STEALTH_HID_CURSOR`（默认 1）；不想要这个 Feature Report 就设 0（那光标就没有了）。`STEALTH_APP_BRIDGE=1` 与它不冲突（届时官方 APP 与 HID 光标都能用，但描述符多厂商接口）。

## 使用流程

### 硬件接线

- 手机通过 USB 线连接 S3-B 的 USB 口，手机会把 S3-B 枚举为 USB 触摸屏；
- 电脑通过 S3-B 的 USB 串口（COM 口）连接，用于 `keymapper-pc` 发送键鼠帧；
- 外接触摸板由手机 USB 供电；不需要 S3-A。

### 烧录与构建

使用 ESP-IDF 5.5.1，在已加载 IDF 环境的终端里：

```sh
idf.py -C touch-side build
```

或在你的 IDE/构建脚本里编译 `touch-side`。本改版使用的 4MB flash 板子示例烧录地址：

- bootloader：`0x0`
- 分区表：`0x8000`
- 应用：`0x10000`

具体以你的板子 flash 容量和 `sdkconfig` 为准。

### 改键位（热点网页）

1. 按一下 S3-B 的 BOOT 键开启热点（蓝灯亮）；
2. 热点名称为 `CHY-` + MAC 地址末四位（例如 `CHY-542D`），默认密码 `chylab123`（NVS 里可能保存过旧密码）；
3. 手机建议开启飞行模式，只打开 Wi‑Fi，连接该热点；
4. 浏览器打开 `http://192.168.4.1/CHY.html`（或根路径 `/`）；
5. 在网页里调整键位、手型，保存即可。

> 手机若同时开着移动数据、VPN 或私人 DNS，网页可能加载失败（ECONNRESET）。
> 单板方案里网页显示「找不到 S3-A」是正常现象；在电脑上打开 `keymapper-pc` 并点击接管后，状态才会变成「映射中」。

### 在手机上启用 stealth 身份归一化

1. 手机安装 SKRoot Pro，并确认「开机失败保护」已开启；
2. 从 Releases 下载 `module_touch_normalize-v1.2.1.zip` 或 v1.2.0（见第 4 节）；
3. SKRoot Pro 管理器导入 ZIP、安装模块；
4. **保持 S3-B 插在手机上**，重启手机；
5. 开机后可用以下命令检查外接屏是否已被归一化：

```sh
adb shell dumpsys input
```

日志（模块调试时）在 `/data/local/tmp/touch_normalize.log`；确认成功后建议删除日志和手机里的 ZIP，并关闭无线调试。

## 目录

- `touch-side/`：S3-B 固件（stealth 模式、HID 描述符与报告、热点网页）；
- `common/mapper/`：映射算法、`hand` 手型轨迹；
- `skroot-touch-normalize/`：配套的 SKRoot Pro 内核模块源码、说明与 dist 模块包；
- `input-side/`、`android-app/`、`windows-app/`、`tools/`、`tests/`、`touch-test/`：原工程保留代码，本改版不依赖 S3-A 和 Android APP；
- `LICENSE`：GPL-3.0。

## 已知限制

- 内核模块只改 `input_dev` 身份；`InputManager.getInputDeviceIds()` 仍会返回两个触摸设备，`UsbManager` 仍能看到该 USB 设备，`SysfsRootPath` 仍指向 USB；
- `Descriptor` 和 `ABS=` 位图仍可能与内置屏不同；
- v1.3.0 的前置钩子尚未在手机上实机验证；
- 本固件只做 USB 描述符、报告节拍与轨迹层面的伪装，无法改变 Android 对 USB 外接设备的枚举结果；
- 不能保证绕过任何反作弊检测；请先在小号/测试设备上验证，并准备「开机失败保护」或卸载模块回退。
