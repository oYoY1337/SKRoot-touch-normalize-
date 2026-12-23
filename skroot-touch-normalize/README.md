# SKRoot 外接触摸屏身份归一化模块

SKRoot Pro 内核模块：在 Android 输入读取器（InputReader）读取之前，把外接 USB HID 触摸屏（默认 `222A:0001`）的 `input_dev` 身份改成内置 `touchpanel` 的身份。

> 仅供自有设备/授权测试环境使用。

## 功能

- 通过 SKRoot SDK 的 BTF 接口解析 `struct input_dev` 字段偏移，遍历内核 `input_dev_list`；
- 找到内置 `touchpanel` 和外接 `222a:0001`（v1.4.0 起所有匹配的 input_dev 全部处理）；
- 复制内置屏的 `id`（bus/vendor/product/version）、`name/phys/uniq` 指针；
- 复制能力位图 `propbit`、`evbit`、`keybit`、`mscbit`（v1.4.0 起**新增 `absbit` 与完整 `absinfo` 数组复制**，轴范围/分辨率同步对齐）；
- `input_register_device` 前置钩子：新的 USB 触摸屏注册前就地修改（v1.4.0 前置钩子同样复制 `absbit`/`absinfo`）；
- 保留 200ms 轮询作为兜底（循环约 10 分钟后退出）；
- v1.4.0 起**默认不再向 `/data/local/tmp` 写日志文件**，并清理旧版本遗留的 `touch_normalize.log`（设 `TOUCH_NORM_FILE_LOG=1` 可重新开启调试日志）。

## 版本

- v1.2.0 / v1.2.1：开机扫描 + 热插拔轮询，已实测（`IsExternal:false`，`Classes/Sources/KeyLayout` 同内置）。
- v1.3.0：增加 `input_register_device` 前置钩子（尚未广泛实机验证）。
- v1.4.0：补齐 `ABS=` 位图与 `absinfo` 轴参数对齐（含前置钩子）；修复只处理最后一个匹配外接设备的问题；默认关闭文件日志并清理旧日志；新增可选 `TOUCH_NORM_STRIP_BUILTIN` 开关（默认 0）。**本版本尚未实机验证。**

## 关于 `TOUCH_NORM_STRIP_BUILTIN`（减少触摸设备数量）

`InputManager.getInputDeviceIds()` 的个数取决于 InputReader 打开的 evdev 节点数。默认情况下外接屏与内置屏仍是两个内核 `input_dev` 实例，所以列表里会有两个设备。

把 `module_touch_normalize.cpp` 顶部宏改为（或编译时加 `-DTOUCH_NORM_STRIP_BUILTIN=1`）：

```cpp
#define TOUCH_NORM_STRIP_BUILTIN 1
```

开启后：当内置屏和已归一化的外接屏同时存在时，模块会清空内置 `touchpanel` 在内核中的 `evbit/keybit/absbit/relbit`。InputReader 通过 `EVIOCGBIT` ioctl 读到全零位图后会把内置屏当作非输入设备忽略，**系统里只剩外接这一个（已具备内置身份）的触摸设备**，`getInputDeviceIds()` 与 `dumpsys input` 都只剩一个。

**代价**：开启后，**手机原屏用手指触摸不再产生触摸输入**，触摸完全由外接设备提供。默认 `0` 关闭。回退方法：删除模块或关闭开关后重启。

## 下载

- [module_touch_normalize-v1.2.0.zip](dist/module_touch_normalize-v1.2.0.zip)
- [module_touch_normalize-v1.2.1.zip](dist/module_touch_normalize-v1.2.1.zip)
- [module_touch_normalize-v1.4.0.zip](dist/module_touch_normalize-v1.4.0.zip)（v1.4.0，未实机验证）
- Releases 另有 `module_touch_normalize-v1.3.0.zip` 与 `v1.4.0` 预发布。

## 构建

需要 Android NDK r26d（或更高）以及 SKRoot Pro 的 `kernel_module_kit`（取自 SKRoot Pro `src/testModule/kernel_module_kit`）。

```powershell
# 目录布局需满足 ../../kernel_module_kit 指向 SDK
cd jni
ndk-build -j8
# 若要开启隐藏内置触摸能力开关：
# ndk-build -j8 APP_CPPFLAGS=-DTOUCH_NORM_STRIP_BUILTIN=1
# 产物：../libs/arm64-v8a/libmodule_touch_normalize.so
```

模块 ZIP 的根目录只需要 `libmodule_touch_normalize.so`。

## 安装/使用

1. SKRoot Pro 管理器导入 ZIP，安装模块，重启；
2. 保持目标 USB 触摸屏连接后再开机；
3. 用 `adb shell dumpsys input` 验证外接屏的 `Classes/Sources/ABS=/Identifier/Descriptor`；
4. 若需调试日志：编译时加 `-DTOUCH_NORM_FILE_LOG=1` 后日志位于 `/data/local/tmp/touch_normalize.log`（用完建议关闭并删除日志）。

## 已知限制（哪些没改、为什么）

1. **`InputManager.getInputDeviceIds()` 仍可能返回多个设备（默认）**：纯内核 `input_dev` 字段修改不能把两个 evdev 节点合并成一个；默认保留内置屏手指触摸可用。如需只剩一个触摸设备，请开启上面的 `TOUCH_NORM_STRIP_BUILTIN=1`（需接受原屏触摸被忽略）。
2. **`UsbManager` 仍能看到该 USB 设备**：`UsbManager` 走的是 Linux usbfs `/dev/bus/usb/...` 枚举，与 `input_dev` 无关。要在内核中隐藏它必须全局 Hook VFS `getdents64`/`filldir64` 过滤 `/dev/bus/usb` 目录项，崩溃面大且会干扰 Android USB 服务状态判断，因此本模块不做。
3. **`SysfsRootPath` 仍指向 USB**：该路径来自内核设备模型 kobject 父链（`input` 设备挂在 USB interface 下），并且 InputReader 在**打开设备时已缓存**。事后调用 `kobject_move` 改不了已缓存值，且在热拔插时强行移动 kobject 存在 UAF/内核 panic 风险，因此不改。
4. **`Descriptor` 取决于系统版本**：AOSP 中 Descriptor 由 `input_id`/名称/位置或轴能力等哈希得出（不同 Android 版本实现不同）。v1.4.0 已把 `id`、`name`、`phys`、`uniq`、能力位图和 `absinfo` 全部对齐；若 `dumpsys input` 中 Descriptor 仍不同，请以实机输出为准反馈。

## 安全提示

不能保证绕过任何反作弊。v1.3.0 的前置钩子与 v1.4.0 改动尚未实机验证，请先在小号/测试设备上验证，并在 SKRoot 中开启「开机失败保护」以便回退。
