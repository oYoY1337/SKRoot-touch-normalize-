# SKRoot Pro 触屏身份归一化内核模块

本仓库为 **SKRoot Pro 内核模块**（`skroot-touch-normalize/`）。
模块源码与详细说明：[`skroot-touch-normalize/`](skroot-touch-normalize/README.md)

## 模块功能（最新 v1.4.0）

在 Android InputReader 读取输入设备之前，把外接 USB HID 触摸屏（默认匹配 VID:PID `222A:0001`）的 `struct input_dev` 身份归一化为手机内置 `touchpanel`：

- 通过 SKRoot SDK 的 BTF 接口解析 `struct input_dev` 字段偏移，遍历内核 `input_dev_list`；
- 复制内置屏的 `id`、`name/phys/uniq` 指针；
- 复制能力位图 `propbit`、`evbit`、`keybit`、`mscbit`，以及（v1.4.0 新增）**`absbit` 与完整 `absinfo` 轴参数**；
- 处理所有匹配的 `input_dev`（修复旧版只改最后一个匹配项的问题）；
- `input_register_device` 前置钩子 + 200ms 轮询兜底；
- 默认不再向 `/data/local/tmp` 写调试日志（清理旧日志，保留编译开关 `TOUCH_NORM_FILE_LOG`）；
- 可选 `TOUCH_NORM_STRIP_BUILTIN`（默认关闭）：开启后让 InputReader 忽略内置触摸能力，使 `getInputDeviceIds()` 只剩一个触摸设备（代价是原屏手指触摸不再生效）。

## 目录与下载

- `skroot-touch-normalize/module_touch_normalize.cpp`：模块源码
- `skroot-touch-normalize/jni/`：NDK 构建脚本
- `skroot-touch-normalize/dist/`：模块 ZIP（v1.2.0、v1.2.1、v1.4.0）
- GitHub Releases：`v1.2.1`、`v1.3.0`、`v1.4.0`（预发布，未实机验证）

## 构建

需要 Android NDK r26d+ 与 SKRoot Pro `kernel_module_kit`（取自 SKRoot Pro `src/testModule/kernel_module_kit`）。

```sh
cd skroot-touch-normalize/jni
ndk-build -j8
# 开启 TOUCH_NORM_STRIP_BUILTIN：
# ndk-build -j8 APP_CPPFLAGS=-DTOUCH_NORM_STRIP_BUILTIN=1
```

模块 ZIP 根目录只需放入 `libmodule_touch_normalize.so`。

## 已知限制摘要

- `UsbManager` 仍可见 USB 设备、`SysfsRootPath` 仍指向 USB（涉及 usbfs 枚举与设备模型父链/打开时缓存，内核侧强改风险高，未做；详细原因见模块 README）。
- `Descriptor` 在不同 Android 版本哈希输入不同，已全部对齐身份与位图，最终以实机 `dumpsys input` 为准。

## 许可

GPL-3.0（见 `LICENSE`）。
