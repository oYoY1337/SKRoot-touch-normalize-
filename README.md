# SKRoot Pro 触屏身份归一化内核模块

本仓库为 **SKRoot Pro 内核模块**（`skroot-touch-normalize/`），当前唯一版本：**1.0**。

详细说明：[`skroot-touch-normalize/README.md`](skroot-touch-normalize/README.md)

## 核心能力（1.0）

- 内核 `input_dev` 身份（`id`、`name/phys/uniq`、能力位图）对齐内置 `touchpanel`，多个匹配 `input_dev` 全部处理；
- `input_register_device` 前置钩子 + 200ms 轮询兜底；
- **USB 枚举隐藏**：`filldir64`/`filldir` 过滤目标 USB 节点 inode + 拦截 `usbdev_open` 返回 `-ENOENT`，让 `UsbManager` / usbfs 看不到目标 USB 设备，触摸继续经 `usbhid` -> `/dev/input` 正常上报；
- 默认不写 `/data/local/tmp` 日志并清理旧日志；
- 可选编译宏：`TOUCH_NORM_HIDE_USB`（默认 1）、`TOUCH_NORM_MERGE_ABS`（默认 0）、`TOUCH_NORM_STRIP_BUILTIN`（默认 0）。

## 下载与构建

- 下载唯一版本：[Releases / v1.0](https://github.com/oYoY1337/SKRoot-touch-normalize-/releases/tag/v1.0)（`module_touch_normalize-v1.0.zip`），或 `skroot-touch-normalize/dist/module_touch_normalize-v1.0.zip`。
- 构建：Android NDK r26d+ 与 SKRoot Pro `kernel_module_kit`（`../../kernel_module_kit` 指向 SDK），在 `skroot-touch-normalize/jni` 下执行 `ndk-build -j8`。

## 许可

GPL-3.0（见 `LICENSE`）。
