# SKRoot touch-normalize 模块

配套 ESP32-S3 外接触控板的 SKRoot Pro 内核模块：在 Android InputReader 读取之前，把外接 USB HID 触摸屏的 `input_dev` 身份改成手机内置 `touchpanel` 的身份。

> 仅供自有设备/授权测试环境使用。

## 功能

- 通过 SKRoot SDK 的 BTF 接口解析 `struct input_dev` 字段偏移；
- 遍历内核 `input_dev_list`，找到内置 `touchpanel` 和外接 `222a:0001`；
- 复制内置屏的 `id`（bus/vendor/product/version）、`name/phys/uniq` 指针；
- 复制 `propbit`、`evbit`、`keybit`、`mscbit`（不复制 `absbit`/`absinfo`，避免未初始化轴干扰触摸）；
- `input_register_device` 前置 Hook：新的 USB 触摸屏注册前就地修改，避免热插拔时 InputReader 抢先读到旧身份；
- 保留 200ms 轮询作为兜底；
- 调试日志写到 `/data/local/tmp/touch_normalize.log`（发布前可移除 `log_line` 中的文件写入）。

## 版本

- v1.2.0：开机扫描 + 热插拔轮询，能力位图对齐，已在手机实测（`IsExternal:false`，`Classes/Sources/KeyLayout` 同内置）。
- v1.2.1：功能与 v1.2.0 相同，作者署名改为 `deep seek`。
- v1.3.0：增加 `input_register_device` 前置 Hook（框架同 TouchSpoof.kpm）；已编译，尚未实机验证。

## 下载

- [module_touch_normalize-v1.2.0.zip](dist/module_touch_normalize-v1.2.0.zip) — 实测稳定版
- [module_touch_normalize-v1.2.1.zip](dist/module_touch_normalize-v1.2.1.zip) — 同 v1.2.0，作者 `deep seek`

## 构建

需要 Android NDK r26d（或更高）以及 SKRoot Pro 的 `kernel_module_kit`（SDK 不随本仓库分发，请从 SKRoot Pro 的 `src/testModule/kernel_module_kit` 获取）。

```powershell
# 把本目录放到 SKRoot Pro 的 testModule 下，使 kernel_module_kit 位于 ../../kernel_module_kit
cd jni
ndk-build -j8
# 产物：../libs/arm64-v8a/libmodule_touch_normalize.so
```

模块 ZIP 的根目录只需要 `libmodule_touch_normalize.so`。

## 安装/使用

1. SKRoot Pro 管理器导入 ZIP，安装模块，重启；
2. 保持外接触控板连接后再开机（首次扫描需要它已在 `input_dev_list` 中）；
3. 开机后日志应出现 `first scan rc=0` 及各字段 `OK`；v1.3.0 还应出现 `install input_register_device hook ...: OK`；
4. 可用 `adb shell dumpsys input` 验证外接屏的 `Classes/Sources/IsExternal/Identifier` 与内置屏一致。

## 已知限制

- 只改内核 `input_dev` 身份；`InputManager.getInputDeviceIds()` 仍会返回两块设备，`UsbManager` 仍可见该 USB 设备，sysfs 路径仍指向 USB；
- `Descriptor`、`ABS=` 位图与内置屏仍可能不同；
- 不能保证绕过任何反作弊；请先用小号/测试设备验证，并准备「开机失败保护」或卸载模块回退。
