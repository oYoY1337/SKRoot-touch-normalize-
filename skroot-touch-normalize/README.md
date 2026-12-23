# SKRoot 外接触摸屏身份归一化与 USB 枚举隐藏模块

SKRoot Pro 内核模块（当前版本 **1.0**，ID32 `7c3b2d9e4f5a6b7c8d9e0f1a2b3c4d5e`）。

> 仅供自有设备/授权测试研究使用。请先在测试设备上验证，并在 SKRoot 中开启「开机失败保护」以便回退。

## 功能（1.0）

1. **内核 `input_dev` 身份对齐**：把外接 USB HID 触摸屏（默认 VID:PID `222A:0001`）的 `id`、`name/phys/uniq` 和 `propbit/evbit/keybit/mscbit` 位图改成内置 `touchpanel` 的值；所有匹配的 `input_dev` 全部处理。
2. **`input_register_device` 前置钩子 + 200ms 轮询兜底**：热插拔注册前就地修改，尽量在 InputReader 打开前完成。
3. **USB 枚举隐藏（针对 `UsbManager` / usbfs 检测）**（`TOUCH_NORM_HIDE_USB=1` 默认开启）：
   - 在内核 `filldir64` 与 `filldir` 上按目标 USB 字符设备节点的 **inode 号**精确过滤，使 `/dev/bus/usb/BBB/DDD` 目录列表里看不到该节点；
   - 同时拦截 `usbdev_open`，对目标 inode 返回 `-ENOENT`，防止 UsbHostManager 的 inotify 监听到事件后直接按文件名打开设备；
   - 触摸报告走内核 `usbhid` 驱动与 `/dev/input/eventX`（evdev），不经过 usbfs / `usbdev_open`，因此隐藏 USB 设备不影响触摸上报；
   - 后台每秒自动刷新目标 USB inode 列表（后插上的设备也会自动进入隐藏）。
4. **可选 `TOUCH_NORM_MERGE_ABS`**（默认 0）：设为 1 时把 `absbit` 对齐内置，并只为新增位图位填充内置 `absinfo`，保留外接原有轴的 min/max，不破坏坐标缩放。
5. **可选 `TOUCH_NORM_STRIP_BUILTIN`**（默认 0）：设为 1 时清空内置 `touchpanel` 的输入位图让 InputReader 忽略内置屏，使 `InputManager.getInputDeviceIds()` 只剩一个触摸设备（代价：原屏手指触摸不再生效）。
6. **默认不写 `/data/local/tmp` 日志**：只输出 stdout 并清理旧版本遗留的 `touch_normalize.log`（调试可编译加 `-DTOUCH_NORM_FILE_LOG=1`）。

## 下载

- Release `v1.0`：`module_touch_normalize-v1.0.zip`
- 仓库内副本：`skroot-touch-normalize/dist/module_touch_normalize-v1.0.zip`

## 构建与编译开关

需要 Android NDK r26d+ 与 SKRoot Pro `kernel_module_kit`（`../../kernel_module_kit` 指向 SDK）：

```sh
cd jni
ndk-build -j8
# 可选开关示例：
# ndk-build -j8 APP_CPPFLAGS=-DTOUCH_NORM_MERGE_ABS=1
# ndk-build -j8 APP_CPPFLAGS=-DTOUCH_NORM_STRIP_BUILTIN=1
```

模块 ZIP 根目录只需 `libmodule_touch_normalize.so`。

## 安装与验证

1. SKRoot Pro 管理器导入 ZIP、安装并重启，开机前保持目标 USB 触摸屏连接；
2. `adb shell dumpsys input` 检查外接屏 Identifier/Classes/Sources/IsExternal 是否与内置一致；
3. 检查游戏/App 调 `UsbManager.getDeviceList()` 是否已看不到目标 `222a:0001`，并确认游戏内外接触控仍正常落点与滑动。

## 已知边界

- 内核层改的是设备身份与 USB 枚举可见性，**触控轨迹/时序行为特征**（视角曲线、采样节拍、压力时序分布）取决于外设映射固件本身；
- `SysfsRootPath` 由内核 kobject 父链与 InputReader 打开时缓存决定；
- 若内核未开 `KALLSYMS_ALL` 导致 `usbdev_open` 符号不可见，会自动降级为仅靠 `filldir` 目录隐藏；
- 不保证绕过所有反作弊，务必开启开机失败保护并先在测试设备/小号验证。

## 许可

GPL-3.0（见仓库根目录 `LICENSE`）。
