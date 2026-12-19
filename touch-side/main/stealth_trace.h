// 隱蔽模式觸點 trace：小 ring-buffer，串口 #KMTRACE 命令導出。
// 移植思路來自 Misaka-Ahoge/Keyboard-and-mouse-simulate-a-touchscreen 的 TouchTrace：
// 只記錄「真正發出去的」HID 報告（每拍一條），不記錄映射層還沒送出的內部狀態。
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define STEALTH_TRACE_N 256                 // 256 拍 @125Hz ≈ 2 秒

typedef struct { uint8_t id, flags; uint16_t x, y; } stealth_trace_contact_t;

bool stealth_trace_on(void);
// marks: bit0 有抬手, bit1 有新按下, bit2 有按下被延後（動作間隔/視角等待/編號冷卻）
void stealth_trace_record(uint32_t ms, uint16_t seq, uint8_t count, const stealth_trace_contact_t *c, uint8_t marks);
// line = "#KMTRACE ON|OFF|CLEAR|DUMP"
void stealth_trace_cmd(const char *line);
