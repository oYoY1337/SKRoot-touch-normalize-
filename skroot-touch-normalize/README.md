# SKRoot 外接触摸屏身份归一化与 USB 枚举隐藏模块

SKRoot Pro 内核模块（当前版本 **v1.5.0**，ID32 `7c3b2d9e4f5a6b7c8d9e0f1a2b3c4d5e`）。

> 仅供自有设备/授权测试研究使用。v1.5.0 尚未实机验证，请先开启 SKRoot「开机失败保护」在小号/测试设备上验证。

## v1.5.0 功能

1. **内核 `input_dev` 身份对齐**：把外接 USB HID 触摸屏（默认 VID:PID `222A:0001`）的 `id`、`name/phys/uniq` 和 `propbit/evbit/keybit/mscbit` 位图改成内置 `touchpanel` 的值；所有匹配的 `input_dev` 全部处理（修复旧版只改最后一个的漏改问题）。
2. **`input_register_device` 前置钩子 + 200ms 轮询兜底**：热插拔注册前就地修改，尽量在 InputReader 打开前完成。
3. **USB 枚举隐藏（针对 `UsbManager` / usbfs 检测）**（`TOUCH_NORM_HIDE_USB=1` 默认开启）：
   - 在内核 `filldir64` 与 `filldir` 上按目标 USB 字符设备节点的 **inode 号**精确过滤，使 `/dev/bus/usb/BBB/DDD` 目录列表里看不到该节点；
   - 同时拦截 `usbdev_open`，对目标 inode 返回 `-ENOENT`，防止 UsbHostManager 的 inotify 监听到创建事件后直接按文件名打开设备；
   - 因触摸报告走的是内核 `usbhid` 驱动与 `/dev/input/eventX`（evdev），**不经过 usbfs / usbdev_open**，所以隐藏 USB 设备不影响触摸数据上报给 Android；
   - 内置屏手指触摸与热插拔刷新逻辑自动维护 inode 列表（模块启动后才枚举完成的 USB 设备也会每秒刷新一次隐藏）。
4. **可选 `TOUCH_NORM_MERGE_ABS`**（默认 0）：设为 1 时把 `absbit` 对齐内置，并只为新增位图位填充内置 `absinfo`，**保留外接原有轴的 min/max**，避免坐标范围被覆盖导致落点缩放错位。
5. **可选 `TOUCH_NORM_STRIP_BUILTIN`**（默认 0）：设为 1 时在外接屏就位后清空内置 `touchpanel` 的输入位图让 InputReader 忽略内置屏，使 `InputManager.getInputDeviceIds()` 只剩一个触摸设备（**代价：原屏手指触摸不再生效**）。
6. **默认不写 `/data/local/tmp` 日志**：默认只输出 stdout 并删除旧版本遗留的 `touch_normalize.log`（调试可编译加 `-DTOUCH_NORM_FILE_LOG=1`）。

## 下载

- [module_touch_normalize-v1.5.0.zip](dist/module_touch_normalize-v1.5.0.zip)（最新，预发布未实机验证）
- [module_touch_normalize-v1.2.1.zip](dist/module_touch_normalize-v1.2.1.zip)（旧实测稳定版）
- Releases 提供各版本打包下载。

## 构建与编译开关

需要 Android NDK r26d+ 与 SKRoot Pro `kernel_module_kit`（`../../kernel_module_kit` 指向 SDK）：

```sh
cd jni
ndk-build -j8
# 如需开启隐藏内置触摸能力开关：
# ndk-build -j8 APP_CPPFLAGS=-DTOUCH_NORM_STRIP_BUILTIN=1
# 如需同时对齐 ABS= 位图（保留外接位置轴范围）：
# ndk-build -j8 APP_CPPFLAGS=-DTOUCH_NORM_MERGE_ABS=1
```

模块 ZIP 根目录只需 `libmodule_touch_normalize.so`。

## 安装与验证

1. SKRoot Pro 管理器导入 ZIP、安装并重启，开机前保持目标 USB 触摸屏连接；
2. 验证 `input` 层：`adb shell dumpsys input`（外接屏 Identifier/Classes/Sources/IsExternal 应与内置一致）；
3. 验证 USB 隐藏：在任意 App（或游戏自身 API）调用 `UsbManager.getDeviceList()`，目标 `222a:0001` 不应再出现；`adb shell ls /dev/bus/usb/001`（用对应 bus 号）也看不到该节点；
4. 验证触摸可用：确认外接触控板仍能在游戏内正常落点与滑动（触摸走 usbhid/evdev 不受影响）。

## 已知边界（内核层能解决与不能解决的）

- 仍改变不了游戏内的**触控轨迹/时序行为特征**（采样间隔、压力分布、鼠标视角转动曲线等），这部分取决于固件映射算法；
- `SysfsRootPath` 由内核 kobject 父链与 InputReader 打开时缓存决定（若 InputReader 在前置钩子生效前已缓存路径，仍需实机确认）；
- `usbdev_open` 若在未开 `KALLSYMS_ALL` 的内核里符号不可见，会自动降级为仅靠 `filldir` 目录隐藏；
- 不保证绕过所有反作弊，务必开启开机失败保护并先在小号测试。
