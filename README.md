# SKRoot Pro 触屏身份归一化内核模块

本仓库仅保留 **SKRoot Pro 内核模块**（`skroot-touch-normalize/`），外接触控板固件及其配套工具已移除。
模块源码与说明：[`skroot-touch-normalize/`](skroot-touch-normalize/README.md)

## 模块功能

在 Android InputReader 读取输入设备之前，把外接 USB HID 触摸屏（默认匹配 VID:PID `222A:0001`）的 `struct input_dev` 身份归一化为手机内置 `touchpanel`：

- 通过 SKRoot SDK 的 BTF 接口解析 `struct input_dev` 字段偏移，遍历内核 `input_dev_list`；
- 复制内置屏的 `id`（bus/vendor/product/version）及 `name/phys/uniq` 指针；
- 复制能力位图 `propbit`、`evbit`、`keybit`、`mscbit`（不复制 `absbit`/`absinfo`，避免未初始化轴干扰触摸映射）；
- `input_register_device` 前置钩子：热插拔注册前就地修改，减少被 InputReader 抢先读到旧身份的窗口（v1.3.0 新增）；
- 保留 200ms 轮询兜底，后台循环运行约 10 分钟后自动退出。

## 目录与下载

- `skroot-touch-normalize/module_touch_normalize.cpp`：模块源码
- `skroot-touch-normalize/jni/`：NDK 构建脚本
- `skroot-touch-normalize/dist/`：已编译模块 ZIP（v1.2.0、v1.2.1）
- GitHub Releases：`module_touch_normalize-v1.2.1.zip`（实测版）、`module_touch_normalize-v1.3.0.zip`（前置钩子预发布版）

## 构建

需要 Android NDK r26d+ 与 SKRoot Pro `kernel_module_kit`（SDK 不随仓库分发，取自 SKRoot Pro `src/testModule/kernel_module_kit`）。

```sh
# 将 skroot-touch-normalize/ 放到 kernel_module_kit 的上级目录（即 ../../kernel_module_kit 能定位到 SDK）
cd skroot-touch-normalize/jni
ndk-build -j8
# 产物：../libs/arm64-v8a/libmodule_touch_normalize.so
```

模块 ZIP 根目录只需放入 `libmodule_touch_normalize.so`。

## 安装与验证

1. 手机已安装 SKRoot Pro，建议开启「开机失败保护」。
2. 在 SKRoot Pro 管理器导入模块 ZIP、安装模块并重启（开机前接好目标 USB 触摸屏）。
3. 安装后执行 `adb shell dumpsys input`，检查外接屏的 `Identifier`、`Classes`、`Sources`、`IsExternal` 是否与内置屏一致。
4. 调试日志位于 `/data/local/tmp/touch_normalize.log`（确认正常后可删除）。

## 适配说明与已知限制

- 模块按 VID:PID `222A:0001` 识别外接触摸屏、按名称 `"touchpanel"` 识别内置屏；若目标硬件 USB ID 不同，需修改源码中的 `id.vendor` / `id.product` 常量后重新编译。
- 只修改内核 `input_dev` 身份：`InputManager.getInputDeviceIds()` 仍会返回多个触摸设备，`UsbManager` 与 sysfs 路径仍指向 USB。
- `Descriptor` 与 `ABS=` 位图可能与内置屏不同；v1.3.0 的前置钩子未经广泛实机验证。
- 仅供自有设备与授权测试研究使用；不保证绕过任何检测。

## 许可

GPL-3.0（见 `LICENSE`）。
