# ESP32-S3 外接触摸屏 stealth 改版

> 基于 `esp32-keymapper` 的改版，仅供自有设备与授权测试研究使用。

本项目的目标：让键鼠通过 ESP32-S3（S3-B 开发板）变成手机上的 USB HID 触摸屏，同时外接触摸屏的设备身份、报告描述符、上报节拍和落点轨迹都尽量接近手机内置触摸屏。

本改版主要按 **S3-B 单板 + Windows `keymapper-pc`（经 USB 串口 COM 口发送键鼠帧）** 使用；原始工程里的 S3-A 双板、Android APP 源码仍然保留，但 `STEALTH_MODE=1` 时 USB 厂商接口不再暴露，手机 APP 无法连接，键位请通过板载网页修改。

## 改版内容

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

### 2. 落点与轨迹随机化

- `common/mapper/mapper.c`：
  - 圆形落点偏移改为二维高斯采样（σ ≈ 0.42R）；
  - 每次按下随机 reach 0.90–1.00；
  - 有 hand 轨迹模型时，以 `hand_segment` / `hand_at` 的真实轨迹为底座，再叠加摇杆角度/半径抖动；
- `common/mapper/joystick_motion.c`（移植并改为纯 C）：
  - 默认参数：运动角度抖动 ±12°、半径抖动 ±5%；到位后保持角度抖动 6°、半径抖动 3%；
  - 间隔 20–50ms、转向耗时 50–90ms、到位后抖动间隔 20–50ms、过渡 24–72ms；
  - 内部使用 xorshift32，叠加约 ±0.25% 半径的微颤。

### 3. 板载网页

- `touch-side/web/CHY.html`、`profile.js`、`hand.js` ，`<html lang="zh-Hans">`，页面标题为「键鼠映射」；
- 键位配置与手型编辑都在网页内完成，不再依赖手机 APP；
- `web.c` 增加 `/` 到 `get_html` 的显式路由，并保留 `/CHY.html`、`/api/info` 等路由。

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

## 目录

- `touch-side/`：S3-B 固件（stealth 模式、HID 描述符与报告、热点网页）；
- `common/mapper/`：映射算法、`hand` 手型轨迹、`joystick_motion` 摇杆轨迹；
- `input-side/`、`android-app/`、`windows-app/`、`tools/`、`tests/`、`touch-test/`：原工程保留代码，本改版不依赖 S3-A 和 Android APP；
- `LICENSE`：GPL-3.0。

## 已知限制

- 本固件只做 USB 描述符、报告节拍与轨迹层面的伪装，无法改变 Android 对 USB 外接设备的枚举结果；
- 不能保证绕过任何反作弊检测；请先在小号/测试设备上验证。
