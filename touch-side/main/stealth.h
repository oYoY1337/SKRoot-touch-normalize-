// 隐蔽模式（STEALTH_MODE）：面向外设指纹检测的「干净人格」。
//
// 打开后：
//   1. USB 只暴露 1 个 HID 触摸屏接口（去掉 0xFF 厂商接口 / bulk 端点）
//   2. VID/PID/厂商串/产品串/版本号/功耗固定成同一个真实型号（不再每次上电轮换）
//   3. 不再应答私有厂商控制请求 0x4E / 0x4D / 0x44
//   4. 触摸报告改为「固定扫描节拍」输出；报告描述符补 In Range / Width / Height
//   5. 映射用硬件随机数，高斯落点
//   6. 不启动 APP 的 vendor 通信任务（没有厂商接口可通）
//
// 代价：打开后手机 APP / Windows 程序连不上板子（它们靠 vendor 接口）。
//       键位要在烧回普通固件时先配好（存 NVS），或按 BOOT 用板子自己的热点网页改。
//
// 下面的「人格」数值只是按 esp32-keymapper/tools/usb-models.csv 填的默认值。
// 想真正像某个型号，务必拿一块真机跑 `lsusb -v`，把各项逐字节替换后再编译。
#pragma once

#ifndef STEALTH_MODE
#define STEALTH_MODE 1
#endif

#ifndef STEALTH_VID
#define STEALTH_VID 0x222A                 // 默认人格：ILITEK
#endif
#ifndef STEALTH_PID_ANDROID
#define STEALTH_PID_ANDROID 0x0001
#endif
#ifndef STEALTH_PID_IOS
#define STEALTH_PID_IOS 0x0020
#endif
#ifndef STEALTH_MAKER
#define STEALTH_MAKER "ILITEK"
#endif
#ifndef STEALTH_PRODUCT
#define STEALTH_PRODUCT "ILITEK Multi-Touch Screen"
#endif
#ifndef STEALTH_BCD
#define STEALTH_BCD 0x0100                 // bcdDevice：真实型号抓包值
#endif
#ifndef STEALTH_SERIAL
#define STEALTH_SERIAL ""                  // 空 = 用芯片 MAC 的 12 位 hex（固定）
#endif
#ifndef STEALTH_SCAN_MS
#define STEALTH_SCAN_MS 8                  // 默认扫描周期（ms），约 125 Hz
#endif
#ifndef STEALTH_CONTACTS
#define STEALTH_CONTACTS 5                 // 每份报告最多 5 指（5×9 byte + scan time + count = 48 byte）
#endif

// 手机 APP 通道：
//   0 = 纯触摸屏人格：只暴露 1 个 HID 接口，无 0xFF 厂商接口、不应答私有控制请求、不启动 APP 任务。
//   1 = 在 stealth 基础上把厂商接口 + app_task 加回来：官方 APP 可连接（键位编辑/检测/官方悬浮光标）；
//       代价是描述符多一个厂商接口，不再像纯触摸屏。
// 2026122005 起默认 0：光标改走 STEALTH_HID_CURSOR 的隐藏 Feature Report 通道，不需要厂商接口。
#ifndef STEALTH_APP_BRIDGE
#define STEALTH_APP_BRIDGE 1             // 2026122006: 改回 1 —— 恢复官方 APP（com.hyc.computer）的连接/键位编辑/官方悬浮光标
#endif
// 光标通道（隐藏 Feature Report，ID 0x20）：不改描述符、不加接口，只扩大 GET_REPORT 的应答；
// 配套 App：android-cursor-app/（轮询该 Feature Report 画悬浮箭头）。
#ifndef STEALTH_HID_CURSOR
#define STEALTH_HID_CURSOR 1
#endif

// 觸點治理（移植自 Misaka-Ahoge TouchHid.h 的 ReuseMs / ActionGapMs / CameraGapMs）
#ifndef STEALTH_CID_REUSE_MS
#define STEALTH_CID_REUSE_MS 50            // Contact ID 抬手送出後鎖 50 ms 才可再用
#endif
#ifndef STEALTH_ACTION_GAP_MS
#define STEALTH_ACTION_GAP_MS 5            // 抬手與另一根新按下之間至少隔 5 ms
#endif
#ifndef STEALTH_CAMERA_GAP_MS
#define STEALTH_CAMERA_GAP_MS 15           // 按鍵類抬起後，新視角按下至少等 15 ms
#endif
