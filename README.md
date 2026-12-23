# SKRoot Pro 触屏身份归一化内核模块

本仓库为 **SKRoot Pro 内核模块**（`skroot-touch-normalize/`）。

模块源码与详细说明：[`skroot-touch-normalize/`](skroot-touch-normalize/README.md)

## 最新版本 v1.5.0（预发布，未实机验证）

- 内核 `input_dev` 身份（`id`、`name/phys/uniq`、能力位图）对齐内置 `touchpanel`，支持多个匹配 `input_dev` 全部处理；
- `input_register_device` 前置钩子 + 200ms 轮询兜底；
- **新增 USB 枚举隐藏**：通过 `filldir64`/`filldir` 过滤目标 USB 节点 inode + 拦截 `usbdev_open` 返回 `-ENOENT`，让 `UsbManager` / usbfs 看不到该 USB 设备，而触摸继续经 `usbhid` -> `/dev/input` 正常上报；
- 默认不写 `/data/local/tmp` 调试日志并清理旧日志；
- 可选宏：`TOUCH_NORM_HIDE_USB`（默认 1）、`TOUCH_NORM_MERGE_ABS`（默认 0）、`TOUCH_NORM_STRIP_BUILTIN`（默认 0，开启后隐藏内置触摸输入源，只剩外接一个触摸设备，代价是原屏手指触摸失效）。

## 下载

- Releases：`v1.5.0`（最新预发布）、`v1.4.0`、`v1.3.0`、`v1.2.1`（旧实测稳定版）
- 仓库内副本：`skroot-touch-normalize/dist/`

## 构建

需要 Android NDK r26d+ 与 SKRoot Pro `kernel_module_kit`（`../../kernel_module_kit` 定位 SDK）：

```sh
cd skroot-touch-normalize/jni && ndk-build -j8
```

## 许可

GPL-3.0（见 `LICENSE`）。
